#pragma once
// Line-for-line port of the web instrument's note logic (index.html):
//   getCompositePattern, nextNote, scheduleNote, generateFill, the fill click handler,
//   Drift / humanizer, and the "what to play" half of playHit.
// "When to play" (free-run clock vs. DAW playhead) lives in the plugin processor.
// Every random number is drawn from the shared Rng in the same order as the JS.
#include "Data.generated.h"
#include "Rng.h"
#include <array>
#include <optional>

namespace trommel {

constexpr int kNumLanes = data::kNumLanes;
constexpr int kNumSteps = data::kNumSteps;

// One sound to trigger, after humanization (the web's sound.play(time, v, pitch) call)
struct Hit {
    int lane = 0;
    int sound = 0;
    double time = 0;    // seconds on the engine clock
    double v = 0;       // track.vol * velocity
    double pitch = 1;   // track.pitch * humanize pitch
    double cutoff = 20000;
    int step = 0;
};

class SequencerListener {
public:
    virtual ~SequencerListener() = default;
    // Must trigger the sound immediately (the engine draws its noise offsets from the same Rng).
    virtual void onHit (const Hit& hit) = 0;
    // atAudioTime(time, ...) equivalents
    virtual void onStepScheduled (int /*step*/, double /*time*/) {}
    enum class FillUi { idle, armed, playing };
    virtual void onFillUi (FillUi /*state*/, double /*time*/) {}
};

class Sequencer {
public:
    explicit Sequencer (Rng& rng);

    struct Track {
        double vol = data::kLaneVolume.def;
        double pitch = data::kLanePitch.def;
        bool muted = false;
        int sound = 0;
        std::array<int, kNumSteps> pattern {};
    };

    // ---- state (mirrors the JS globals) ----
    std::array<Track, kNumLanes> tracks;
    std::array<bool, data::kNumPresets> activePresets {};
    double humanize = 0;          // 0..1 (slider / 100)
    int swing = 0;                // 0..100
    double now = 0;               // ctx.currentTime equivalent, for the playHit clamp
    int currentStep = 0;
    double nextNoteTime = 0;
    SequencerListener* listener = nullptr;

    // ---- commands ----
    // The Fill button: toggles a queued fill. styleIndex = index into data::kFillStyles, lengthSteps = 4/8/16.
    void fillButton (int styleIndex, int lengthSteps);
    bool fillRequested() const { return fill.requested; }
    bool fillActive() const { return fill.active; }
    void resetFill();                       // Stop button
    void resetHumanizer();                  // startPlayback: humanizer.reset()
    void startFreeRun (double contextNow);  // startPlayback: reset humanizer, step 0 at now + 0.05

    bool getCompositePattern (int lane, int step) const;
    // scheduleNote(stepNumber, time) with stepDuration = 0.25 * (60 / bpm)
    void scheduleNote (int stepNumber, double time, double bpm);
    // nextNote(): advances currentStep / nextNoteTime by one swung 16th at `bpm`
    void nextNote (double bpm);

    // Pure fill generator (exposed for tests). Writes into `out`.
    struct FillEvent { int lane; double vel; double offset; };
    static constexpr int kMaxEventsPerStep = 32;
    struct FillPlan {
        int style = 0;  // index into data::kFillTypes
        int len = 0;
        int start = 0;
        std::array<std::array<FillEvent, kMaxEventsPerStep>, kNumSteps> ev {};
        std::array<int, kNumSteps> count {};
    };
    void generateFill (int styleIndex, int len, FillPlan& out);

private:
    struct Drift {
        double tau = 1, x = 0;
        void init (double t, Rng& r) { tau = t; x = r.gauss(); }
        double step (double dt, Rng& r);
    };
    struct HumanizeInfo { int step; double sub; bool inFill; double fillProg; double stepDur; };
    struct HumanizeResult { double time, vel, pitch, cutoff; };

    HumanizeResult humanizerApply (int lane, double time, double vel, const HumanizeInfo& info);
    void playHit (int lane, double time, double vel, const HumanizeInfo* info);

    Rng& rng;

    // humanizer state
    Drift feel, dynamics;
    std::array<std::optional<Drift>, kNumLanes> limbs;
    std::array<std::optional<double>, kNumLanes> lastHit;

    // fill state
    struct {
        bool requested = false;
        bool active = false;
        bool crashPending = false;
        int style = 0;    // index into kFillStyles
        int length = 8;
    } fill;
    FillPlan activePlan;
};

} // namespace trommel
