// Tests of trommel::Instrument (what the plugin runs per audio block):
//   1. free-run parity: playing a reference scenario through Instrument::process with irregular block sizes
//      gives bit-identical audio to the offline path that the level / waveform parity tests check against
//      Chromium (so the incremental scheduler changes nothing), and one MIDI note per hit
//   2. host sync: note-on frames land exactly on the host's 16th grid (with swing), at several tempos and
//      sample rates; a loop jump neither doubles nor drops the downbeat; host stop stops
//   3. recording: the take starts on the downbeat, ends where scheduling had reached, matches the output
//   4. audition: sounds immediately, no MIDI
//   5. safety: 44.1-192 kHz, block sizes 1 / 17 / 1024 / 8192, everything on at maximum: finite and bounded
#include "../core/Engine.h"
#include "../core/Instrument.h"
#include "ScenarioRunner.h"
#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <map>
#include <memory>
#include <string>
#include <vector>

using namespace trommel;

namespace {
int failed = 0, checks = 0;
void check (bool ok, const std::string& what)
{
    ++checks;
    if (! ok) { ++failed; std::printf ("FAIL %s\n", what.c_str()); }
}

struct MidiLog : MidiOut {
    uint64_t blockStart = 0;
    struct Ev { uint64_t frame; uint8_t b0, b1, b2; };
    std::vector<Ev> ev;
    void midiEvent (int off, uint8_t b0, uint8_t b1, uint8_t b2) override { ev.push_back ({ blockStart + (uint64_t) off, b0, b1, b2 }); }
    std::vector<Ev> ons() const { std::vector<Ev> r; for (auto& e : ev) if ((e.b0 & 0xF0) == 0x90) r.push_back (e); return r; }
};

struct TakeLog : TakeSink {
    std::vector<float> audio;
    std::vector<TakeNote> notes;
    bool ended = false, cancelled = false;
    double endSr = 0, bpmStart = 0, bpmMin = 0, bpmMax = 0;
    void takeAudio (const float* m, int n) override { audio.insert (audio.end(), m, m + n); }
    void takeNote (const TakeNote& n) override { notes.push_back (n); }
    void takeEnd (double s, double a, double b, double c) override { ended = true; endSr = s; bpmStart = a; bpmMin = b; bpmMax = c; }
    void takeCancel() override { cancelled = true; }
};

// Deterministic irregular block sizes
struct Blocks {
    uint32_t x = 12345;
    std::vector<int> sizes;
    int next() { x = x * 1664525u + 1013904223u; return sizes[(x >> 16) % sizes.size()]; }
};

using Cmd = Instrument::Command;

// ---------------------------------------------------------------- 1. free-run parity
void freeRunParity (const char* goldenPath)
{
    const auto golden = minijson::parseFile (goldenPath);
    int tested = 0;
    for (const auto& res : golden["results"].a) {
        const auto& sc = res["scenario"];
        bool simple = true;   // only scenarios without mid-run events (the plugin applies those live)
        for (auto& ev : sc["events"].a) if (ev["step"].integer() != 0) simple = false;
        if (! simple) continue;
        const std::string name = sc["name"].str();
        const double sr = sc.numOr ("sampleRate", 48000);

        // reference: the offline path (Engine + ScenarioRunner), as in the level parity test
        Engine ref;
        ref.prepare (sr, 4096, 2048);
        tmtest::ScenarioRunner runner (sc, ref);
        runner.makeNoiseBuffer = [&ref] (Rng& rng, int) { ref.fillNoise (rng); };
        ref.setDrive (sc["drive"].num());
        ref.setMaster (sc["master"].num());
        ref.setKeepAlive (true);   // the transport runs for the whole compared span
        const auto st = runner.run();
        const double lastStep = st.stepTimes.empty() ? 0.05 : st.stepTimes.back();
        const int compare = (int) std::floor (lastStep * sr);
        std::vector<float> want ((size_t) compare);
        ref.render (want.data(), compare);
        int wantHits = 0;
        for (auto& h : st.hits) if (h.hit.time * sr < compare) ++wantHits;

        // plugin path
        Settings s;
        Sequencer defaults (*std::make_unique<Rng>());
        for (int l = 0; l < kNumLanes; ++l) {
            s.lanes[(size_t) l] = { defaults.tracks[(size_t) l].muted, defaults.tracks[(size_t) l].sound,
                                    defaults.tracks[(size_t) l].vol, defaults.tracks[(size_t) l].pitch };
        }
        for (auto& p : sc["presets"].a) s.presets[(size_t) p.integer()] = true;
        for (auto& [key, cfg] : sc["lanes"].o) {
            auto& ls = s.lanes[(size_t) std::stoi (key)];
            if (cfg.has ("vol")) ls.vol = cfg["vol"].num();
            if (cfg.has ("pitch")) ls.pitch = cfg["pitch"].num();
            if (cfg.has ("muted")) ls.mute = cfg["muted"].boolean();
            if (cfg.has ("sound")) ls.sound = tmtest::soundIndex (cfg["sound"].str());
            if (cfg.has ("pattern")) {
                const auto& p = cfg["pattern"].str();
                for (size_t k = 0; k < p.size(); ++k) s.steps[(size_t) std::stoi (key)][k] = (uint8_t) (p[k] - '0');
            }
        }
        s.tempo = sc["tempo"].num();
        s.swing = sc["swing"].integer();
        s.drive = sc["drive"].num();
        s.master = sc["master"].num();
        s.humanize = sc["humanize"].integer();
        s.followHost = false;
        std::vector<Cmd> cmds;
        for (auto& ev : sc["events"].a) {
            const auto& type = ev["type"].str();
            if (type == "fill") cmds.push_back ({ Cmd::Type::fill, tmtest::fillStyleIndex (ev["style"].str()), ev["length"].integer() });
            else if (type == "tempo") s.tempo = ev["value"].num();
            else if (type == "swing") s.swing = ev["value"].integer();
            else if (type == "humanize") s.humanize = ev["value"].integer();
            else if (type == "mute") s.lanes[(size_t) ev["lane"].integer()].mute = ev["value"].boolean();
            else if (type == "vol") s.lanes[(size_t) ev["lane"].integer()].vol = ev["value"].num();
            else if (type == "preset") s.presets[(size_t) ev["idx"].integer()] = ev["on"].boolean();
            else if (type == "step") s.steps[(size_t) ev["lane"].integer()][(size_t) ev["index"].integer()] = (uint8_t) ev["value"].integer();
        }
        cmds.push_back ({ Cmd::Type::play, 0, 0 });

        for (std::vector<int> sizes : { std::vector<int> { 1, 17, 128, 1024, 4096 }, std::vector<int> { 512 }, std::vector<int> { 37, 64 } }) {
            auto inst = std::make_unique<Instrument>();
            inst->prepare (sr, (uint32_t) sc["seed"].num());
            Blocks blocks { 12345, sizes };
            std::vector<float> got ((size_t) compare);
            MidiLog midi;
            HostPosition host;
            int pos = 0;
            bool first = true;
            while (pos < compare) {
                const int n = std::min (compare - pos, blocks.next());
                midi.blockStart = (uint64_t) pos;
                inst->process (s, host, first ? cmds.data() : nullptr, first ? (int) cmds.size() : 0, got.data() + pos, n, &midi, nullptr, false);
                first = false;
                pos += n;
            }
            double maxDiff = 0;
            int firstDiff = -1, worstAt = -1;
            for (int i = 0; i < compare; ++i) {
                const double d = std::abs (got[(size_t) i] - want[(size_t) i]);
                if (d > 0 && firstDiff < 0) firstDiff = i;
                if (d > maxDiff) { maxDiff = d; worstAt = i; }
            }
            if (getenv ("TM_VERBOSE") && maxDiff > 0)
                std::printf ("  %s first diff @%d (%g vs %g), worst @%d (%g vs %g)\n", name.c_str(), firstDiff, got[(size_t) firstDiff], want[(size_t) firstDiff],
                             worstAt, got[(size_t) worstAt], want[(size_t) worstAt]);
            const int ons = (int) midi.ons().size();
            const bool ok = maxDiff == 0 && ons == wantHits;
            check (ok, name + ": max sample diff " + std::to_string (maxDiff) + ", midi notes " + std::to_string (ons) + " / hits " + std::to_string (wantHits));
        }
        ++tested;
    }
    std::printf ("free-run parity: %d scenarios x 3 block-size patterns\n", tested);
}

Settings kickEveryStep (int swing)
{
    Settings s;
    s.followHost = true;
    s.swing = swing;
    for (int k = 0; k < kNumSteps; ++k) s.steps[0][(size_t) k] = 1;
    return s;
}

// Runs a host transport. ppqAt(frame) gives the host position at a block start, or < 0 for stopped.
template <typename PpqFn>
void runHost (Instrument& inst, const Settings& s, double bpm, int frames, int block, PpqFn ppqAt, MidiLog& midi,
              std::vector<float>* out = nullptr)
{
    std::vector<float> buf ((size_t) block);
    for (int pos = 0; pos < frames; pos += block) {
        const int n = std::min (block, frames - pos);
        HostPosition h;
        const double ppq = ppqAt (pos);
        h.playing = ppq >= 0;
        h.hasPpq = h.hasBpm = true;
        h.ppq = std::max (0.0, ppq);
        h.bpm = bpm;
        midi.blockStart = (uint64_t) pos;
        inst.process (s, h, nullptr, 0, buf.data(), n, &midi, nullptr, false);
        for (int i = 0; i < n; ++i) if (! std::isfinite (buf[(size_t) i])) { check (false, "non-finite output in host run"); return; }
        if (out) out->insert (out->end(), buf.begin(), buf.begin() + n);
    }
}

// ---------------------------------------------------------------- 2. host sync
void hostSync()
{
    int cases = 0;
    double worstFrames = 0;
    for (double sr : { 44100.0, 48000.0, 96000.0 })
        for (double bpm : { 87.0, 120.0, 174.5 })
            for (int swing : { 0, 37 })
                for (int block : { 64, 441, 1024 }) {
                    auto inst = std::make_unique<Instrument>();
                    inst->prepare (sr, 99);
                    const auto s = kickEveryStep (swing);
                    MidiLog midi;
                    const double ppqStart = 1.6;   // host starts mid-beat
                    const int frames = (int) (sr * 6);
                    runHost (*inst, s, bpm, frames, block, [&] (int f) { return ppqStart + f / sr * bpm / 60; }, midi);
                    const auto ons = midi.ons();
                    // expected: every 16th from ppq 1.75 on
                    int k = 7;
                    bool ok = ! ons.empty();
                    double worst = 0;
                    for (size_t i = 0; i < ons.size() && ok; ++i, ++k) {
                        const double ppq = k * 0.25 + (k % 2 ? swing / 100.0 * 0.125 : 0);
                        const double t = (ppq - ppqStart) * 60 / bpm;
                        // the host's ppq is a double, so an exact half-frame may round either way
                        const double d = std::abs ((double) ons[i].frame - t * sr);
                        worst = std::max (worst, d);
                        if (d > 0.5 + 1e-6) ok = false;
                    }
                    const int expectCount = (int) std::floor (((ppqStart + frames / sr * bpm / 60) - 1.75) * 4) + 1;
                    ok = ok && std::abs ((int) ons.size() - expectCount) <= 1;
                    worstFrames = std::max (worstFrames, worst);
                    check (ok, "host grid sr " + std::to_string ((int) sr) + " bpm " + std::to_string (bpm) + " swing "
                                   + std::to_string (swing) + " block " + std::to_string (block) + ": worst " + std::to_string (worst)
                                   + " frames, " + std::to_string (ons.size()) + " notes (expected ~" + std::to_string (expectCount) + ")");
                    ++cases;
                }
    std::printf ("host grid: %d cases, worst note-on offset from the exact grid time %.3f frames\n", cases, worstFrames);

    // Loop: host plays ppq 0..4 (one bar) twice. The downbeat at the loop point must sound exactly once.
    for (int block : { 32, 480, 2048 }) {
        const double sr = 48000, bpm = 120;
        auto inst = std::make_unique<Instrument>();
        inst->prepare (sr, 7);
        auto s = kickEveryStep (0);
        MidiLog midi;
        const int barFrames = (int) (sr * 2);   // 4 beats at 120
        // the host reports the position at each block start; it wraps at the bar like a DAW loop
        runHost (*inst, s, bpm, barFrames * 3, block, [&] (int f) { return std::fmod ((double) f, (double) barFrames) / sr * bpm / 60; }, midi);
        const auto ons = midi.ons();
        // count notes per 16th slot over three bars: expect exactly one per slot (48), allowing the loop
        // point to be detected one block late
        std::map<int, int> perSlot;
        for (auto& e : ons) perSlot[(int) std::floor ((double) e.frame / (sr * 0.125) + 0.5)]++;
        int doubled = 0;
        for (auto& [slot, c] : perSlot) if (c > 1) ++doubled;
        const bool ok = doubled == 0 && std::abs ((int) ons.size() - 48) <= 1;
        check (ok, "host loop block " + std::to_string (block) + ": " + std::to_string (ons.size()) + " notes, "
                       + std::to_string (doubled) + " doubled slots");
        // and no voice from beyond the loop end leaks: output after the last note decays
    }

    // Host stop: no notes after the stop, status "stopped" and playhead -1 reported
    {
        const double sr = 48000, bpm = 120;
        auto inst = std::make_unique<Instrument>();
        inst->prepare (sr, 3);
        auto s = kickEveryStep (0);
        MidiLog midi;
        const int stopFrame = 48000;
        runHost (*inst, s, bpm, 96000, 256, [&] (int f) { return f < stopFrame ? f / sr * bpm / 60 : -1.0; }, midi);
        uint64_t lastOn = 0;
        for (auto& e : midi.ons()) lastOn = std::max (lastOn, e.frame);
        // notes scheduled within the look-ahead before the stop may still play: at most one 16th late
        check (lastOn < (uint64_t) stopFrame + (uint64_t) (sr * 0.125), "host stop: last note at " + std::to_string (lastOn));
        bool sawStopped = false, sawPlayheadOff = false;
        UiEvent e;
        while (inst->uiEvents().pop (e)) {
            if (e.kind == UiKind::status && e.value == (int32_t) Status::stopped) sawStopped = true;
            if (e.kind == UiKind::playhead && e.value == -1) sawPlayheadOff = true;
        }
        check (sawStopped && sawPlayheadOff, "host stop: UI told stopped / playhead off");
        check (! inst->isPlaying(), "host stop: not playing");
    }

    // Follow Host off: host transport is ignored
    {
        auto inst = std::make_unique<Instrument>();
        inst->prepare (48000, 3);
        auto s = kickEveryStep (0);
        s.followHost = false;
        MidiLog midi;
        runHost (*inst, s, 120, 48000, 256, [&] (int f) { return f / 48000.0 * 2; }, midi);
        check (midi.ons().empty() && ! inst->isPlaying(), "follow host off: host transport ignored");
    }
}

// ---------------------------------------------------------------- 3. recording
void recording()
{
    for (double sr : { 44100.0, 96000.0 }) {
        auto inst = std::make_unique<Instrument>();
        inst->prepare (sr, 42);
        Settings s;
        s.followHost = false;
        s.presets[0] = true;
        s.humanize = 60;
        TakeLog take;
        MidiLog midi;
        std::vector<float> out;
        const int block = 300;
        std::vector<float> buf (block);
        const int recordAt = (int) (sr * 0.5), stopAt = (int) (sr * 4.2);
        bool recPressed = false, stopPressed = false;
        // press Record while stopped: starts playback; capture begins on the first downbeat
        Cmd rec { Cmd::Type::record, 0, 0 };
        for (int pos = 0; pos < (int) (sr * 6); pos += block) {
            const Cmd* c = nullptr;
            if (! recPressed && pos == 0) { c = &rec; recPressed = true; }
            else if (! stopPressed && pos >= stopAt) { c = &rec; stopPressed = true; }
            midi.blockStart = (uint64_t) pos;
            inst->process (s, {}, c, c ? 1 : 0, buf.data(), block, &midi, &take, false);
            out.insert (out.end(), buf.begin(), buf.end());
        }
        (void) recordAt;
        const uint64_t start = (uint64_t) std::floor (0.05 * sr + 0.5);   // step 0 at currentTime + 0.05
        bool same = take.audio.size() > 0 && start + take.audio.size() <= out.size();
        for (size_t i = 0; same && i < take.audio.size(); ++i) same = take.audio[i] == out[start + i];
        check (take.ended && ! take.cancelled && take.endSr == sr, "record: take ended at " + std::to_string ((int) sr));
        check (same, "record: take audio == output from the downbeat (" + std::to_string (take.audio.size()) + " frames)");
        const double len = (double) take.audio.size() / sr;
        check (len >= 4.2 - 0.05 - 0.01 && len < 4.2 + 0.3, "record: take length " + std::to_string (len) + " s");
        int ons = 0;
        bool notesInside = true;
        for (auto& n : take.notes) if (n.on) { ++ons; notesInside = notesInside && n.time >= 0 && n.time < len; }
        check (ons > 0 && notesInside, "record: " + std::to_string (ons) + " MIDI notes inside the take");
        check (take.bpmStart == 120 && take.bpmMin == 120 && take.bpmMax == 120, "record: bpm range");
    }
    // Record pressed twice before the downbeat: nothing captured, take cancelled
    {
        auto inst = std::make_unique<Instrument>();
        inst->prepare (48000, 1);
        Settings s;
        s.followHost = false;
        TakeLog take;
        std::vector<float> buf (64);
        Cmd rec { Cmd::Type::record, 0, 0 };
        inst->process (s, {}, &rec, 1, buf.data(), 64, nullptr, &take, false);
        inst->process (s, {}, &rec, 1, buf.data(), 64, nullptr, &take, false);
        check (take.cancelled && take.audio.empty() && ! take.ended, "record: cancel before downbeat");
    }
    // Take still being written: Record is ignored (web: recorder.finalizing)
    {
        auto inst = std::make_unique<Instrument>();
        inst->prepare (48000, 1);
        Settings s;
        std::vector<float> buf (64);
        Cmd rec { Cmd::Type::record, 0, 0 };
        inst->process (s, {}, &rec, 1, buf.data(), 64, nullptr, nullptr, true);
        check (! inst->isRecording() && ! inst->isPlaying(), "record: ignored while the last take is being written");
    }
}

// ---------------------------------------------------------------- 4. audition
void audition()
{
    auto inst = std::make_unique<Instrument>();
    inst->prepare (48000, 5);
    Settings s;
    s.lanes[0].mute = true;   // the web's audition ignores mute
    std::vector<float> buf (4800);
    MidiLog midi;
    Cmd a { Cmd::Type::audition, 0, 0 };
    inst->process (s, {}, &a, 1, buf.data(), (int) buf.size(), &midi, nullptr, false);
    double peak = 0, before = 0;
    for (int i = 0; i < (int) buf.size(); ++i) {
        const double a = std::abs (buf[(size_t) i]);
        if (i < 960) before = std::max (before, a); else peak = std::max (peak, a);
    }
    check (peak > 0.05 && midi.ev.empty() && ! inst->isPlaying(), "audition: sounds (peak " + std::to_string (peak) + "), no MIDI, transport stays stopped");
    // before +20 ms only the drive stage's DC offset (about -100 dB)
    check (before < 1e-5, "audition: silent before +20 ms (max " + std::to_string (before) + ")");
}

// ---------------------------------------------------------------- 5. safety
void safety()
{
    uint64_t maxStolen = 0;
    double maxPeak = 0;
    for (double sr : { 44100.0, 48000.0, 88200.0, 96000.0, 176400.0, 192000.0 })
        for (int block : { 1, 17, 1024, 8192 }) {
            auto inst = std::make_unique<Instrument>();
            inst->prepare (sr, 2024);
            Settings s;
            s.followHost = false;
            s.tempo = 200;
            s.drive = 1;
            s.master = 1;
            s.humanize = 100;
            s.swing = 100;
            s.presets.fill (true);
            for (auto& row : s.steps) row.fill (1);
            for (int l = 0; l < kNumLanes; ++l) { s.lanes[(size_t) l].vol = 1; s.lanes[(size_t) l].pitch = l % 2 ? 2.0 : 0.5; }
            const int seconds = block == 1 ? 2 : 8;
            const int frames = (int) (sr * seconds);
            std::vector<float> buf ((size_t) block);
            MidiLog midi;
            double peak = 0;
            bool finite = true;
            int fills = 0;
            for (int pos = 0, b = 0; pos < frames; pos += block, ++b) {
                std::vector<Cmd> cmds;
                if (pos == 0) cmds.push_back ({ Cmd::Type::play, 0, 0 });
                // a new fill every ~half second, cycling through every style and length
                if (pos / (int) (sr / 2) != (pos + block) / (int) (sr / 2)) {
                    cmds.push_back ({ Cmd::Type::fill, fills % data::kNumFillStyles, data::kFillLengths[(size_t) (fills % 3)].steps });
                    ++fills;
                }
                // change the sounds as it plays
                if (b % 97 == 0) for (int l = 0; l < kNumLanes; ++l) s.lanes[(size_t) l].sound = (s.lanes[(size_t) l].sound + 5) % data::kNumSounds;
                const int n = std::min (block, frames - pos);
                midi.blockStart = (uint64_t) pos;
                midi.ev.clear();
                inst->process (s, {}, cmds.data(), (int) cmds.size(), buf.data(), n, &midi, nullptr, false);
                for (int i = 0; i < n; ++i) {
                    if (! std::isfinite (buf[(size_t) i])) finite = false;
                    peak = std::max (peak, (double) std::abs (buf[(size_t) i]));
                }
                for (auto& e : midi.ev) if (e.frame < (uint64_t) pos || e.frame >= (uint64_t) (pos + n)) finite = false;
            }
            maxStolen = std::max (maxStolen, inst->getEngine().stolenVoices());
            maxPeak = std::max (maxPeak, peak);
            // the drive curve is bounded to [-1, 1]; master <= 1
            check (finite && peak <= 1.0001, "safety sr " + std::to_string ((int) sr) + " block " + std::to_string (block)
                                                 + ": peak " + std::to_string (peak) + (finite ? "" : " NON-FINITE / bad MIDI offset")
                                                 + ", stolen voices " + std::to_string (inst->getEngine().stolenVoices()));
            // stopping silences within the voices' tails, then the output is exactly 0
            Cmd stop { Cmd::Type::stop, 0, 0 };
            std::vector<float> tail ((size_t) (sr * 4));
            inst->process (s, {}, &stop, 1, tail.data(), (int) tail.size(), nullptr, nullptr, false);
            std::vector<float> after (4096);
            inst->process (s, {}, nullptr, 0, after.data(), (int) after.size(), nullptr, nullptr, false);
            bool silent = true;
            for (float x : after) silent = silent && x == 0;
            check (silent && inst->getEngine().activeVoices() == 0, "safety sr " + std::to_string ((int) sr) + ": silent after stop");
        }
    std::printf ("safety: 6 sample rates x 4 block sizes, everything on at maximum: peak %.3f, at most %llu voices stolen\n",
                 maxPeak, (unsigned long long) maxStolen);
}
} // namespace

int main (int argc, char** argv)
{
    freeRunParity (argc > 1 ? argv[1] : TM_GOLDEN_LEVELS);
    hostSync();
    recording();
    audition();
    safety();
    std::printf ("\n%d checks, %d failed\n", checks, failed);
    return failed == 0 ? 0 : 1;
}
