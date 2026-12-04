#include "TakeWriter.h"

namespace trommel::plugin {

TakeWriter::TakeWriter() : juce::Thread ("Trommel take writer") {}

TakeWriter::~TakeWriter() { stopThread (2000); }

void TakeWriter::prepare (double sampleRate)
{
    stopThread (2000);
    // 30 s of audio between writer passes is far more than needed (the thread drains every 20 ms)
    const int audioSize = (int) std::ceil (sampleRate * 30) + 1;
    audioRing.assign ((size_t) audioSize, 0.0f);
    audioFifo.setTotalSize (audioSize);
    noteRing.assign (65536, {});
    noteFifo.setTotalSize ((int) noteRing.size());
    controlFifo.reset();
    audio.clear();
    notes.clear();
    busy = false;
    startThread (juce::Thread::Priority::low);
}

std::shared_ptr<const Take> TakeWriter::lastTake() const
{
    std::scoped_lock l (takeLock);
    return take;
}

void TakeWriter::clearLastTake()
{
    std::scoped_lock l (takeLock);
    take.reset();
}

// ---------------------------------------------------------------- audio thread
void TakeWriter::takeAudio (const float* mono, int n)
{
    const auto w = audioFifo.write (n);
    if (w.blockSize1 + w.blockSize2 < n) overflow = true;
    if (w.blockSize1 > 0) std::copy (mono, mono + w.blockSize1, audioRing.data() + w.startIndex1);
    if (w.blockSize2 > 0) std::copy (mono + w.blockSize1, mono + w.blockSize1 + w.blockSize2, audioRing.data() + w.startIndex2);
}

void TakeWriter::takeNote (const TakeNote& note)
{
    const auto w = noteFifo.write (1);
    if (w.blockSize1 == 1) noteRing[(size_t) w.startIndex1] = note;
    else overflow = true;
}

void TakeWriter::takeEnd (double sampleRate, double bpmStart, double bpmMin, double bpmMax)
{
    busy = true;
    const auto w = controlFifo.write (1);
    if (w.blockSize1 == 1) controlRing[(size_t) w.startIndex1] = { true, sampleRate, bpmStart, bpmMin, bpmMax };
    notify();
}

void TakeWriter::takeCancel()
{
    const auto w = controlFifo.write (1);
    if (w.blockSize1 == 1) controlRing[(size_t) w.startIndex1] = { false, 0, 0, 0, 0 };
    notify();
}

// ---------------------------------------------------------------- writer thread
void TakeWriter::drain()
{
    {
        const auto r = audioFifo.read (audioFifo.getNumReady());
        audio.insert (audio.end(), audioRing.begin() + r.startIndex1, audioRing.begin() + r.startIndex1 + r.blockSize1);
        audio.insert (audio.end(), audioRing.begin() + r.startIndex2, audioRing.begin() + r.startIndex2 + r.blockSize2);
    }
    {
        const auto r = noteFifo.read (noteFifo.getNumReady());
        notes.insert (notes.end(), noteRing.begin() + r.startIndex1, noteRing.begin() + r.startIndex1 + r.blockSize1);
        notes.insert (notes.end(), noteRing.begin() + r.startIndex2, noteRing.begin() + r.startIndex2 + r.blockSize2);
    }
}

juce::String TakeWriter::timestamp (const juce::Time& t)
{
    // web: `${YYYY}${MM}${DD}-${hh}${mm}${ss}` in local time
    return t.formatted ("%Y%m%d-%H%M%S");
}

void TakeWriter::finish (const Control& c)
{
    if (! c.end) { audio.clear(); notes.clear(); return; }
    auto t = std::make_shared<Take>();
    const auto stamp = timestamp (juce::Time::getCurrentTime()).toStdString();
    const auto bpm = bpmLabel (c.bpmMin, c.bpmMax);
    if (! audio.empty())
        t->wav = encodeWav24 ({ audio.data(), audio.data() }, audio.size(), (uint32_t) std::lround (c.sampleRate));
    if (! notes.empty())
        t->midi = buildMidi (notes, c.bpmStart);
    t->wavName = juce::String (wavFileName (bpm, c.sampleRate, stamp));
    t->midiName = juce::String (midiFileName (bpm, stamp));
    audio.clear();
    audio.shrink_to_fit();
    notes.clear();
    const bool hasWav = ! t->wav.empty(), hasMidi = ! t->midi.empty();
    {
        std::scoped_lock l (takeLock);
        take = std::move (t);
    }
    busy = false;
    juce::MessageManager::callAsync ([this, hasWav, hasMidi] { if (onTakeReady) onTakeReady (hasWav, hasMidi); });
}

void TakeWriter::run()
{
    while (! threadShouldExit()) {
        wait (20);
        // controls are read before the audio so every frame written before an end/cancel is drained first
        const int numControls = controlFifo.getNumReady();
        drain();
        const auto r = controlFifo.read (numControls);
        for (int i = 0; i < r.blockSize1; ++i) finish (controlRing[(size_t) (r.startIndex1 + i)]);
        for (int i = 0; i < r.blockSize2; ++i) finish (controlRing[(size_t) (r.startIndex2 + i)]);
    }
}

} // namespace trommel::plugin
