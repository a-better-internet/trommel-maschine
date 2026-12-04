#include "Engine.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace trommel {

using namespace webaudio;

namespace {
OscType toOsc (Wave w)
{
    switch (w) {
        case Wave::sine: return OscType::sine;
        case Wave::square: return OscType::square;
        case Wave::sawtooth: return OscType::sawtooth;
        case Wave::triangle: return OscType::triangle;
    }
    return OscType::sine;
}
BiquadType toBiquad (FilterType f)
{
    switch (f) {
        case FilterType::lowpass: return BiquadType::lowpass;
        case FilterType::highpass: return BiquadType::highpass;
        case FilterType::bandpass: return BiquadType::bandpass;
    }
    return BiquadType::lowpass;
}
constexpr float kBiquadDefaultFrequency = 350.0f; // BiquadFilterNode.frequency default
constexpr float kOscDefaultFrequency = 440.0f;    // OscillatorNode.frequency default

// envelope(param, time, vol, attack, dur)
void envelope (ParamTimeline& g, double time, double vol, double attack, double dur)
{
    g = {};
    g.defaultValue = 1.0f; // GainNode.gain default
    g.add (ParamEvent::Type::set, 0.0001f, time);
    g.add (ParamEvent::Type::linear, (float) vol, time + attack);
    g.add (ParamEvent::Type::exponential, 0.0001f, time + attack + dur);
}
} // namespace

void Engine::prepare (double sampleRate, int maxVoices, int maxHitFilters)
{
    sr = sampleRate;
    tables.prepare (sr);
    noiseBuf.assign ((size_t) (sr * 3), 0.0f);
    voices.assign ((size_t) std::max (1, maxVoices), Voice {});
    freeList.clear();
    for (int i = (int) voices.size() - 1; i >= 0; --i) freeList.push_back (i);
    active.clear();
    active.reserve (voices.size());
    numActive = 0;
    hitFilters.assign ((size_t) std::max (1, maxHitFilters), HitFilter {});
    usedHitFilters.clear();
    usedHitFilters.reserve (hitFilters.size());
    pendingCurve.reserve (44100);
    makeDriveCurve (0.0, pendingCurve);
    shaper.reset();
    shaper.setCurve (pendingCurve.data(), (int) pendingCurve.size());
    curvePending = false;
    resetClock();
}

void Engine::fillNoise (Rng& rng)
{
    for (auto& s : noiseBuf) s = (float) (rng.next() * 2 - 1);
}

void Engine::setDrive (double amount)
{
    makeDriveCurve (amount, pendingCurve); // no reallocation: size is constant (44100)
    curvePending = true;
}

void Engine::cancelVoicesFrom (uint64_t frame)
{
    for (int k = (int) active.size() - 1; k >= 0; --k)
        if (voices[(size_t) active[(size_t) k]].start >= frame) freeVoice (k);
}

void Engine::silence()
{
    while (! active.empty()) freeVoice ((int) active.size() - 1);
    for (int i : usedHitFilters) hitFilters[(size_t) i] = HitFilter {};
    usedHitFilters.clear();
    currentHitFilter = -1;
    shaper.reset();
}

void Engine::resetClock()
{
    silence();
    nextQuantumFrame = 0;
    framesOut = 0;
    outPos = kQuantum;
    stolen = 0;
    silentQuanta = 1 << 20;
}

// ------------------------------------------------------------------ voice creation
Engine::Voice* Engine::allocVoice (uint64_t start)
{
    if (freeList.empty()) {
        // steal the voice that started first
        int victim = 0;
        for (int k = 1; k < (int) active.size(); ++k)
            if (voices[(size_t) active[(size_t) k]].start < voices[(size_t) active[(size_t) victim]].start) victim = k;
        freeVoice (victim);
        ++stolen;
    }
    const int idx = freeList.back();
    freeList.pop_back();
    Voice& v = voices[(size_t) idx];
    v = Voice {};
    v.start = start;
    active.push_back (idx);
    numActive = (int) active.size();
    return &v;
}

void Engine::freeVoice (int activeIndex)
{
    const int idx = active[(size_t) activeIndex];
    Voice& v = voices[(size_t) idx];
    if (v.hitFilter >= 0) {
        auto& hf = hitFilters[(size_t) v.hitFilter];
        hf.refs--;
        hf.lastEnd = std::max (hf.lastEnd, v.end);
    }
    active.erase (active.begin() + activeIndex);
    freeList.push_back (idx);
    numActive = (int) active.size();
}

void Engine::beginHit (double cutoff)
{
    currentHitCutoff = cutoff;
    currentHitFilter = -1;
}

void Engine::endHit()
{
    currentHitCutoff = 20000;
    currentHitFilter = -1;
}

void Engine::attach (Voice& v)
{
    if (currentHitCutoff >= 16000) return;
    if (currentHitFilter < 0) {
        for (int i = 0; i < (int) hitFilters.size(); ++i) {
            if (! hitFilters[(size_t) i].used) {
                auto& hf = hitFilters[(size_t) i];
                hf = HitFilter {};
                hf.used = true;
                // lp.frequency.value = nyq(cutoff); lp.Q.value = 0.5
                hf.c = BiquadCoefs::make (BiquadType::lowpass, nyq (currentHitCutoff), 0.5f, sr / 2);
                usedHitFilters.push_back (i);
                currentHitFilter = i;
                break;
            }
        }
        if (currentHitFilter < 0) return; // pool exhausted: the voice goes straight to the drive stage
    }
    v.hitFilter = currentHitFilter;
    hitFilters[(size_t) currentHitFilter].refs++;
}

void Engine::tone (double t, const ToneParams& p)
{
    const uint64_t start = timeToSampleFrame (t, sr, Rounding::up);
    Voice& v = *allocVoice (start);
    v.kind = Kind::tone;
    v.numOsc = 1;
    Osc& o = v.osc[0];
    o.type = toOsc (p.type);
    o.aRate = true;
    o.freq.defaultValue = kOscDefaultFrequency;
    o.freq.add (ParamEvent::Type::set, nyq (p.freq), t);
    if (p.end != 0) {
        const double sweep = std::isnan (p.sweep) ? p.dur * 0.5 : p.sweep;
        o.freq.add (ParamEvent::Type::exponential, nyq (p.end), t + sweep);
    }
    o.start = start;
    o.end = timeToSampleFrame (t + p.attack + p.dur + 0.05, sr, Rounding::up);
    o.startFrameOffset = t * sr - (double) start;
    envelope (v.gain, t, p.vol, p.attack, p.dur);
    v.end = o.end;
    attach (v);
}

void Engine::noise (double t, const NoiseParams& p, double offset)
{
    const uint64_t start = timeToSampleFrame (t, sr, Rounding::up);
    Voice& v = *allocVoice (start);
    v.kind = Kind::noise;
    const double len = p.attack + p.dur + 0.05;
    Grain& g = v.grain;
    g.start = start;
    g.startFrameOffset = t * sr - (double) start;
    g.readIndex = (double) timeToSampleFrame (offset, sr, Rounding::nearest);
    g.framesLeft = len * sr;
    // total frames rendered: ceil(len * sr - skipped sub-sample part)
    v.end = start + (uint64_t) std::max (0.0, std::ceil (g.framesLeft + std::min (0.0, g.startFrameOffset)));

    v.numFilters = 1;
    Filter& f = v.filters[0];
    const BiquadType bt = toBiquad (p.type);
    f.c = BiquadCoefs::make (bt, nyq (p.freq), (float) p.Q, sr / 2);
    f.cBefore = BiquadCoefs::make (bt, kBiquadDefaultFrequency, (float) p.Q, sr / 2);
    f.switchFrame = (uint64_t) std::ceil (t * sr); // frequency.setValueAtTime(nyq(freq), time)
    envelope (v.gain, t, p.vol, p.attack, p.dur);
    attach (v);
}

void Engine::metal (double t, const MetalParams& p)
{
    const uint64_t start = timeToSampleFrame (t, sr, Rounding::up);
    Voice& v = *allocVoice (start);
    v.kind = Kind::metal;
    v.numFilters = 2;
    v.filters[0].c = BiquadCoefs::make (BiquadType::bandpass, nyq (p.bp), 1.0f, sr / 2);   // bpf.Q.value = 1
    v.filters[1].c = BiquadCoefs::make (BiquadType::highpass, nyq (p.hp), 1.0f, sr / 2);   // hpf.Q default (1)
    for (auto& f : v.filters) f.cBefore = f.c;
    envelope (v.gain, t, p.vol, p.attack, p.dur);
    const uint64_t end = timeToSampleFrame (t + p.attack + p.dur + 0.05, sr, Rounding::up);
    v.numOsc = (int) data::kMetalRatios.size();
    for (int k = 0; k < v.numOsc; ++k) {
        Osc& o = v.osc[(size_t) k];
        o.type = OscType::square;
        o.aRate = false;
        o.kFreq = nyq (p.base * data::kMetalRatios[(size_t) k]);
        o.start = start;
        o.end = end;
        o.startFrameOffset = t * sr - (double) start;
    }
    v.end = end;
    attach (v);
}

void Engine::partials (double t, const PartialsParams& p)
{
    const uint64_t start = timeToSampleFrame (t, sr, Rounding::up);
    Voice& v = *allocVoice (start);
    v.kind = Kind::partials;
    v.numFilters = 1;
    v.filters[0].c = BiquadCoefs::make (toBiquad (p.filter), nyq (p.ff), (float) p.Q, sr / 2);
    v.filters[0].cBefore = v.filters[0].c;
    envelope (v.gain, t, p.vol, 0.001, p.dur);
    const uint64_t end = timeToSampleFrame (t + p.dur + 0.05, sr, Rounding::up);
    v.numOsc = 2;
    for (int k = 0; k < 2; ++k) {
        Osc& o = v.osc[(size_t) k];
        o.type = toOsc (p.type);
        o.aRate = false;
        o.kFreq = nyq (p.freqs[k]);
        o.start = start;
        o.end = end;
        o.startFrameOffset = t * sr - (double) start;
    }
    v.end = end;
    attach (v);
}

// ------------------------------------------------------------------ rendering
void Engine::renderOsc (Osc& o, uint64_t q0, float* dst)
{
    if (o.end <= q0 || o.start >= q0 + kQuantum) return;
    const bool first = o.start >= q0;
    int s = first ? (int) (o.start - q0) : 0;
    const int e = (int) std::min<uint64_t> (kQuantum, o.end - q0);
    // start_frame_offset > 0 (start time rounded down by TimeToSampleFrame): Chromium skips the first frame
    // and advances the phase by (1 - offset) frames' worth of the k-rate frequency (0 on the a-rate path).
    const bool skipFirst = first && o.startFrameOffset > 0;
    const int incrBase = first ? s + (skipFirst ? 1 : 0) : 0;
    if (skipFirst) ++s;
    if (e <= s) { if (first) o.vri = 0; return; }
    const unsigned N = (unsigned) tables.size();
    const unsigned mask = N - 1;
    const float rateScale = tables.rateScale();
    const float nyquist = (float) (sr / 2);
    const double Nd = (double) N, invN = 1.0 / Nd;

    if (o.aRate) {
        o.freq.fill (sr, q0, kQuantum, params.data());
        // Chromium quirk (oscillator_handler.cc): in the start quantum the sample-accurate phase increments
        // are read from the start of the quantum, not from the start frame.
        if (first) o.vri = 0; // a-rate path: start_frame_offset is applied with frequency == 0
        double vri = o.vri;
        for (int j = s; j < e; ++j) {
            const float f = std::clamp (params[(size_t) (j - incrBase)], -nyquist, nyquist);
            const float incr = f * rateScale;
            const float* lower; const float* higher; float factor;
            tables.waveData (o.type, f, lower, higher, factor);
            dst[j] += oscInterpolate (vri, std::fabs (incr), mask, factor, lower, higher);
            vri += incr;
            vri -= std::floor (vri * invN) * Nd;
        }
        o.vri = vri;
    } else {
        const float f = std::clamp (o.kFreq, -nyquist, nyquist);
        const float incr = f * rateScale;
        const float* lower; const float* higher; float factor;
        tables.waveData (o.type, f, lower, higher, factor);
        if (first) o.vri = o.startFrameOffset < 0 ? -o.startFrameOffset * f * rateScale
                         : skipFirst ? (1 - o.startFrameOffset) * f * rateScale : 0.0;
        double vri = o.vri;
        for (int j = s; j < e; ++j) {
            dst[j] += oscInterpolate (vri, std::fabs (incr), mask, factor, lower, higher);
            vri += incr;
            vri -= std::floor (vri * invN) * Nd;
        }
        o.vri = vri;
    }
}

void Engine::renderGrain (Grain& g, uint64_t q0, float* dst)
{
    if (g.done || g.start >= q0 + kQuantum) return;
    const bool first = g.start >= q0;
    const int s = first ? (int) (g.start - q0) : 0;
    if (first && g.startFrameOffset < 0) {
        const double skipped = -g.startFrameOffset;
        g.readIndex += skipped;
        g.framesLeft -= skipped;
    }
    const size_t bufLen = noiseBuf.size();
    int n = kQuantum - s;
    if (g.framesLeft <= 0) { g.done = true; return; }
    const double untilLimit = std::ceil (g.framesLeft);
    if (untilLimit < n) { n = (int) untilLimit; g.done = true; }
    if (g.readIndex >= (double) bufLen) { g.done = true; return; }
    for (int i = 0; i < n; ++i) {
        const unsigned r1 = (unsigned) g.readIndex;
        if (r1 >= bufLen) { g.done = true; break; }
        const double f = g.readIndex - r1;
        const unsigned r2 = r1 + 1 < bufLen ? r1 + 1 : r1;
        double sample;
        if (r1 == r2 && r1 >= 1) {
            const double s1 = noiseBuf[r1 - 1], s2 = noiseBuf[r1];
            sample = s2 + (s2 - s1) * f;
        } else {
            sample = (1.0 - f) * noiseBuf[r1] + f * noiseBuf[r2];
        }
        dst[s + i] += (float) sample;
        g.readIndex += 1.0;
    }
    g.framesLeft -= n;
}

void Engine::renderVoice (Voice& v, uint64_t q0, float* dst)
{
    std::fill (vbuf.begin(), vbuf.end(), 0.0f);
    if (v.kind == Kind::noise) renderGrain (v.grain, q0, vbuf.data());
    else for (int k = 0; k < v.numOsc; ++k) renderOsc (v.osc[(size_t) k], q0, vbuf.data());

    for (int k = 0; k < v.numFilters; ++k) {
        Filter& f = v.filters[(size_t) k];
        for (int j = 0; j < kQuantum; ++j) {
            const auto& c = q0 + (uint64_t) j < f.switchFrame ? f.cBefore : f.c;
            vbuf[(size_t) j] = f.s.tick (c, vbuf[(size_t) j]);
        }
        f.s.flushDenormals();
    }
    v.gain.fill (sr, q0, kQuantum, params.data());
    for (int j = 0; j < kQuantum; ++j) dst[j] += vbuf[(size_t) j] * params[(size_t) j];
}

void Engine::renderQuantum()
{
    const uint64_t q0 = nextQuantumFrame;
    if (curvePending) {
        shaper.setCurve (pendingCurve.data(), (int) pendingCurve.size());
        curvePending = false;
    }
    std::fill (bus.begin(), bus.end(), 0.0f);
    for (int i : usedHitFilters) std::fill (hitFilters[(size_t) i].in.begin(), hitFilters[(size_t) i].in.end(), 0.0f);

    // Chromium keeps the graph (and the shaper) processing while any source is scheduled or playing
    bool any = keepAlive || ! active.empty();
    for (int k = 0; k < (int) active.size(); ++k) {
        Voice& v = voices[(size_t) active[(size_t) k]];
        if (v.start >= q0 + kQuantum) continue;
        renderVoice (v, q0, v.hitFilter >= 0 ? hitFilters[(size_t) v.hitFilter].in.data() : bus.data());
    }
    for (int k = (int) active.size() - 1; k >= 0; --k)
        if (voices[(size_t) active[(size_t) k]].end <= q0 + kQuantum) freeVoice (k);

    for (int k = (int) usedHitFilters.size() - 1; k >= 0; --k) {
        auto& hf = hitFilters[(size_t) usedHitFilters[(size_t) k]];
        if (hf.refs > 0 || q0 < hf.lastEnd + 8 * kQuantum) {
            any = true;
            for (int j = 0; j < kQuantum; ++j) bus[(size_t) j] += hf.s.tick (hf.c, hf.in[(size_t) j]);
            hf.s.flushDenormals();
        }
        if (hf.refs <= 0 && q0 >= hf.lastEnd + 8 * kQuantum) {
            hf.used = false;
            usedHitFilters.erase (usedHitFilters.begin() + k);
        }
    }

    // WaveShaper -> master gain. Like Chromium, a silent input (no sources) produces true silence once the
    // shaper's latency/tail has passed instead of the curve's DC value at 0.
    static constexpr int kShaperTailQuanta = 4;
    if (any) silentQuanta = 0; else if (silentQuanta <= kShaperTailQuanta) ++silentQuanta;
    if (silentQuanta <= kShaperTailQuanta) {
        shaper.processQuantum (bus.data());
        for (int j = 0; j < kQuantum; ++j) outQ[(size_t) j] = bus[(size_t) j] * master;
    } else {
        std::fill (outQ.begin(), outQ.end(), 0.0f);
    }
    nextQuantumFrame += kQuantum;
}

void Engine::render (float* out, int numFrames)
{
    for (int i = 0; i < numFrames;) {
        if (outPos >= kQuantum) { renderQuantum(); outPos = 0; }
        const int n = std::min (numFrames - i, kQuantum - outPos);
        std::memcpy (out + i, outQ.data() + outPos, sizeof (float) * (size_t) n);
        outPos += n;
        i += n;
        framesOut += (uint64_t) n;
    }
}

} // namespace trommel
