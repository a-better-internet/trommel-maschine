#pragma once
// Re-implementation of the parts of Chromium's Web Audio engine that the web instrument uses, so the plugin
// renders the same signal the browser does. Behaviour follows Chromium's (BSD-licensed) sources:
//   periodic_wave_handler.cc / oscillator_handler.cc  — band-limited wave tables, table choice, interpolation
//   audio_param_handler.cc                            — setValueAtTime / linear / exponential ramp values
//   audio_buffer_source_handler.cc                    — grain playback incl. sub-sample start interpolation
//   audio_scheduled_source_handler.cc, audio_utilities.cc — start/stop frame rounding
//   biquad.cc                                         — RBJ biquad (lowpass/highpass Q in dB)
//   wave_shaper_handler.cc, up_sampler.cc, down_sampler.cc — curve lookup and 4x oversampling
// Everything here is allocation-free after construction / prepare().
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace trommel::webaudio {

constexpr int kQuantum = 128; // Web Audio render quantum

enum class Rounding { nearest, up };
// audio_utilities::TimeToSampleFrame (rounds at 1024x oversampling first)
inline uint64_t timeToSampleFrame (double time, double sampleRate, Rounding r)
{
    double frame = std::round (time * sampleRate * 1024.0) / 1024.0;
    frame = r == Rounding::up ? std::ceil (frame) : std::round (frame);
    return frame <= 0 ? 0 : (uint64_t) frame;
}

// ---------------------------------------------------------------- AudioParam timeline (subset)
struct ParamEvent {
    enum class Type : uint8_t { set, linear, exponential } type = Type::set;
    float value = 0;
    double time = 0;
};

// Up to 3 events: what the web code ever schedules on one param.
struct ParamTimeline {
    std::array<ParamEvent, 3> ev {};
    int count = 0;
    float defaultValue = 0;

    void add (ParamEvent::Type t, float v, double time) { if (count < 3) ev[(size_t) count++] = { t, v, time }; }
    // Values for frames [q0, q0 + n), exactly as AudioParamHandler computes them for a render quantum.
    void fill (double sampleRate, uint64_t q0, int n, float* out) const;
    // Constant (k-rate) value at the end of the timeline
    float finalValue() const { return count ? ev[(size_t) count - 1].value : defaultValue; }
};

// ---------------------------------------------------------------- PeriodicWave (built-in types)
enum class OscType { sine, square, sawtooth, triangle };

class WaveTables {
public:
    void prepare (double sampleRate);   // builds all four built-in waveforms
    int size() const { return tableSize; }
    float rateScale() const { return rateScale_; }
    // PeriodicWaveHandler::WaveDataForFundamentalFrequency
    void waveData (OscType t, float freq, const float*& lower, const float*& higher, float& factor) const;

private:
    int tableSize = 0;
    int numRanges = 0;
    float lowestFundamental = 0;
    float rateScale_ = 0;
    std::vector<float> data; // [type][range][tableSize]
    const float* table (OscType t, int range) const { return data.data() + ((size_t) t * (size_t) numRanges + (size_t) range) * (size_t) tableSize; }
};

// DoInterpolation(): linear / 3-point / 5-point Lagrange within each table, then linear between tables
float oscInterpolate (double virtualReadIndex, float incr, unsigned mask, float tableFactor,
                      const float* lower, const float* higher);

// ---------------------------------------------------------------- Biquad
enum class BiquadType { lowpass, highpass, bandpass };

struct BiquadCoefs {
    double b0 = 1, b1 = 0, b2 = 0, a1 = 0, a2 = 0;
    // frequency in Hz, Q as the AudioParam value (dB for lowpass/highpass), nyquist = sampleRate / 2
    static BiquadCoefs make (BiquadType type, double frequency, double Q, double nyquist);
};

struct BiquadState {
    double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
    void reset() { x1 = x2 = y1 = y2 = 0; }
    inline float tick (const BiquadCoefs& c, float x)
    {
        const float y = (float) (c.b0 * x + c.b1 * x1 + c.b2 * x2 - c.a1 * y1 - c.a2 * y2);
        x2 = x1; x1 = x; y2 = y1; y1 = y;
        return y;
    }
    void flushDenormals()
    {
        auto f = [] (double& v) { if (std::abs ((float) v) < 1.17549435e-38f) v = 0; };
        f (x1); f (x2); f (y1); f (y2);
    }
};

// ---------------------------------------------------------------- WaveShaper with 4x oversampling
class WaveShaper4x {
public:
    WaveShaper4x();
    void reset();
    void setCurve (const float* curve, int length); // copies (call from the audio thread between quanta)
    // Processes exactly one render quantum (kQuantum frames) in place.
    void processQuantum (float* io);

private:
    static void curveValues (float* io, int n, const float* curve, int len);

    // UpSampler (128-tap windowed sinc, odd samples) and DownSampler (256-tap half-band), streaming state
    struct Up {
        std::vector<float> hist;   // kernel history (convolver) + delay line
        std::vector<float> delay;
        int block = 0;
        void init (int blockSize);
        void process (const float* src, float* dst); // block -> 2*block
    };
    struct Down {
        std::vector<float> hist;   // reduced-kernel convolver history
        std::vector<float> input;  // half-kernel delay line
        std::vector<float> odd;
        int block = 0;             // input block size
        void init (int blockSize);
        void process (const float* src, float* dst); // block -> block/2
    };
    Up up1, up2;
    Down down2, down1;
    std::vector<float> curve;
    std::array<float, kQuantum * 2> tmp1 {};
    std::array<float, kQuantum * 4> tmp2 {};
};

// makeDriveCurve(amount) from the web code (44100 points)
void makeDriveCurve (double amount, std::vector<float>& out);

} // namespace trommel::webaudio
