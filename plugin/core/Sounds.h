#pragma once
// Port of the web SOUNDS table and of the four voice helpers' parameter handling
// (tone / noise / metal / partials). playSound() describes a sound as voices;
// the VoiceSink decides what to do with them (the Engine renders them, tests count them).
#include "Rng.h"
#include <limits>

namespace trommel {

enum class Wave { sine, square, sawtooth, triangle };
enum class FilterType { lowpass, highpass, bandpass };

struct ToneParams {
    double freq = 440;
    Wave type = Wave::sine;
    double dur = 0.1;
    double vol = 1;
    double end = 0;                                              // 0 = no sweep (JS: end = null)
    double sweep = std::numeric_limits<double>::quiet_NaN();     // NaN = dur * 0.5 (JS: sweep ?? dur * 0.5)
    double attack = 0.001;
};

struct NoiseParams {
    double dur = 0.1;
    double vol = 1;
    FilterType type = FilterType::highpass;
    double freq = 1000;
    double Q = 1;
    double attack = 0.001;
};

struct MetalParams {
    double dur = 0.1;
    double vol = 1;
    double base = 40;
    double bp = 10000;
    double hp = 7000;
    double attack = 0.001;
};

struct PartialsParams {
    double freqs[2] = { 0, 0 };
    Wave type = Wave::square;
    double dur = 0.1;
    double vol = 1;
    FilterType filter = FilterType::bandpass;
    double ff = 1000;
    double Q = 1;
};

class VoiceSink {
public:
    virtual ~VoiceSink() = default;
    // playHit's per-hit tone filter (voiceOut): every voice between beginHit/endHit goes through one lowpass
    // at nyq(cutoff), Q 0.5, when cutoff < 16000 (otherwise straight into the drive stage).
    virtual void beginHit (double /*cutoff*/) {}
    virtual void endHit() {}
    virtual void tone (double t, const ToneParams&) = 0;
    // offset = buffer read offset in seconds, already drawn from the Rng exactly like the web noise()
    virtual void noise (double t, const NoiseParams&, double offset) = 0;
    virtual void metal (double t, const MetalParams&) = 0;
    virtual void partials (double t, const PartialsParams&) = 0;
};

// SOUNDS[sound].play(t, v, p). noiseBufferDuration = noiseBuffer.duration (3 s).
void playSound (int sound, double t, double v, double p, VoiceSink& sink, Rng& rng, double noiseBufferDuration);

} // namespace trommel
