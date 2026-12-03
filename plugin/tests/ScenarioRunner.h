#pragma once
// Replays a reference scenario (tests/reference/scenarios.mjs) through the C++ port exactly the way the
// Chromium harness drives the web page: same state setup, same startPlayback(), same per-step event order.
#include "../core/Sequencer.h"
#include "../core/Sounds.h"
#include "support/MiniJson.h"
#include <cstring>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

namespace tmtest {

inline int soundIndex (const std::string& id)
{
    for (int i = 0; i < trommel::data::kNumSounds; ++i)
        if (id == trommel::data::kSounds[(size_t) i].id) return i;
    throw std::runtime_error ("unknown sound " + id);
}

inline int fillStyleIndex (const std::string& id)
{
    for (int i = 0; i < trommel::data::kNumFillStyles; ++i)
        if (id == trommel::data::kFillStyles[(size_t) i].id) return i;
    throw std::runtime_error ("unknown fill style " + id);
}

struct RecordedHit { trommel::Hit hit; uint64_t rngCalls; };

struct ScenarioState {
    double tempo = 120;
    std::vector<double> stepTimes;
    std::vector<RecordedHit> hits;
};

// Drives the sequencer. `sink` renders voices (may be a no-op); every hit goes through playSound so the
// noise-offset draws consume the shared Rng exactly like the web page. `onStepDone(time)` is called after
// each scheduled step (the level test uses it to render audio up to that point).
class ScenarioRunner : public trommel::SequencerListener {
public:
    ScenarioRunner (const minijson::Value& sc, trommel::VoiceSink& voiceSink)
        : scenario (sc), sink (voiceSink), rng ((uint32_t) sc["seed"].num()) , seq (rng)
    {
        sampleRate = sc.numOr ("sampleRate", 48000);
        seq.listener = this;
    }

    double sampleRate = 48000;
    double drive = 0, master = 0.8;

    // Called right after initAudio() would create the noise buffer: the sink can grab the same noise.
    std::function<void (trommel::Rng&, int numNoiseSamples)> makeNoiseBuffer;

    ScenarioState run()
    {
        const auto& sc = scenario;
        // ---- initial state ----
        seq.activePresets.fill (false);
        for (auto& p : sc["presets"].a) seq.activePresets[(size_t) p.integer()] = true;
        for (auto& [key, cfg] : sc["lanes"].o) {
            auto& tr = seq.tracks[(size_t) std::stoi (key)];
            if (cfg.has ("vol")) tr.vol = cfg["vol"].num();
            if (cfg.has ("pitch")) tr.pitch = cfg["pitch"].num();
            if (cfg.has ("muted")) tr.muted = cfg["muted"].boolean();
            if (cfg.has ("sound")) tr.sound = soundIndex (cfg["sound"].str());
            if (cfg.has ("pattern")) {
                const auto& p = cfg["pattern"].str();
                for (size_t k = 0; k < p.size(); ++k) tr.pattern[k] = p[k] - '0';
            }
        }
        st.tempo = sc["tempo"].num();
        seq.swing = sc["swing"].integer();
        drive = sc["drive"].num();
        master = sc["master"].num();
        seq.humanize = sc["humanize"].num() / 100.0;

        const int steps = sc["steps"].integer();
        applyEvents (0);

        // ---- startPlayback(): initAudio (3 s noise buffer), humanizer.reset(), step 0 at now + 0.05 ----
        const int noiseLen = (int) (sampleRate * 3);
        if (makeNoiseBuffer) makeNoiseBuffer (rng, noiseLen);
        else for (int i = 0; i < noiseLen; ++i) rng.next();
        seq.now = 0;
        seq.startFreeRun (0.0);
        // scheduler(): while (nextNoteTime < currentTime + 0.1) — always exactly step 0 here
        while (seq.nextNoteTime < seq.now + 0.1) { scheduleCurrent(); }
        for (int k = 1; k < steps; ++k) {
            applyEvents (k);
            st.stepTimes.push_back (seq.nextNoteTime);
            scheduleCurrent();
        }
        return st;
    }

    trommel::Rng& getRng() { return rng; }

private:
    void scheduleCurrent()
    {
        seq.scheduleNote (seq.currentStep, seq.nextNoteTime, st.tempo);
        seq.nextNote (st.tempo);
    }

    void applyEvents (int k)
    {
        for (auto& ev : scenario["events"].a) {
            if (ev["step"].integer() != k) continue;
            const auto& type = ev["type"].str();
            if (type == "fill") seq.fillButton (fillStyleIndex (ev["style"].str()), ev["length"].integer());
            else if (type == "tempo") st.tempo = ev["value"].num();
            else if (type == "swing") seq.swing = ev["value"].integer();
            else if (type == "humanize") seq.humanize = ev["value"].num() / 100.0;
            else if (type == "mute") seq.tracks[(size_t) ev["lane"].integer()].muted = ev["value"].boolean();
            else if (type == "vol") seq.tracks[(size_t) ev["lane"].integer()].vol = ev["value"].num();
            else if (type == "preset") seq.activePresets[(size_t) ev["idx"].integer()] = ev["on"].boolean();
            else if (type == "step") seq.tracks[(size_t) ev["lane"].integer()].pattern[(size_t) ev["index"].integer()] = ev["value"].integer();
            else throw std::runtime_error ("unknown event " + type);
        }
    }

    void onHit (const trommel::Hit& h) override
    {
        sink.hitCutoff = h.cutoff;
        trommel::playSound (h.sound, h.time, h.v, h.pitch, sink, rng, 3.0);
        sink.hitCutoff = 20000;
        st.hits.push_back ({ h, rng.callCount() });
    }

    const minijson::Value& scenario;
    trommel::VoiceSink& sink;
    trommel::Rng rng;
    trommel::Sequencer seq;
    ScenarioState st;
};

} // namespace tmtest
