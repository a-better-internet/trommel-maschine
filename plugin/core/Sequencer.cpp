#include "Sequencer.h"
#include <algorithm>
#include <cmath>
#include <string_view>

namespace trommel {

namespace {
// Lane indices (data::kLaneNames order)
enum Lane { KICK, SNARE, HIHAT, OPENHAT, TOM_LOW, TOM_MID, TOM_HIGH, CLAP, RIM, CYMBAL, PERC1, PERC2 };
static_assert (kNumLanes == 12, "lane enum out of date");

constexpr int TOMS_DOWN[3] = { TOM_HIGH, TOM_MID, TOM_LOW };

inline double clampN (double x, double lim) { return std::max (-lim, std::min (lim, x)); }

int fillTypeIndex (std::string_view id)
{
    for (int i = 0; i < data::kNumFillTypes; ++i)
        if (id == data::kFillTypes[(size_t) i]) return i;
    return 0;
}
} // namespace

Sequencer::Sequencer (Rng& r) : rng (r)
{
    // const humanizer = { feel: new Drift(3.0), dynamics: new Drift(5.0), ... }
    feel.init (3.0, rng);
    dynamics.init (5.0, rng);
    for (int l = 0; l < kNumLanes; ++l)
        tracks[(size_t) l].sound = data::kDefaultSound[(size_t) l];
}

double Sequencer::Drift::step (double dt, Rng& r)
{
    const double a = std::exp (-std::max (0.0, dt) / tau);
    x = x * a + std::sqrt (1 - a * a) * r.gauss();
    return x;
}

void Sequencer::resetHumanizer()
{
    feel.init (3.0, rng);
    dynamics.init (5.0, rng);
    for (auto& d : limbs) d.reset();
    for (auto& t : lastHit) t.reset();
}

void Sequencer::startFreeRun (double contextNow)
{
    resetHumanizer();
    currentStep = 0;
    nextNoteTime = contextNow + 0.05;
}

bool Sequencer::getCompositePattern (int lane, int step) const
{
    if (tracks[(size_t) lane].pattern[(size_t) step] > 0) return true;
    for (int p = 0; p < data::kNumPresets; ++p) {
        if (! activePresets[(size_t) p]) continue;
        const char* pat = data::kPresets[(size_t) p].patterns[(size_t) lane];
        if (pat != nullptr && pat[step] == '1') return true;
    }
    return false;
}

void Sequencer::fillButton (int styleIndex, int lengthSteps)
{
    if (fill.requested) { // second press cancels a queued fill
        fill.requested = false;
        if (listener) listener->onFillUi (fill.active ? SequencerListener::FillUi::playing : SequencerListener::FillUi::idle, now);
        return;
    }
    fill.requested = true;
    fill.style = styleIndex;
    fill.length = lengthSteps;
    if (! fill.active && listener) listener->onFillUi (SequencerListener::FillUi::armed, now);
}

void Sequencer::resetFill()
{
    fill.requested = false;
    fill.active = false;
    fill.crashPending = false;
    if (listener) listener->onFillUi (SequencerListener::FillUi::idle, now);
}

void Sequencer::nextNote (double bpm)
{
    const double secondsPerBeat = 60.0 / bpm;
    const double stepDuration = 0.25 * secondsPerBeat;
    const double swingAmount = ((double) swing / 100) * stepDuration * 0.5;

    if (currentStep % 2 == 0) nextNoteTime += stepDuration + swingAmount;
    else                      nextNoteTime += stepDuration - swingAmount;

    currentStep++;
    if (currentStep == kNumSteps) currentStep = 0;
}

void Sequencer::generateFill (int styleIndex, int len, FillPlan& out)
{
    std::string_view style = data::kFillStyles[(size_t) styleIndex].id;
    if (style == "auto") style = data::kFillTypes[(size_t) std::floor (rng.next() * data::kNumFillTypes)];

    out.style = fillTypeIndex (style);
    out.len = len;
    for (auto& c : out.count) c = 0;

    auto ramp = [len] (int i) { return 0.55 + 0.45 * ((double) i / std::max (1, len - 1)); };
    auto add = [&out] (int i, int lane, double vel, double offset = 0) {
        auto& n = out.count[(size_t) i];
        if (n < kMaxEventsPerStep)
            out.ev[(size_t) i][(size_t) n++] = { lane, std::min (1.0, vel), offset };
    };
    const double L = len;

    if (style == "toms") {
        int lanes[3] = { TOMS_DOWN[0], TOMS_DOWN[1], TOMS_DOWN[2] };
        if (rng.next() < 0.25) std::reverse (lanes, lanes + 3);
        for (int i = 0; i < len; i++) add (i, lanes[std::min (2, (int) std::floor (i * 3.0 / L))], ramp (i));
        for (int i = 0; i < len; i += 4) add (i, KICK, 0.8);
    } else if (style == "snare") {
        const double rollFrom = L - std::max (2.0, L / 4);
        for (int i = 0; i < len; i++) {
            add (i, SNARE, ramp (i) * 0.9);
            if (i >= rollFrom) add (i, SNARE, ramp (i) * 0.75, 0.5);
        }
    } else if (style == "build") {
        const double half = L / 2;
        for (int i = 0; i < len; i++) {
            if (i >= half || i % 2 == 0) add (i, SNARE, ramp (i));
            if (i % 4 == 0) add (i, KICK, 0.9);
        }
        add (len - 1, SNARE, 1, 0.5);
    } else if (style == "break") {
        const int seq[8] = { KICK, -1, SNARE, TOM_HIGH, KICK, TOM_MID, SNARE, TOM_LOW };
        for (int i = 0; i < len; i++) {
            const int lane = seq[(i - len + 64) % 8];
            if (lane >= 0) add (i, lane, ramp (i));
        }
        add (len - 1, SNARE, 1);
    } else if (style == "flams") {
        int tomIdx = 0;
        for (int i = 0; i < len; i++) {
            if (i % 2 == 0) {
                const int lane = i < L / 2 ? SNARE : TOMS_DOWN[tomIdx++ % 3];
                add (i, lane, ramp (i) * 0.45, -0.12);
                add (i, lane, ramp (i));
            }
            if (i % 4 == 0) add (i, KICK, 0.85);
        }
        add (len - 1, SNARE, 1);
    } else if (style == "triplets") {
        const int beats = len / 4, total = beats * 3;
        const int lanes4[4] = { SNARE, TOM_HIGH, TOM_MID, TOM_LOW };
        const int* lanes = total <= 3 ? TOMS_DOWN : lanes4;
        const int nLanes = total <= 3 ? 3 : 4;
        for (int b = 0; b < beats; b++) {
            add (b * 4, KICK, 0.85);
            for (int k = 0; k < 3; k++) {
                const int n = b * 3 + k, i = b * 4 + k;
                add (i, lanes[(int) std::floor ((double) (n * nLanes) / total)], ramp (i), (double) k / 3);
            }
        }
    } else if (style == "kit") {
        const int kit[4] = { SNARE, TOM_HIGH, TOM_MID, TOM_LOW };
        for (int i = 0; i < len; i++) {
            add (i, kit[i % 4], ramp (i));
            if (i % 4 == 3) add (i, KICK, 0.7);
        }
    } else if (style == "linear") {
        const double second = L / 2;
        for (int i = 0; i < len; i++) {
            const int pos = i % 3;
            const int lane = pos == 2 ? KICK : i < second ? SNARE : pos == 0 ? TOM_HIGH : TOM_LOW;
            add (i, lane, pos == 0 ? ramp (i) : ramp (i) * 0.6);
        }
        add (len - 1, TOM_LOW, 1);
    } else if (style == "ghosts") {
        for (int i = 0; i < len; i++) {
            const int pos = i % 4;
            if (pos == 0) add (i, KICK, 0.85);
            if (pos == 1) add (i, SNARE, 0.28);
            if (pos == 2) { add (i, SNARE, 0.35); add (i, SNARE, 0.25, 0.5); }
            if (pos == 3) add (i, SNARE, ramp (i));
            if (i % 2 == 0) add (i, HIHAT, 0.5);
        }
        add (len - 1, OPENHAT, 0.9);
    } else if (style == "gallop") {
        const double tomsFrom = L - std::min (4.0, L / 2);
        for (int i = 0; i < len; i++) {
            add (i, KICK, 0.6 + 0.3 * ((double) i / std::max (1, len - 1)));
            if (i < tomsFrom) { if (i % 2 == 0) add (i, SNARE, ramp (i)); }
            else add (i, TOMS_DOWN[std::min (2, (int) std::floor ((i - tomsFrom) * 3 / (L - tomsFrom)))], ramp (i));
        }
    } else if (style == "dropout") {
        const double pick = std::max (2.0, L / 4);
        for (int i = (int) (L - pick); i < len; i++) add (i, SNARE, 0.6 + 0.4 * ((i - (L - pick)) / (pick - 1)));
        add (len - 1, SNARE, 0.9, 0.5);
    } else if (style == "kickroll") {
        for (int i = 0; i < len; i++) {
            if (i >= L / 2 || i % 2 == 0) add (i, KICK, ramp (i));
            if (i >= L * 3 / 4) add (i, KICK, ramp (i) * 0.9, 0.5);
            add (i, HIHAT, ramp (i) * 0.5);
        }
        add (len - 1, SNARE, 1);
    } else if (style == "clap") {
        for (int i = 0; i < len; i++) {
            add (i, CLAP, ramp (i) * 0.9);
            add (i, HIHAT, ramp (i) * 0.6);
            if (i >= L / 2) add (i, HIHAT, ramp (i) * 0.5, 0.5);
            if (i % 4 == 0) add (i, KICK, 0.9);
        }
        add (len - 1, OPENHAT, 1);
    } else if (style == "stutter") {
        const int srcStep = kNumSteps - len;
        int lanes[kNumLanes]; int n = 0;
        for (int d = 0; d < kNumLanes; ++d) if (getCompositePattern (d, srcStep)) lanes[n++] = d;
        if (n == 0) { lanes[0] = KICK; lanes[1] = SNARE; n = 2; }
        for (int i = 0; i < len; i++) {
            if (i < L / 2 && i % 2 != 0) continue;
            for (int k = 0; k < n; ++k) add (i, lanes[k], ramp (i) * 0.9);
            if (i >= L * 3 / 4) for (int k = 0; k < n; ++k) add (i, lanes[k], ramp (i) * 0.8, 0.5);
        }
    } else if (style == "perc") {
        const int CLAVE[16] = { 1,0,0,1, 0,0,1,0, 0,0,1,0, 1,0,0,0 };
        const double rollFrom = L - std::max (2.0, L / 4);
        for (int i = 0; i < len; i++) {
            if (i < rollFrom) {
                add (i, PERC2, (i % 2 ? 0.55 : 0.8) * ramp (i));
                if (CLAVE[kNumSteps - len + i]) add (i, PERC1, 0.9);
            } else {
                add (i, TOM_HIGH, ramp (i) * 0.85);
                add (i, TOM_HIGH, ramp (i) * 0.7, 0.5);
            }
        }
    } else if (style == "paradiddle") {
        const char* STICKING = "RLRRLRLL";
        int tom = 0;
        for (int i = 0; i < len; i++) {
            const bool right = STICKING[i % 8] == 'R';
            const bool accent = i % 4 == 0;
            const int lane = right && i >= L / 2 ? TOMS_DOWN[std::min (2, tom++ >> 1)] : SNARE;
            add (i, lane, accent ? ramp (i) : ramp (i) * 0.55);
            if (accent) add (i, KICK, 0.8);
        }
        add (len - 1, TOM_LOW, 1);
    } else if (style == "blast") {
        const double tomsFrom = L - std::min (2.0, L / 2);
        for (int i = 0; i < len; i++) {
            if (i >= tomsFrom) { add (i, i == len - 1 ? TOM_LOW : TOM_MID, 1); add (i, KICK, 0.9); continue; }
            if (i % 2 == 0) { add (i, KICK, 0.9); add (i, HIHAT, 0.7); }
            else add (i, SNARE, 0.85 + 0.15 * ((double) i / len));
        }
    } else if (style == "swell") {
        for (int i = 0; i < len; i++) {
            for (double o : { 0.0, 0.5 }) {
                const double x = (i + o) / len;
                add (i, CYMBAL, 0.05 + 0.95 * x * x, o);
            }
        }
        add (len - 1, TOM_LOW, 1);
        add (len - 1, KICK, 0.9);
    } else if (style == "batucada") {
        const int TAMBORIM[16] = { 1,0,1,1, 0,1,0,1, 1,0,1,1, 0,1,0,1 };
        for (int i = 0; i < len; i++) {
            const int barStep = kNumSteps - len + i;
            if (barStep % 4 == 0) add (i, TOM_LOW, (barStep / 4) % 2 ? 1 : 0.6);
            add (i, SNARE, (i % 4 == 3 ? 0.9 : 0.45) * ramp (i));
            if (TAMBORIM[barStep]) add (i, PERC2, 0.75);
        }
        add (len - 1, SNARE, 1, 0.5);
    } else if (style == "breakchop") {
        const char CHOP[16] = { 'K',0,'K',0, 'S',0,'g','S', 0,'g','K','K', 'S','g',0,'S' };
        for (int i = 0; i < len; i++) {
            const char c = CHOP[kNumSteps - len + i];
            if (c == 'K') add (i, KICK, ramp (i));
            if (c == 'S') add (i, SNARE, ramp (i));
            if (c == 'g') add (i, SNARE, 0.3);
            if (i % 2 == 0) add (i, HIHAT, 0.5);
        }
        add (len - 1, SNARE, 0.8, 0.5);
    } else if (style == "traproll") {
        add (0, KICK, 1);
        for (int i = 0; i < len; i++) {
            const double q = (double) i / len;
            if (q < 0.5) {
                add (i, HIHAT, ramp (i) * 0.85, 0);
            } else if (q < 0.75) {
                const double subs[3] = { 0, 1.0 / 3, 2.0 / 3 };
                for (int k = 0; k < 3; ++k) add (i, HIHAT, ramp (i) * (k == 0 ? 0.85 : 0.6), subs[k]);
            } else {
                const double subs[2] = { 0, 0.5 };
                for (int k = 0; k < 2; ++k) add (i, HIHAT, ramp (i) * (k == 0 ? 0.85 : 0.6), subs[k]);
            }
        }
        add (len - 1, CLAP, 1);
    }
}

Sequencer::HumanizeResult Sequencer::humanizerApply (int lane, double time, double vel, const HumanizeInfo& info)
{
    const double kV = humanize;
    const double kT = std::pow (humanize, 1.3);
    const auto& limb = data::kLimbs[(size_t) lane];
    const bool inFill = info.inFill;
    const double sub = info.sub;
    const bool offHand = limb.hands && (info.step % 2 == 1 || sub != 0);

    if (! limbs[(size_t) lane]) { Drift d; d.init (0.8, rng); limbs[(size_t) lane] = d; }
    Drift& d = *limbs[(size_t) lane];
    const auto& last = lastHit[(size_t) lane];
    const double lx = d.step (! last ? 1.0 : std::min (4.0, time - *last), rng);
    lastHit[(size_t) lane] = time;

    // TIMING
    double dt = 0.007 * feel.x + 0.005 * lx;
    dt += 0.006 * limb.scatter * (inFill ? 1.3 : 1) * clampN (rng.gauss(), 2.5);
    dt += limb.pocket;
    if (offHand) dt += 0.003;
    if (inFill) dt -= 0.006 * info.fillProg;
    dt = clampN (dt * kT, info.stepDur * 0.22);

    // DYNAMICS
    const int pos = sub != 0 ? 1 : info.step % 4;
    const double metric = pos == 0 ? 1 : pos == 2 ? 0.88 : 0.76;
    double v = vel;
    v *= 1 - kV * (1 - metric) * (inFill ? 0.5 : 1);
    if (offHand) v *= 1 - 0.06 * kV;
    v *= 1 + 0.07 * kV * clampN (rng.gauss(), 2.5);
    v *= 1 + 0.06 * kV * dynamics.x;
    v = std::max (0.02, std::min (1.2, v));

    // TIMBRE
    const double darkness = std::max (0.0, std::min (1.0, 1 - v));
    const double cutoff = 20000 * std::pow (0.12, darkness * kV) * std::exp (0.1 * kV * rng.gauss());
    const double pitch = 1 + kV * (0.012 * (v - 0.85) + 0.003 * clampN (rng.gauss(), 2.5));

    return { time + dt, v, pitch, cutoff };
}

void Sequencer::playHit (int lane, double time, double vel, const HumanizeInfo* info)
{
    const Track& track = tracks[(size_t) lane];
    if (track.muted) return;
    double pitchMul = 1, cutoff = 20000;
    if (humanize > 0 && info != nullptr) {
        const auto h = humanizerApply (lane, time, vel, *info);
        time = h.time; vel = h.vel; pitchMul = h.pitch; cutoff = h.cutoff;
    }
    time = std::max (now + 0.001, time);
    const double v = track.vol * vel;
    if (v < 0.01) return;

    if (listener) {
        Hit hit;
        hit.lane = lane;
        hit.sound = track.sound;
        hit.time = time;
        hit.v = v;
        hit.pitch = track.pitch * pitchMul;
        hit.cutoff = cutoff;
        hit.step = info ? info->step : -1;
        listener->onHit (hit);
    }
}

void Sequencer::scheduleNote (int stepNumber, double time, double bpm)
{
    if (listener) listener->onStepScheduled (stepNumber, time);
    const double stepDuration = 0.25 * (60.0 / bpm);

    // hits: lane -> vel, in Map insertion order
    int order[kNumLanes]; double vel[kNumLanes]; bool has[kNumLanes] = {};
    int nHits = 0;
    auto setHit = [&] (int lane, double v) {
        if (! has[lane]) { has[lane] = true; order[nHits++] = lane; }
        vel[lane] = v;
    };

    if (fill.crashPending && stepNumber == 0) {
        fill.crashPending = false;
        setHit (CYMBAL, 1);
        setHit (KICK, 1);
        if (! fill.requested && listener) listener->onFillUi (SequencerListener::FillUi::idle, time);
    }

    if (fill.requested && ! fill.active && stepNumber == kNumSteps - fill.length) {
        fill.requested = false;
        generateFill (fill.style, fill.length, activePlan);
        fill.active = true;
        activePlan.start = stepNumber;
        if (listener) listener->onFillUi (SequencerListener::FillUi::playing, time);
    }

    bool hasFillProg = false;
    double fillProg = 0;
    int extraIdx = -1;
    if (fill.active && stepNumber >= activePlan.start) {
        const int idx = stepNumber - activePlan.start;
        fillProg = (double) (idx + 1) / activePlan.len;
        hasFillProg = true;
        extraIdx = idx;
        if (stepNumber == kNumSteps - 1) {
            fill.active = false;
            fill.crashPending = true;
        }
    } else {
        for (int d = 0; d < kNumLanes; ++d)
            if (! has[d] && getCompositePattern (d, stepNumber)) setHit (d, 1);
    }

    // humanizer.tick(stepDuration)
    feel.step (stepDuration, rng);
    dynamics.step (stepDuration, rng);

    for (int k = 0; k < nHits; ++k) {
        const HumanizeInfo info { stepNumber, 0, false, 0, stepDuration };
        playHit (order[k], time, vel[order[k]], &info);
    }
    if (extraIdx >= 0) {
        const int n = activePlan.count[(size_t) extraIdx];
        for (int k = 0; k < n; ++k) {
            const FillEvent ev = activePlan.ev[(size_t) extraIdx][(size_t) k];
            const HumanizeInfo info { stepNumber, ev.offset, hasFillProg, fillProg, stepDuration };
            playHit (ev.lane, time + ev.offset * stepDuration, ev.vel, &info);
        }
    }
}

} // namespace trommel
