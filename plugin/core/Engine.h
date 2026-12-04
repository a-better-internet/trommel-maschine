#pragma once
// The plugin's audio graph, equivalent to the web instrument's Web Audio graph:
//
//   voices (tone / noise / metal / partials) -> [per-hit lowpass] -> WaveShaper(drive, 4x) -> master gain -> out
//
// Rendering happens in 128-frame quanta on an absolute frame clock, like an AudioContext, so voice start
// frames, parameter automation and the wave shaper's block processing line up with Chromium.
// Real-time safe: all memory is allocated in prepare(); voices come from fixed pools.
#include "Rng.h"
#include "Sounds.h"
#include "Data.generated.h"
#include "WebAudio.h"
#include <array>
#include <cstdint>
#include <vector>

namespace trommel {

class Engine : public VoiceSink {
public:
    static constexpr int kQuantum = webaudio::kQuantum;

    // maxVoices: simultaneous voices (tone/noise/metal/partials each count as one); oldest is stolen when full
    void prepare (double sampleRate, int maxVoices = 1024, int maxHitFilters = 512);
    double sampleRate() const { return sr; }

    // initAudio(): the shared 3 s white-noise buffer, filled from the RNG (sr * 3 draws, Math.random() * 2 - 1)
    void fillNoise (Rng& rng);
    double noiseDuration() const { return (double) noiseBuf.size() / sr; }

    // driveNode.curve = makeDriveCurve(amount) / masterGain.gain.value = value. Applied from the next quantum.
    void setDrive (double amount);
    void setMaster (double gain) { master = (float) gain; }
    // While true the drive stage keeps processing with no voices, like Chromium while sources are scheduled
    // (the plugin sets it while the transport runs, so gaps between notes match the web output exactly)
    void setKeepAlive (bool on) { keepAlive = on; }

    // Removes voices that start at or after `frame` (not yet sounding); used when the host jumps
    void cancelVoicesFrom (uint64_t frame);
    // Kills all voices and clears filter / oversampler state (keeps the clock running)
    void silence();
    // Resets the clock to frame 0 as well (a new AudioContext)
    void resetClock();

    // Mono output. Any block size.
    void render (float* out, int numFrames);

    // ctx.currentTime equivalents
    uint64_t outputFrame() const { return framesOut; }                // frames handed out by render()
    double outputTime() const { return (double) framesOut / sr; }
    // Time of the first frame not rendered yet: anything scheduled at or after this is played sample-accurately
    double renderHorizon() const { return (double) nextQuantumFrame / sr; }

    int activeVoices() const { return numActive; }
    uint64_t stolenVoices() const { return stolen; }

    // ---- VoiceSink ----
    void beginHit (double cutoff) override;
    void endHit() override;
    void tone (double t, const ToneParams&) override;
    void noise (double t, const NoiseParams&, double offset) override;
    void metal (double t, const MetalParams&) override;
    void partials (double t, const PartialsParams&) override;

private:
    struct Osc {
        webaudio::OscType type = webaudio::OscType::sine;
        bool aRate = false;               // frequency has automation (tone) vs. .value (metal / partials)
        webaudio::ParamTimeline freq;     // a-rate
        float kFreq = 440;                // k-rate value
        uint64_t start = 0, end = 0;      // [start, end) frames
        double startFrameOffset = 0;      // t * sr - start (<= 0)
        double vri = 0;                   // virtual read index
    };
    struct Grain {                        // AudioBufferSourceNode.start(t, offset, len) on the noise buffer
        uint64_t start = 0;
        double startFrameOffset = 0;
        double readIndex = 0;
        double framesLeft = 0;            // grain_duration * sr - buffer_played_frames
        bool done = false;
    };
    struct Filter {
        webaudio::BiquadCoefs c, cBefore; // cBefore: coefficients before `switchFrame` (default 350 Hz)
        uint64_t switchFrame = 0;
        webaudio::BiquadState s;
    };
    enum class Kind : uint8_t { tone, noise, metal, partials };
    struct Voice {
        Kind kind = Kind::tone;
        int numOsc = 0;
        std::array<Osc, 6> osc;
        Grain grain;
        int numFilters = 0;
        std::array<Filter, 2> filters;
        webaudio::ParamTimeline gain;
        uint64_t start = 0, end = 0;
        int hitFilter = -1;
    };
    struct HitFilter {
        webaudio::BiquadCoefs c;
        webaudio::BiquadState s;
        int refs = 0;
        uint64_t lastEnd = 0;
        bool used = false;
        std::array<float, kQuantum> in {};
    };

    Voice* allocVoice (uint64_t start);
    void attach (Voice& v);
    void renderQuantum();
    void renderVoice (Voice& v, uint64_t q0, float* dst);
    void renderOsc (Osc& o, uint64_t q0, float* dst); // adds
    void renderGrain (Grain& g, uint64_t q0, float* dst);
    float nyq (double f) const { return (float) std::min (f, sr * 0.45); }
    void freeVoice (int activeIndex);

    double sr = 48000;
    webaudio::WaveTables tables;
    std::vector<float> noiseBuf;
    webaudio::WaveShaper4x shaper;
    std::vector<float> pendingCurve;
    bool curvePending = false;
    float master = 0.8f;
    bool keepAlive = false;

    std::vector<Voice> voices;
    std::vector<int> freeList;
    std::vector<int> active;      // indices into voices
    int numActive = 0;
    uint64_t stolen = 0;
    std::vector<HitFilter> hitFilters;
    std::vector<int> usedHitFilters;
    int currentHitFilter = -1;
    double currentHitCutoff = 20000;

    uint64_t nextQuantumFrame = 0;
    int silentQuanta = 1 << 20;
    uint64_t framesOut = 0;
    std::array<float, kQuantum> outQ {};
    int outPos = kQuantum;

    std::array<float, kQuantum> bus {}, vbuf {}, tmp {}, params {};
};

} // namespace trommel
