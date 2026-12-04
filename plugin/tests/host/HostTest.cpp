// Loads the BUILT plugin (VST3 bundle path, or an AU identifier such as "AudioUnit:Synths/aumu,Trml,Abin")
// through JUCE's plugin hosting, like a DAW would, and checks:
//   1. bus layout, MIDI in/out flags, every one of the 326 parameters present exactly once by name
//   2. the 76 programs (= the pattern library) and that a program change selects exactly that preset
//   3. audio + MIDI out of the hosted plugin are bit-identical to trommel::Instrument run in-process with
//      the same settings and seed (so the wrapper, parameter plumbing and buffers change nothing)
//   4. host sync: kick notes land on the host's beat grid, MIDI notes on channel 10
//   5. state save / restore into a new instance (Play comes back off)
//   6. (--editor) the window opens with the web UI
//   TrommelHostTest <plugin> [--editor]
#include "../../core/Instrument.h"
#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_extra/juce_gui_extra.h>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <algorithm>
#include <map>

using namespace juce;

namespace {
int failed = 0, checks = 0;
void check (bool ok, const String& what)
{
    ++checks;
    std::printf ("%s %s\n", ok ? "ok  " : "FAIL", what.toRawUTF8());
    if (! ok) ++failed;
}

constexpr uint32_t kSeed = 20260101;
// JUCE's AU host (AudioUnitPluginInstance::renderMidiOutput) stamps MIDI coming out of a hosted AU with the
// wall clock and drops the packets' sample offsets, so for AU the MIDI comparison is per block.
bool isAU = false;
constexpr double kSr = 48000;
constexpr int kBlock = 512;

struct Plugin {
    std::unique_ptr<AudioPluginInstance> inst;
    std::map<String, AudioProcessorParameter*> byName;

    void index()
    {
        byName.clear();
        for (auto* p : inst->getParameters()) byName[p->getName (256)] = p;
    }
    AudioProcessorParameter* param (const String& name)
    {
        auto it = byName.find (name);
        if (it == byName.end()) { check (false, "parameter missing: " + name); return nullptr; }
        return it->second;
    }
    void set (const String& name, float normalised)
    {
        if (auto* p = param (name)) { p->beginChangeGesture(); p->setValueNotifyingHost (normalised); p->endChangeGesture(); }
    }
};

std::unique_ptr<AudioPluginInstance> load (AudioPluginFormatManager& fm, const String& what)
{
    OwnedArray<PluginDescription> types;
    for (auto* f : fm.getFormats())
        if (f->fileMightContainThisPluginType (what)) f->findAllTypesForFile (types, what);
    if (types.isEmpty()) { check (false, "no plugin found in " + what); return nullptr; }
    String err;
    isAU = types[0]->pluginFormatName == "AudioUnit";
    auto inst = fm.createPluginInstance (*types[0], kSr, kBlock, err);
    check (inst != nullptr, "load " + types[0]->pluginFormatName + " '" + types[0]->name + "' " + err);
    return inst;
}

void pump (int ms) { MessageManager::getInstance()->runDispatchLoopUntil (ms); }

std::vector<String> expectedNames()
{
    std::vector<String> n { "Tempo", "Swing", "Drive", "Master", "Humanize", "Fill Style", "Fill Length", "Play",
                            "Follow Host Transport", "Fill Trigger" };
    for (int l = 0; l < trommel::kNumLanes; ++l) {
        const auto lane = String::fromUTF8 (trommel::data::kLaneNames[(size_t) l]);
        for (auto s : { " Mute", " Sound", " Volume", " Pitch" }) n.push_back (lane + s);
    }
    for (int l = 0; l < trommel::kNumLanes; ++l)
        for (int k = 0; k < trommel::kNumSteps; ++k)
            n.push_back (String::fromUTF8 (trommel::data::kLaneNames[(size_t) l]) + " Step " + String (k + 1).paddedLeft ('0', 2));
    for (auto& p : trommel::data::kPresets) n.push_back ("Preset " + String::fromUTF8 (p.name));
    return n;
}

struct Playhead : AudioPlayHead {
    bool playing = false;
    double ppq = 0, bpm = 120;
    Optional<PositionInfo> getPosition() const override
    {
        PositionInfo p;
        p.setIsPlaying (playing);
        p.setPpqPosition (ppq);
        p.setBpm (bpm);
        p.setTimeSignature (TimeSignature { 4, 4 });
        return p;
    }
};

struct RefMidi : trommel::MidiOut {
    uint64_t blockStart = 0;
    std::vector<std::pair<uint64_t, std::array<uint8_t, 3>>> ev;
    void midiEvent (int off, uint8_t a, uint8_t b, uint8_t c) override { ev.push_back ({ blockStart + (uint64_t) off, { a, b, c } }); }
};

using MidiLog = std::vector<std::pair<uint64_t, std::array<uint8_t, 3>>>;

// Compares the plugin's MIDI out with the core's (sorted by time like a host MIDI buffer). Exact frames for
// VST3; block granularity for AU (see isAU).
bool sameMidi (const MidiLog& got, MidiLog ref, const char* label)
{
    std::stable_sort (ref.begin(), ref.end(), [] (auto& a, auto& b) { return a.first < b.first; });
    MidiLog g = got;
    if (isAU) {
        for (auto& e : g) e.first = e.first / kBlock * kBlock;
        for (auto& e : ref) e.first = e.first / kBlock * kBlock;
    }
    if (g == ref) return true;
    for (size_t i = 0; i < std::max (g.size(), ref.size()); ++i) {
        auto show = [] (const MidiLog& v, size_t k) { return k < v.size() ? String ((int64) v[k].first) + ":" + String::toHexString (v[k].second.data(), 3) : String ("-"); };
        if (i >= g.size() || i >= ref.size() || g[i] != ref[i]) {
            std::printf ("     %s: first MIDI difference at #%d: plugin %s  core %s\n", label, (int) i, show (g, i).toRawUTF8(), show (ref, i).toRawUTF8());
            break;
        }
    }
    return false;
}

void testParityFreeRun (AudioPluginFormatManager& fm, const String& path)
{
    Plugin p;
    p.inst = load (fm, path);
    if (! p.inst) return;
    p.index();
    p.inst->setPlayHead (nullptr);
    p.inst->prepareToPlay (kSr, kBlock);

    // settings: tempo 133, swing 30, drive 0.4, humanize 50, presets 0 + 40, Open Hat sound #10, a manual step
    trommel::Settings s;
    s.followHost = true;
    s.tempo = 133; s.swing = 30; s.drive = 0.4; s.humanize = 50;
    s.presets[0] = true; s.presets[40] = true;
    s.lanes[3].sound = 10;
    s.steps[0][3] = 1;
    s.play = true;
    p.set ("Tempo", (133.0f - 60) / 140);
    p.set ("Swing", 0.30f);
    p.set ("Drive", 0.4f);
    p.set ("Humanize", 0.5f);
    p.set ("Preset " + String::fromUTF8 (trommel::data::kPresets[40].name), 1);
    p.set ("Open Hat Sound", 10.0f / (trommel::data::kNumSounds - 1));
    p.set ("Kick Step 04", 1);
    p.set ("Play", 1);

    auto ref = std::make_unique<trommel::Instrument>();
    ref->prepare (kSr, kSeed);
    RefMidi refMidi;

    AudioBuffer<float> buf (2, kBlock);
    MidiBuffer midi;
    std::vector<float> got, want;
    std::vector<std::pair<uint64_t, std::array<uint8_t, 3>>> gotMidi;
    std::vector<float> refBlock (kBlock);
    const int blocks = (int) (kSr * 8 / kBlock);
    bool stereoSame = true;
    for (int b = 0; b < blocks; ++b) {
        if (b == 150) { p.set ("Fill Trigger", 1); s.fillTrigger = true; }
        if (b == 152) { p.set ("Fill Trigger", 0); s.fillTrigger = false; }
        if (b == 400) { p.set ("Fill Style", 7.0f / (trommel::data::kNumFillStyles - 1)); p.set ("Fill Trigger", 1); s.fillStyle = 7; s.fillTrigger = true; }
        buf.clear();
        midi.clear();
        p.inst->processBlock (buf, midi);
        got.insert (got.end(), buf.getReadPointer (0), buf.getReadPointer (0) + kBlock);
        for (int i = 0; i < kBlock; ++i) stereoSame = stereoSame && buf.getSample (0, i) == buf.getSample (1, i);
        for (const auto m : midi) {
            const auto* d = m.data;
            gotMidi.push_back ({ (uint64_t) b * kBlock + (uint64_t) m.samplePosition, { d[0], (uint8_t) (m.numBytes > 1 ? d[1] : 0), (uint8_t) (m.numBytes > 2 ? d[2] : 0) } });
        }
        refMidi.blockStart = (uint64_t) b * kBlock;
        ref->process (s, {}, nullptr, 0, refBlock.data(), kBlock, &refMidi, nullptr, false);
        want.insert (want.end(), refBlock.begin(), refBlock.end());
    }
    double maxDiff = 0, peak = 0;
    for (size_t i = 0; i < got.size(); ++i) { maxDiff = std::max (maxDiff, (double) std::abs (got[i] - want[i])); peak = std::max (peak, (double) std::abs (got[i])); }
    check (peak > 0.1, "free run: plays (peak " + String (peak, 3) + ")");
    check (maxDiff == 0, "free run: audio bit-identical to the core Instrument over 8 s (max diff " + String (maxDiff) + ")");
    check (stereoSame, "free run: both output channels identical (mono instrument)");
    int ons = 0;
    for (auto& e : refMidi.ev) if ((e.second[0] & 0xF0) == 0x90) ++ons;
    check (sameMidi (gotMidi, refMidi.ev, "free run") && ons > 50,
           String ("free run: MIDI out identical to the core Instrument (") + String (ons) + " notes, " + String ((int) gotMidi.size())
               + " events" + (isAU ? ", per block: JUCE's AU host drops in-block offsets)" : ", sample-exact)"));
    bool ch10 = true;
    for (auto& e : gotMidi) ch10 = ch10 && (e.second[0] & 0x0F) == 9;
    check (ch10, "free run: all MIDI on channel 10");
    p.inst->releaseResources();
}

// Host transport at 128 BPM starting mid-bar, with swing and humanize, looping back after two bars.
// The plugin must produce exactly what the core Instrument produces from the same host positions, and the
// core's kicks must sit on the beat grid.
void testHostSync (AudioPluginFormatManager& fm, const String& path)
{
    Plugin p;
    p.inst = load (fm, path);
    if (! p.inst) return;
    p.index();
    Playhead ph;
    ph.playing = true;
    ph.bpm = 128;
    p.inst->setPlayHead (&ph);
    p.inst->prepareToPlay (kSr, kBlock);
    p.set ("Swing", 0.25f);
    p.set ("Humanize", 0.4f);

    trommel::Settings s;
    s.swing = 25; s.humanize = 40; s.presets[0] = true;
    auto ref = std::make_unique<trommel::Instrument>();
    ref->prepare (kSr, kSeed);
    RefMidi refMidi;

    AudioBuffer<float> buf (2, kBlock);
    MidiBuffer midi;
    MidiLog gotMidi;
    std::vector<float> refBlock (kBlock);
    double maxDiff = 0, peak = 0;
    const double ppqStart = 0.6, loopLen = 8.0;   // host loop: ppq 0.6 .. 8.6, two bars, played twice
    const int blocks = (int) (kSr * 7.5 / kBlock);
    for (int b = 0; b < blocks; ++b) {
        double ppq = ppqStart + (double) b * kBlock / kSr * ph.bpm / 60.0;
        while (ppq >= ppqStart + loopLen) ppq -= loopLen;
        ph.ppq = ppq;
        buf.clear();
        midi.clear();
        p.inst->processBlock (buf, midi);
        for (const auto m : midi)
            gotMidi.push_back ({ (uint64_t) b * kBlock + (uint64_t) m.samplePosition, { m.data[0], m.data[1], (uint8_t) (m.numBytes > 2 ? m.data[2] : 0) } });
        trommel::HostPosition h;
        h.playing = h.hasPpq = h.hasBpm = true;
        h.ppq = ppq;
        h.bpm = ph.bpm;
        refMidi.blockStart = (uint64_t) b * kBlock;
        ref->process (s, h, nullptr, 0, refBlock.data(), kBlock, &refMidi, nullptr, false);
        for (int i = 0; i < kBlock; ++i) {
            maxDiff = std::max (maxDiff, (double) std::abs (buf.getSample (0, i) - refBlock[(size_t) i]));
            peak = std::max (peak, (double) std::abs (buf.getSample (0, i)));
        }
    }
    check (peak > 0.1 && maxDiff == 0, "host sync: audio bit-identical to the core Instrument (peak " + String (peak, 3)
                                           + ", max diff " + String (maxDiff) + ")");
    check (sameMidi (gotMidi, refMidi.ev, "host sync"), String ("host sync: MIDI out identical to the core Instrument (")
                                                         + String ((int) gotMidi.size()) + " events)");

    // core kicks (House Basic: every beat; humanize moves them, so check a quantized run too)
    auto quant = std::make_unique<trommel::Instrument>();
    quant->prepare (kSr, kSeed);
    trommel::Settings q;
    q.presets[0] = true;
    RefMidi qm;
    std::vector<float> tmp (kBlock);
    for (int b = 0; b < blocks; ++b) {
        double ppq = ppqStart + (double) b * kBlock / kSr * ph.bpm / 60.0;
        while (ppq >= ppqStart + loopLen) ppq -= loopLen;
        trommel::HostPosition h;
        h.playing = h.hasPpq = h.hasBpm = true;
        h.ppq = ppq;
        h.bpm = ph.bpm;
        qm.blockStart = (uint64_t) b * kBlock;
        quant->process (q, h, nullptr, 0, tmp.data(), kBlock, &qm, nullptr, false);
    }
    double worst = 0;
    int kicks = 0;
    const double framesPerBeat = 60.0 / ph.bpm * kSr;
    for (auto& e : qm.ev) {
        if (e.second[0] != 0x99 || e.second[1] != 36) continue;
        ++kicks;
        // host time -> ppq (piecewise: the host loops every 8 beats)
        double t = (double) e.first / framesPerBeat;
        double beat = ppqStart + t;
        while (beat >= ppqStart + loopLen - 1e-9) beat -= loopLen;
        worst = std::max (worst, std::abs (beat - std::round (beat)) * framesPerBeat);
    }
    check (kicks >= 13 && worst <= 0.5, "host sync @128 BPM with a loop: " + String (kicks) + " kicks, all on the beat grid (worst "
                                            + String (worst, 2) + " frames)");
    p.inst->setPlayHead (nullptr);
    p.inst->releaseResources();
}

void testParamsProgramsState (AudioPluginFormatManager& fm, const String& path)
{
    Plugin p;
    p.inst = load (fm, path);
    if (! p.inst) return;
    p.index();
    auto* proc = p.inst.get();
    check (proc->getMainBusNumOutputChannels() == 2 && proc->getTotalNumInputChannels() == 0, "bus layout: stereo out, no input");
    // An AU instrument (aumu) always has a MIDI input by definition of the format; the plugin ignores it.
    check ((isAU || ! proc->acceptsMidi()) && proc->producesMidi(),
           String ("MIDI: ") + (isAU ? "AU instrument (MIDI input implied by the format, ignored)" : "no input") + ", MIDI output");

    int missing = 0, dup = 0;
    std::map<String, int> count;
    for (auto* prm : proc->getParameters()) count[prm->getName (256)]++;
    const auto names = expectedNames();
    for (auto& n : names) { if (count[n] == 0) ++missing; if (count[n] > 1) ++dup; }
    check (names.size() == 326 && missing == 0 && dup == 0,
           "parameters: all " + String ((int) names.size()) + " present once (" + String (missing) + " missing, " + String (dup)
               + " duplicated; host shows " + String (proc->getParameters().size()) + " incl. format-added ones)");
    int automatable = 0;
    for (auto& n : names) if (auto* prm = p.param (n)) automatable += prm->isAutomatable() ? 1 : 0;
    check (automatable == 326, "parameters: all automatable (" + String (automatable) + ")");

    // defaults
    auto value = [&] (const String& n) { auto* prm = p.param (n); return prm ? prm->getValue() : -1.0f; };
    check (std::abs (value ("Tempo") - 60.0f / 140) < 1e-6f && value ("Preset House Basic") == 1.0f && value ("Play") == 0.0f
               && value ("Follow Host Transport") == 1.0f,
           "parameters: defaults (Tempo 120, House Basic on, Play off, Follow Host on)");

    // programs
    check (proc->getNumPrograms() == trommel::data::kNumPresets, "programs: " + String (proc->getNumPrograms()));
    bool namesOk = proc->getNumPrograms() == trommel::data::kNumPresets;
    for (int i = 0; namesOk && i < proc->getNumPrograms(); ++i) namesOk = proc->getProgramName (i) == String::fromUTF8 (trommel::data::kPresets[(size_t) i].name);
    check (namesOk, "programs: named after the pattern library");
    proc->setCurrentProgram (5);
    pump (200);
    int on = 0, onIdx = -1;
    for (int i = 0; i < trommel::data::kNumPresets; ++i)
        if (value ("Preset " + String::fromUTF8 (trommel::data::kPresets[(size_t) i].name)) > 0.5f) { ++on; onIdx = i; }
    check (on == 1 && onIdx == 5, "programs: program 5 -> only preset '" + String::fromUTF8 (trommel::data::kPresets[5].name) + "' on ("
                                     + String (on) + " on)");

    // state round trip
    p.set ("Tempo", (97.0f - 60) / 140);
    p.set ("Snare Pitch", (1.37f - 0.5f) / 1.5f);
    p.set ("Hi-Hat Step 07", 1);
    p.set ("Perc 2 Sound", 20.0f / 47);
    p.set ("Play", 1);
    pump (100);
    MemoryBlock st;
    proc->getStateInformation (st);
    Plugin q;
    q.inst = load (fm, path);
    if (! q.inst) return;
    q.index();
    q.inst->setStateInformation (st.getData(), (int) st.getSize());
    pump (200);
    int diffs = 0;
    for (auto& n : names) {
        if (n == "Play") continue;
        auto* a = p.param (n);
        auto* b = q.param (n);
        if (a && b && std::abs (a->getValue() - b->getValue()) > 1e-6f) { ++diffs; std::printf ("     differs: %s\n", n.toRawUTF8()); }
    }
    check (diffs == 0 && st.getSize() > 0, "state: restored into a new instance (" + String ((int) st.getSize()) + " bytes, " + String (diffs) + " differences)");
    check (q.param ("Play") && q.param ("Play")->getValue() == 0.0f, "state: Play is off after loading");
}

// Opens the window with audio running in real time. TM_EDITOR_ACTIONS (a shell command, e.g. xdotool clicks)
// is run while the window is up, with TM_EDITOR_X / TM_EDITOR_Y set to the window's screen position; it
// is expected to press Play, so afterwards the plugin must be playing (Play parameter on, notes out).
// TM_SCREENSHOT_CMD takes a screenshot at the end.
void testEditor (AudioPluginFormatManager& fm, const String& path)
{
    Plugin p;
    p.inst = load (fm, path);
    if (! p.inst) return;
    p.index();
    p.inst->setPlayHead (nullptr);
    p.inst->prepareToPlay (kSr, kBlock);

    struct AudioThread : Thread {
        AudioProcessor& proc;
        std::atomic<int> notes { 0 };
        explicit AudioThread (AudioProcessor& pr) : Thread ("audio"), proc (pr) {}
        void run() override
        {
            AudioBuffer<float> buf (2, kBlock);
            MidiBuffer midi;
            auto next = Time::getMillisecondCounterHiRes();
            while (! threadShouldExit()) {
                buf.clear(); midi.clear();
                proc.processBlock (buf, midi);
                for (const auto m : midi) if (m.getMessage().isNoteOn()) ++notes;
                next += kBlock / kSr * 1000.0;
                Time::waitForMillisecondCounter ((uint32) next);
            }
        }
    } audio (*p.inst);
    audio.startThread (Thread::Priority::high);

    std::unique_ptr<AudioProcessorEditor> ed (p.inst->createEditorAndMakeActive());
    check (ed != nullptr, "editor: created");
    if (! ed) { audio.stopThread (1000); return; }
    DocumentWindow w ("Trommel Maschine host test", Colours::black, 0);
    w.setUsingNativeTitleBar (false);
    w.setTitleBarHeight (0);
    w.setContentNonOwned (ed.get(), true);
    w.setTopLeftPosition (0, 0);
    w.setVisible (true);
    pump (4000);
    check (ed->getWidth() >= 720 && ed->getHeight() >= 480, "editor: " + String (ed->getWidth()) + " x " + String (ed->getHeight()));
    check (audio.notes == 0, "editor: silent before Play is pressed");

    if (const char* actions = std::getenv ("TM_EDITOR_ACTIONS")) {
        const auto pos = ed->getScreenPosition();
        setenv ("TM_EDITOR_X", std::to_string (pos.x).c_str(), 1);
        setenv ("TM_EDITOR_Y", std::to_string (pos.y).c_str(), 1);
        ChildProcess cp;
        check (cp.start (StringArray { "/bin/sh", "-c", actions }), String ("editor: run actions: ") + actions);
        for (int i = 0; i < 200 && cp.isRunning(); ++i) pump (50);
        pump (2500);
        auto* play = p.param ("Play");
        check (audio.notes > 0 && play != nullptr && play->getValue() > 0.5f,
               "editor: Play pressed in the web UI -> plugin plays (" + String (audio.notes.load()) + " notes, Play parameter "
                   + String (play ? play->getValue() : -1.0f) + ")");
    }
    // e.g. TM_SCREENSHOT_CMD="import -window root shot.png" (Xvfb) or "screencapture -x shot.png" (macOS)
    if (const char* cmd = std::getenv ("TM_SCREENSHOT_CMD")) { const int rc = std::system (cmd); check (rc == 0, String ("screenshot: ") + cmd); }

    audio.stopThread (2000);
    w.clearContentComponent();
    ed.reset();
    p.inst->releaseResources();
}
} // namespace

int main (int argc, char** argv)
{
    ScopedJuceInitialiser_GUI gui;
    if (argc < 2) { std::printf ("usage: TrommelHostTest <plugin path or AU id> [--editor]\n"); return 2; }
    const String path = String::fromUTF8 (argv[1]);
    const bool editor = argc > 2 && String (argv[2]) == "--editor";
    setenv ("TROMMEL_MASCHINE_SEED", std::to_string (kSeed).c_str(), 1);   // read by the plugin (same seed as the reference)

    AudioPluginFormatManager fm;
    addDefaultFormatsToManager (fm);
    std::printf ("host test: %s\n", path.toRawUTF8());
    testParamsProgramsState (fm, path);
    testParityFreeRun (fm, path);
    testHostSync (fm, path);
    if (editor) testEditor (fm, path);
    std::printf ("\n%d checks, %d failed\n", checks, failed);
    return failed == 0 ? 0 : 1;
}
