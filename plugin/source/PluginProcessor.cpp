#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <random>

namespace trommel::plugin {

namespace {
// The web page seeds nothing (Math.random). Each instance gets its own random sequence; the
// TROMMEL_MASCHINE_SEED environment variable fixes it (used by the host test).
uint32_t instanceSeed()
{
    if (auto env = juce::SystemStats::getEnvironmentVariable ("TROMMEL_MASCHINE_SEED", {}); env.isNotEmpty())
        return (uint32_t) env.getLargeIntValue();
    return (uint32_t) std::random_device {}();
}

struct MidiBufferOut : MidiOut {
    juce::MidiBuffer* buffer = nullptr;
    int offset = 0;
    void midiEvent (int sampleOffset, uint8_t b0, uint8_t b1, uint8_t b2) override
    {
        buffer->addEvent (juce::MidiMessage (b0, b1, b2), offset + sampleOffset);
    }
};
} // namespace

TrommelProcessor::TrommelProcessor()
    : AudioProcessor (BusesProperties().withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      state (*this, nullptr, "TrommelMaschine", createParameterLayout())
{
    refs.bind (state);
    takeWriter.onTakeReady = [this] (bool wav, bool midi) {
        ui.takeWav = wav;
        ui.takeMidi = midi;
        // web: setStatus('TAKE READY') if anything was captured, else PLAYING / STOPPED
        if (wav || midi) ui.status = (int) Status::takeReady;
        else ui.status = (int) (instrument.isPlaying() ? Status::playing : Status::stopped);
    };
    startTimerHz (120);
}

TrommelProcessor::~TrommelProcessor() { stopTimer(); }

bool TrommelProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    return out == juce::AudioChannelSet::stereo() || out == juce::AudioChannelSet::mono();
}

void TrommelProcessor::prepareToPlay (double sampleRate, int samplesPerBlock)
{
    mono.assign ((size_t) std::max (samplesPerBlock, 512), 0.0f);
    if (! juce::exactlyEqual (instrument.sampleRate(), sampleRate) || ! prepared) {
        prepared = true;
        instrument.prepare (sampleRate, instanceSeed());
        takeWriter.prepare (sampleRate);
    }
    setLatencySamples (0);
}

void TrommelProcessor::releaseResources() {}

void TrommelProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;
    midi.clear();
    const int numFrames = buffer.getNumSamples();
    const double sr = getSampleRate();

    refs.read (settings);

    HostPosition host;
    if (auto* ph = getPlayHead()) {
        if (const auto pos = ph->getPosition()) {
            host.playing = pos->getIsPlaying();
            if (const auto ppq = pos->getPpqPosition()) { host.hasPpq = true; host.ppq = *ppq; }
            if (const auto bpm = pos->getBpm()) { host.hasBpm = true; host.bpm = *bpm; }
        }
    }

    std::array<Instrument::Command, 64> cmds;
    int numCmds = 0;
    {
        const auto r = commandFifo.read (std::min (commandFifo.getNumReady(), (int) cmds.size()));
        for (int i = 0; i < r.blockSize1; ++i) cmds[(size_t) numCmds++] = commandRing[(size_t) (r.startIndex1 + i)];
        for (int i = 0; i < r.blockSize2; ++i) cmds[(size_t) numCmds++] = commandRing[(size_t) (r.startIndex2 + i)];
    }

    MidiBufferOut midiOut;
    midiOut.buffer = &midi;
    // hosts may send more frames than announced: render in chunks of the prepared size
    for (int pos = 0; pos < numFrames;) {
        const int n = std::min (numFrames - pos, (int) mono.size());
        midiOut.offset = pos;
        instrument.process (settings, host, pos == 0 ? cmds.data() : nullptr, pos == 0 ? numCmds : 0,
                            mono.data(), n, &midiOut, &takeWriter, takeWriter.isBusy());
        for (int ch = 0; ch < buffer.getNumChannels(); ++ch)
            buffer.copyFrom (ch, pos, mono.data(), n);
        if (host.hasPpq) host.ppq += n / sr * (host.hasBpm ? host.bpm : settings.tempo) / 60.0;
        pos += n;
    }
    audioTime.store (instrument.outputTime());
}

// ---------------------------------------------------------------- commands (message thread)
void TrommelProcessor::sendCommand (Instrument::Command c)
{
    std::scoped_lock l (commandWriteLock);
    const auto w = commandFifo.write (1);
    if (w.blockSize1 == 1) commandRing[(size_t) w.startIndex1] = c;
}

void TrommelProcessor::setParam (const juce::String& id, float value)
{
    if (auto* p = state.getParameter (id)) {
        const float norm = p->convertTo0to1 (value);
        if (juce::exactlyEqual (p->getValue(), norm)) return;
        p->beginChangeGesture();
        p->setValueNotifyingHost (norm);
        p->endChangeGesture();
    }
}

void TrommelProcessor::clearAll()
{
    for (int p = 0; p < data::kNumPresets; ++p) setParam (presetId (p), 0);
    for (int l = 0; l < kNumLanes; ++l)
        for (int k = 0; k < kNumSteps; ++k) setParam (stepId (l, k), 0);
}

void TrommelProcessor::setCurrentProgram (int index)
{
    if (index < 0 || index >= data::kNumPresets) return;
    currentProgram = index;
    for (int p = 0; p < data::kNumPresets; ++p) setParam (presetId (p), p == index ? 1.0f : 0.0f);
}

const juce::String TrommelProcessor::getProgramName (int index)
{
    if (index < 0 || index >= data::kNumPresets) return {};
    return juce::String::fromUTF8 (data::kPresets[(size_t) index].name);
}

// ---------------------------------------------------------------- UI events (message thread)
void TrommelProcessor::handleUiEvent (const UiEvent& e)
{
    switch (e.kind) {
        case UiKind::playhead: ui.playhead = e.value; break;
        case UiKind::fill: ui.fill = e.value; break;
        case UiKind::status: ui.status = e.value; break;
        case UiKind::recordButton:
            ui.record = e.value != 0;
            if (ui.record) {   // a new take: web hides the export buttons (lastTake = null)
                takeWriter.clearLastTake();
                ui.takeWav = ui.takeMidi = false;
            }
            break;
        case UiKind::setPlayParam: setParam ("play", (float) e.value); break;
        case UiKind::playId: break;
    }
}

void TrommelProcessor::timerCallback()
{
    UiEvent e;
    while (instrument.uiEvents().pop (e)) {
        if (e.kind == UiKind::playId) { currentPlayId = e.value; continue; }
        if (e.time > 0) pending.push_back (e);
        else handleUiEvent (e);
    }
    // atAudioTime(time, fn): run when the audio at `time` is heard, unless the transport restarted since
    const double now = audioTime.load();
    size_t w = 0;
    for (size_t i = 0; i < pending.size(); ++i) {
        const auto& p = pending[i];
        if (p.playId != currentPlayId) continue;
        if (p.time <= now) handleUiEvent (p);
        else pending[w++] = p;
    }
    pending.resize (w);
}

// ---------------------------------------------------------------- state
void TrommelProcessor::getStateInformation (juce::MemoryBlock& destData)
{
    auto s = state.copyState();
    s.setProperty ("program", currentProgram, nullptr);
    if (auto xml = s.createXml()) copyXmlToBinary (*xml, destData);
}

void TrommelProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes)) {
        if (xml->hasTagName (state.state.getType())) {
            auto s = juce::ValueTree::fromXml (*xml);
            currentProgram = std::clamp ((int) s.getProperty ("program", 0), 0, data::kNumPresets - 1);
            state.replaceState (s);
            // a project never starts playing by itself when it is opened
            if (auto* p = state.getParameter ("play")) p->setValueNotifyingHost (0.0f);
        }
    }
}

juce::AudioProcessorEditor* TrommelProcessor::createEditor() { return new TrommelEditor (*this); }

} // namespace trommel::plugin

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new trommel::plugin::TrommelProcessor(); }
