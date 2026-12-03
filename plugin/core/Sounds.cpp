#include "Sounds.h"
#include "Data.generated.h"
#include <algorithm>
#include <cstring>

namespace trommel {

namespace {

struct Ctx {
    VoiceSink& sink;
    Rng& rng;
    double bufDur;

    void tone (double t, const ToneParams& p) { sink.tone (t, p); }

    // JS: const len = attack + dur + 0.05;
    //     src.start(time, Math.random() * Math.max(0, noiseBuffer.duration - len - 0.01), len);
    void noise (double t, const NoiseParams& p)
    {
        const double len = p.attack + p.dur + 0.05;
        const double offset = rng.next() * std::max (0.0, bufDur - len - 0.01);
        sink.noise (t, p, offset);
    }
    void metal (double t, const MetalParams& p) { sink.metal (t, p); }
    void partials (double t, const PartialsParams& p) { sink.partials (t, p); }
};

using W = Wave;
using F = FilterType;

} // namespace

// Each case is a transcription of the matching SOUNDS entry in index.html (same voices, same order).
void playSound (int sound, double t, double v, double p, VoiceSink& sink, Rng& rng, double noiseBufferDuration)
{
    Ctx c { sink, rng, noiseBufferDuration };
    const char* id = data::kSounds[(size_t) sound].id;
    auto is = [id] (const char* s) { return std::strcmp (id, s) == 0; };

    // KICKS
    if (is ("kick_classic")) { c.tone (t, { .freq = 150 * p, .dur = 0.5, .vol = v, .end = 15 * p, .sweep = 0.25 }); }
    else if (is ("kick_808")) { c.tone (t, { .freq = 160 * p, .dur = 1.1, .vol = v, .end = 48 * p, .sweep = 0.06 }); }
    else if (is ("kick_909")) {
        c.tone (t, { .freq = 260 * p, .dur = 0.45, .vol = v, .end = 55 * p, .sweep = 0.07 });
        c.noise (t, { .dur = 0.012, .vol = v * 0.5, .type = F::highpass, .freq = 3000 });
    }
    else if (is ("kick_acoustic")) {
        c.tone (t, { .freq = 110 * p, .dur = 0.3, .vol = v, .end = 52 * p, .sweep = 0.05 });
        c.noise (t, { .dur = 0.04, .vol = v * 0.4, .type = F::lowpass, .freq = 1500 * p });
    }
    else if (is ("kick_sub")) { c.tone (t, { .freq = 70 * p, .dur = 1.4, .vol = v, .end = 38 * p, .sweep = 0.1 }); }
    else if (is ("kick_hard")) {
        c.tone (t, { .freq = 320 * p, .type = W::triangle, .dur = 0.35, .vol = v, .end = 48 * p, .sweep = 0.04 });
        c.tone (t, { .freq = 50 * p, .dur = 0.4, .vol = v * 0.6 });
        c.noise (t, { .dur = 0.015, .vol = v * 0.6, .type = F::highpass, .freq = 2000 });
    }

    // SNARES & CLAPS
    else if (is ("snare_classic")) {
        c.noise (t, { .dur = 0.2, .vol = v * 0.8, .type = F::highpass, .freq = 1000 * p });
        c.tone (t, { .freq = 200 * p, .type = W::triangle, .dur = 0.1, .vol = v * 0.5, .end = 20 * p, .sweep = 0.05 });
    }
    else if (is ("snare_808")) {
        c.tone (t, { .freq = 238 * p, .dur = 0.12, .vol = v * 0.5, .end = 180 * p, .sweep = 0.05 });
        c.tone (t, { .freq = 476 * p, .dur = 0.08, .vol = v * 0.3 });
        c.noise (t, { .dur = 0.18, .vol = v * 0.7, .type = F::highpass, .freq = 1800 * p });
    }
    else if (is ("snare_909")) {
        c.tone (t, { .freq = 330 * p, .type = W::triangle, .dur = 0.1, .vol = v * 0.6, .end = 180 * p, .sweep = 0.03 });
        c.noise (t, { .dur = 0.28, .vol = v * 0.8, .type = F::bandpass, .freq = 5000 * p, .Q = 0.6 });
    }
    else if (is ("snare_lofi")) {
        c.tone (t, { .freq = 185 * p, .dur = 0.12, .vol = v * 0.5, .end = 150 * p });
        c.noise (t, { .dur = 0.16, .vol = v * 0.8, .type = F::bandpass, .freq = 1800 * p, .Q = 1.2 });
    }
    else if (is ("snare_brush")) { c.noise (t, { .dur = 0.28, .vol = v * 0.45, .type = F::bandpass, .freq = 3500 * p, .Q = 0.8, .attack = 0.025 }); }
    else if (is ("rim_classic")) { c.tone (t, { .freq = 1500 * p, .type = W::square, .dur = 0.03, .vol = v }); }
    else if (is ("rimshot")) {
        c.tone (t, { .freq = 1700 * p, .type = W::triangle, .dur = 0.02, .vol = v });
        c.tone (t, { .freq = 450 * p, .dur = 0.05, .vol = v * 0.6 });
        c.noise (t, { .dur = 0.03, .vol = v * 0.5, .type = F::highpass, .freq = 2500 * p });
    }
    else if (is ("clap_classic")) {
        for (double o : { 0.0, 0.01, 0.02 })
            c.noise (t + o, { .dur = 0.15, .vol = v, .type = F::bandpass, .freq = 2000 * p });
    }
    else if (is ("clap_808")) {
        for (double o : { 0.0, 0.011, 0.023 })
            c.noise (t + o, { .dur = 0.02, .vol = v, .type = F::bandpass, .freq = 1200 * p, .Q = 1.5 });
        c.noise (t + 0.031, { .dur = 0.22, .vol = v * 0.8, .type = F::bandpass, .freq = 1200 * p, .Q = 1.5 });
    }
    else if (is ("snap")) {
        c.noise (t, { .dur = 0.05, .vol = v, .type = F::bandpass, .freq = 2800 * p, .Q = 3 });
        c.tone (t, { .freq = 1900 * p, .dur = 0.02, .vol = v * 0.3 });
    }

    // HATS & CYMBALS
    else if (is ("hat_classic")) { c.noise (t, { .dur = 0.05, .vol = v, .type = F::highpass, .freq = 5000 * p }); }
    else if (is ("hat_808c")) { c.metal (t, { .dur = 0.05, .vol = v * 0.7, .base = 40 * p }); }
    else if (is ("hat_open")) { c.metal (t, { .dur = 0.4, .vol = v * 0.6, .base = 40 * p }); }
    else if (is ("hat_pedal")) { c.metal (t, { .dur = 0.025, .vol = v * 0.5, .base = 40 * p, .bp = 9000, .attack = 0.005 }); }
    else if (is ("crash_classic")) { c.noise (t, { .dur = 0.6, .vol = v * 0.8, .type = F::highpass, .freq = 6000 * p }); }
    else if (is ("crash")) {
        c.metal (t, { .dur = 1.4, .vol = v * 0.45, .base = 60 * p, .bp = 8000 * p, .hp = 5000 * p });
        c.noise (t, { .dur = 1.2, .vol = v * 0.5, .type = F::highpass, .freq = 5000 * p });
    }
    else if (is ("ride")) {
        c.metal (t, { .dur = 1.0, .vol = v * 0.3, .base = 75 * p, .bp = 6000 * p, .hp = 3000 * p });
        c.noise (t, { .dur = 0.6, .vol = v * 0.2, .type = F::bandpass, .freq = 9000 * p, .Q = 0.5 });
    }
    else if (is ("ride_bell")) {
        c.tone (t, { .freq = 1180 * p, .dur = 0.9, .vol = v * 0.35 });
        c.tone (t, { .freq = 1764 * p, .dur = 0.6, .vol = v * 0.2 });
        c.metal (t, { .dur = 0.4, .vol = v * 0.2, .base = 80 * p, .bp = 5000, .hp = 2500 });
    }
    else if (is ("china")) {
        c.metal (t, { .dur = 1.0, .vol = v * 0.5, .base = 90 * p, .bp = 4000 * p, .hp = 2000 * p });
        c.noise (t, { .dur = 0.9, .vol = v * 0.5, .type = F::bandpass, .freq = 4500 * p, .Q = 0.7 });
    }
    else if (is ("splash")) {
        c.noise (t, { .dur = 0.35, .vol = v * 0.8, .type = F::highpass, .freq = 7000 * p });
        c.metal (t, { .dur = 0.3, .vol = v * 0.3, .base = 55 * p });
    }

    // TOMS
    else if (is ("tom_low")) { c.tone (t, { .freq = 100 * p, .dur = 0.3, .vol = v, .end = 10 * p, .sweep = 0.15 }); }
    else if (is ("tom_mid")) { c.tone (t, { .freq = 150 * p, .dur = 0.3, .vol = v, .end = 15 * p, .sweep = 0.15 }); }
    else if (is ("tom_high")) { c.tone (t, { .freq = 200 * p, .dur = 0.3, .vol = v, .end = 20 * p, .sweep = 0.15 }); }
    else if (is ("tom_floor")) {
        c.tone (t, { .freq = 85 * p, .dur = 0.5, .vol = v, .end = 60 * p, .sweep = 0.2 });
        c.noise (t, { .dur = 0.05, .vol = v * 0.3, .type = F::lowpass, .freq = 600 * p });
    }
    else if (is ("tom_808")) { c.tone (t, { .freq = 180 * p, .dur = 0.5, .vol = v, .end = 120 * p, .sweep = 0.25 }); }
    else if (is ("tom_syn")) {
        c.tone (t, { .freq = 450 * p, .type = W::triangle, .dur = 0.45, .vol = v, .end = 90 * p, .sweep = 0.35 });
        c.noise (t, { .dur = 0.05, .vol = v * 0.3, .type = F::bandpass, .freq = 1500 * p });
    }

    // PERCUSSION
    else if (is ("cowbell")) { c.partials (t, { .freqs = { 587 * p, 845 * p }, .dur = 0.3, .vol = v * 0.5, .ff = 1200 * p, .Q = 0.8 }); }
    else if (is ("agogo")) { c.partials (t, { .freqs = { 900 * p, 1350 * p }, .type = W::sine, .dur = 0.35, .vol = v * 0.5, .filter = F::highpass, .ff = 400 }); }
    else if (is ("clave")) { c.tone (t, { .freq = 2500 * p, .dur = 0.05, .vol = v * 0.7 }); }
    else if (is ("woodblock")) {
        c.tone (t, { .freq = 880 * p, .type = W::triangle, .dur = 0.07, .vol = v * 0.8 });
        c.tone (t, { .freq = 1760 * p, .dur = 0.03, .vol = v * 0.3 });
    }
    else if (is ("shaker")) { c.noise (t, { .dur = 0.07, .vol = v * 0.5, .type = F::highpass, .freq = 6500 * p, .attack = 0.02 }); }
    else if (is ("maracas")) { c.noise (t, { .dur = 0.035, .vol = v * 0.5, .type = F::highpass, .freq = 8000 * p, .attack = 0.005 }); }
    else if (is ("tambourine")) {
        c.metal (t, { .dur = 0.25, .vol = v * 0.4, .base = 120 * p, .bp = 9000, .hp = 6000 });
        c.noise (t, { .dur = 0.2, .vol = v * 0.4, .type = F::highpass, .freq = 7000 * p, .attack = 0.005 });
    }
    else if (is ("conga_hi")) { c.tone (t, { .freq = 330 * p, .dur = 0.2, .vol = v, .end = 300 * p, .sweep = 0.05 }); }
    else if (is ("conga_lo")) { c.tone (t, { .freq = 220 * p, .dur = 0.28, .vol = v, .end = 195 * p, .sweep = 0.05 }); }
    else if (is ("bongo")) { c.tone (t, { .freq = 480 * p, .dur = 0.12, .vol = v, .end = 440 * p, .sweep = 0.03 }); }
    else if (is ("timbale")) {
        c.tone (t, { .freq = 520 * p, .type = W::triangle, .dur = 0.35, .vol = v * 0.7 });
        c.noise (t, { .dur = 0.08, .vol = v * 0.3, .type = F::bandpass, .freq = 3000 * p });
    }
    else if (is ("triangle")) {
        c.tone (t, { .freq = 2600 * p, .dur = 1.2, .vol = v * 0.25 });
        c.tone (t, { .freq = 5200 * p, .dur = 0.8, .vol = v * 0.12 });
        c.tone (t, { .freq = 7800 * p, .dur = 0.5, .vol = v * 0.06 });
    }

    // FX
    else if (is ("zap")) { c.tone (t, { .freq = 3000 * p, .type = W::sawtooth, .dur = 0.18, .vol = v * 0.4, .end = 80 * p, .sweep = 0.15 }); }
    else if (is ("blip")) { c.tone (t, { .freq = 1320 * p, .type = W::square, .dur = 0.06, .vol = v * 0.3 }); }
    else if (is ("noise_burst")) { c.noise (t, { .dur = 0.15, .vol = v * 0.6, .type = F::lowpass, .freq = 8000 * p }); }
    else if (is ("swell")) { c.noise (t, { .dur = 0.08, .vol = v * 0.6, .type = F::highpass, .freq = 4000 * p, .attack = 0.35 }); }
}

} // namespace trommel
