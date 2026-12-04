#pragma once
// Everything the plugin does per audio block, without JUCE: transport (free-running "Play" and host sync),
// scheduling the web sequencer against the engine clock, MIDI out, the recorder tap and the UI event stream.
// Real-time safe: no allocation or locking in process() or the command functions.
#include "Engine.h"
#include "Sequencer.h"
#include "TakeEncoder.h"
#include <array>
#include <atomic>
#include <cstdint>

namespace trommel {

struct LaneSettings {
    bool mute = false;
    int sound = 0;
    double vol = data::kLaneVolume.def;
    double pitch = data::kLanePitch.def;
};

// Parameter values for one block (read from the plugin parameters)
struct Settings {
    double tempo = data::kTempo.def;   // BPM (free-running mode)
    int swing = 0;
    double drive = 0;
    double master = data::kMaster.def;
    int humanize = 0;                  // 0..100
    int fillStyle = 0;                 // index into data::kFillStyles
    int fillLength = 8;                // steps
    bool play = false;
    bool followHost = true;
    bool fillTrigger = false;
    std::array<LaneSettings, kNumLanes> lanes {};
    std::array<std::array<uint8_t, kNumSteps>, kNumLanes> steps {};
    std::array<bool, data::kNumPresets> presets {};
    Settings() { for (int l = 0; l < kNumLanes; ++l) lanes[(size_t) l].sound = data::kDefaultSound[(size_t) l]; }
};

struct HostPosition {
    bool playing = false;
    bool hasPpq = false;
    double ppq = 0;
    bool hasBpm = false;
    double bpm = 120;
};

// ---- UI event stream (audio thread -> message thread) ----
enum class Status : int32_t { ready, playing, stopped, recArmed, recording, recordingPaused, encoding, takeReady, fillArmedPressPlay };
enum class UiKind : uint8_t {
    playhead,       // value = step or -1, at `time`
    fill,           // value = 0 idle / 1 armed / 2 playing, at `time`
    status,         // value = Status, at `time`
    recordButton,   // value = 1 recording (armed or capturing) / 0
    setPlayParam,   // value = 0/1: keep the Play parameter in sync with the transport
    playId          // value = new play id: drop pending timed events of older ids (web: playId)
};
struct UiEvent {
    double time = 0;   // engine time in seconds; <= 0 means "now"
    UiKind kind = UiKind::playhead;
    int32_t value = 0;
    int32_t playId = 0;
};

class UiEventQueue {
public:
    bool push (const UiEvent& e)
    {
        const auto w = write.load (std::memory_order_relaxed);
        const auto next = (w + 1) % kSize;
        if (next == read.load (std::memory_order_acquire)) return false;
        buf[w] = e;
        write.store (next, std::memory_order_release);
        return true;
    }
    bool pop (UiEvent& e)
    {
        const auto r = read.load (std::memory_order_relaxed);
        if (r == write.load (std::memory_order_acquire)) return false;
        e = buf[r];
        read.store ((r + 1) % kSize, std::memory_order_release);
        return true;
    }
private:
    static constexpr size_t kSize = 8192;
    std::array<UiEvent, kSize> buf {};
    std::atomic<size_t> write { 0 }, read { 0 };
};

class MidiOut {
public:
    virtual ~MidiOut() = default;
    virtual void midiEvent (int sampleOffset, uint8_t status, uint8_t data1, uint8_t data2) = 0;
};

// Receives the recorded take (audio thread). The plugin buffers it for a background encoder.
class TakeSink {
public:
    virtual ~TakeSink() = default;
    virtual void takeAudio (const float* mono, int numFrames) = 0;
    virtual void takeNote (const TakeNote& note) = 0;
    virtual void takeEnd (double sampleRate, double bpmStart, double bpmMin, double bpmMax) = 0;
    virtual void takeCancel() = 0;
};

class Instrument : private SequencerListener {
public:
    Instrument();

    void prepare (double sampleRate, uint32_t seed);
    double sampleRate() const { return sr; }

    // UI / host commands, executed inside process() after the settings are applied
    struct Command {
        enum class Type : uint8_t { play, stop, fill, audition, record } type = Type::play;
        int32_t a = 0, b = 0;   // fill: style index, length in steps; audition: lane
    };

    // Renders numFrames of mono output. `settings` is applied first, then the commands.
    // takeBusy: the previous take is still being written (web: recorder.finalizing) -> Record is ignored
    void process (const Settings& settings, const HostPosition& host, const Command* commands, int numCommands,
                  float* mono, int numFrames, MidiOut* midi, TakeSink* take, bool takeBusy);

    UiEventQueue& uiEvents() { return ui; }
    double outputTime() const { return engine.outputTime(); }
    bool isPlaying() const { return mode != Mode::idle; }
    bool isFollowingHost() const { return mode == Mode::host; }
    bool isRecording() const { return rec.state == RecState::armed || rec.state == RecState::recording; }
    Engine& getEngine() { return engine; }
    Sequencer& getSequencer() { return seq; }

    // Schedules this far past the end of the block (in steps, on top of one render quantum). Hits can be
    // humanized up to 22 % of a step early, so this must stay above 0.22.
    static constexpr double kLookaheadSteps = 0.35;

private:
    enum class Mode { idle, free, host };
    enum class RecState { off, armed, recording, finishing };

    void applySettings (const Settings& s);
    void pressPlay();
    void pressStop();
    void pressFill (int styleIndex, int lengthSteps);
    void audition (int lane);
    void pressRecord (bool takeBusy);
    void startPlayback();       // web startPlayback() (free-running)
    void stopPlayback();        // web Stop button
    void schedule (double until, const HostPosition& host);
    void emit (UiKind k, int32_t v, double time = 0) { ui.push ({ time, k, v, playIdCounter }); }
    void newPlayId() { ++playIdCounter; emit (UiKind::playId, playIdCounter); }
    double currentBpm (const HostPosition& host) const;
    double hostStepPpq (int64_t absStep) const;

    // SequencerListener
    void onHit (const Hit& hit) override;
    void onStepScheduled (int step, double time) override;
    void onFillUi (FillUi state, double time) override;

    double sr = 48000;
    Rng rng;
    Engine engine;
    Sequencer seq;
    Settings cur;
    bool haveSettings = false;
    bool prevPlayParam = false, prevFillTrigger = false;
    double lastDrive = -1;

    Mode mode = Mode::idle;
    double tempoNow = 120;
    // host sync
    int64_t nextAbsStep = 0;
    double blockPpq = 0, blockTime = 0, blockBpm = 120;  // host position at the start of the current block
    double expectedPpq = 0;
    bool hostWasPlaying = false;
    double nextScheduleTime = 0;                          // time of the first step not scheduled yet

    // MIDI out
    struct PendingMidi { uint64_t frame; uint8_t b0, b1, b2; };
    static constexpr int kMaxMidi = 4096;
    std::array<PendingMidi, kMaxMidi> midiQ {};
    int midiCount = 0;
    void queueMidi (uint64_t frame, uint8_t b0, uint8_t b1, uint8_t b2);

    // recorder
    struct {
        RecState state = RecState::off;
        double startTime = 0;
        uint64_t startFrame = 0, stopFrame = 0;
        double bpmStart = 120, bpmMin = 120, bpmMax = 120;
    } rec;
    TakeSink* takeSink = nullptr;
    bool auditioning = false;

    UiEventQueue ui;
    int32_t playIdCounter = 0;
};

} // namespace trommel
