#include "WebAudio.h"
#include <algorithm>
#include <complex>
#include <cstring>
#include <limits>

namespace trommel::webaudio {

namespace {
constexpr double kPiD = 3.14159265358979323846;
}

// ============================================================== ParamTimeline
void ParamTimeline::fill (double sr, uint64_t q0, int n, float* out) const
{
    int w = 0;
    if (count == 0) { std::fill (out, out + n, defaultValue); return; }

    // HandleFirstEvent: default value until ceil(firstEventTime * sr)
    {
        const double firstFrame = std::ceil (ev[0].time * sr);
        while (w < n && (double) (q0 + (uint64_t) w) < firstFrame) out[w++] = defaultValue;
    }

    for (int i = 0; i < count && w < n; ++i) {
        const ParamEvent& e = ev[(size_t) i];
        const ParamEvent* next = i + 1 < count ? &ev[(size_t) i + 1] : nullptr;
        const double endFrame = next ? std::ceil (next->time * sr) : std::numeric_limits<double>::infinity();
        const int fillTo = (int) std::min<double> ((double) n, std::max (0.0, endFrame - (double) q0));
        if (fillTo <= w) continue;

        if (next && next->type == ParamEvent::Type::linear) {
            // ProcessLinearRamp
            const double time1 = e.time, time2 = next->time;
            const double delta = time2 - time1;
            const float k = delta <= std::numeric_limits<float>::min() ? 0.0f : (float) (1.0 / delta);
            const float value1 = e.value, valueDelta = next->value - e.value;
            for (; w < fillTo; ++w) {
                const float x = (float) (((double) (q0 + (uint64_t) w) / sr - time1) * k);
                out[w] = value1 + x * valueDelta;
            }
        } else if (next && next->type == ParamEvent::Type::exponential) {
            // ProcessExponentialRamp (pow at the first frame of the slice, then a running multiplier)
            const float value1 = e.value, value2 = next->value;
            const double time1 = e.time, time2 = next->time;
            if (value1 * value2 <= 0 || time1 >= time2) {
                for (; w < fillTo; ++w) out[w] = value1;
            } else {
                const double deltaTime = time2 - time1;
                const double numFrames = deltaTime * sr;
                const double multiplier = std::pow ((double) (value2 / value1), 1.0 / numFrames);
                double acc = value1 * std::pow (value2 / (double) value1, ((double) (q0 + (uint64_t) w) / sr - time1) / deltaTime);
                for (; w < fillTo; ++w) { out[w] = (float) acc; acc *= multiplier; }
            }
        } else {
            for (; w < fillTo; ++w) out[w] = e.value;
        }
    }
    // After the last event: hold its value
    const float last = ev[(size_t) count - 1].value;
    for (; w < n; ++w) out[w] = last;
}

// ============================================================== WaveTables
namespace {
void fftInPlace (std::vector<std::complex<double>>& a, bool inverse)
{
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) std::swap (a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const double ang = 2 * kPiD / (double) len * (inverse ? 1 : -1);
        const std::complex<double> wl (std::cos (ang), std::sin (ang));
        for (size_t i = 0; i < n; i += len) {
            std::complex<double> w (1);
            for (size_t j = 0; j < len / 2; ++j) {
                const auto u = a[i + j], v = a[i + j + len / 2] * w;
                a[i + j] = u + v;
                a[i + j + len / 2] = u - v;
                w *= wl;
            }
        }
    }
}
} // namespace

void WaveTables::prepare (double sampleRate)
{
    // GetPeriodicWaveSize
    tableSize = sampleRate <= 24000 ? 2048 : sampleRate <= 88200 ? 4096 : 16384;
    numRanges = (int) std::lround (3 * std::log2 ((float) tableSize));
    lowestFundamental = (float) sampleRate / (float) tableSize;
    rateScale_ = (float) tableSize / (float) sampleRate;

    const int half = tableSize / 2;
    data.assign ((size_t) 4 * (size_t) numRanges * (size_t) tableSize, 0.0f);
    std::vector<float> b ((size_t) half, 0.0f);
    std::vector<std::complex<double>> spec ((size_t) tableSize);

    for (int type = 0; type < 4; ++type) {
        // GenerateBasicWaveform: sine coefficients b[n] (float, as in Chromium)
        for (int n = 1; n < half; ++n) {
            const float piFactor = 2 / ((float) n * 3.14159265358979323846f);
            float c = 0;
            switch ((OscType) type) {
                case OscType::sine: c = n == 1 ? 1.0f : 0.0f; break;
                case OscType::square: c = (n & 1) ? 2 * piFactor : 0.0f; break;
                case OscType::sawtooth: c = piFactor * ((n & 1) ? 1.0f : -1.0f); break;
                case OscType::triangle: c = (n & 1) ? 2 * (piFactor * piFactor) * ((((n - 1) >> 1) & 1) ? -1.0f : 1.0f) : 0.0f; break;
            }
            b[(size_t) n] = c;
        }
        // CreateBandLimitedTables
        float normalization = 0.5f;
        for (int r = 0; r < numRanges; ++r) {
            const float centsToCull = (float) r * (1200.0f / 3.0f);
            const float cullingScale = (float) std::pow (2.0, -centsToCull / 1200.0f);
            const unsigned partials = (unsigned) (cullingScale * (float) half);
            std::fill (spec.begin(), spec.end(), std::complex<double> (0));
            for (int n = 1; n < half && (unsigned) n < partials + 1; ++n) {
                // x[k] = sum b[n] sin(2 pi n k / N): X[n] = -i N b / 2, X[N-n] = conj
                spec[(size_t) n] = std::complex<double> (0, -0.5 * b[(size_t) n]);
                spec[(size_t) (tableSize - n)] = std::complex<double> (0, 0.5 * b[(size_t) n]);
            }
            fftInPlace (spec, true);
            float* t = data.data() + ((size_t) type * (size_t) numRanges + (size_t) r) * (size_t) tableSize;
            for (int k = 0; k < tableSize; ++k) t[k] = (float) spec[(size_t) k].real();
            if (r == 0) {
                float mx = 0;
                for (int k = 0; k < tableSize; ++k) mx = std::max (mx, std::abs (t[k]));
                if (mx != 0) normalization = 1.0f / mx;
            }
            for (int k = 0; k < tableSize; ++k) t[k] *= normalization;
        }
    }
}

void WaveTables::waveData (OscType t, float freq, const float*& lower, const float*& higher, float& factor) const
{
    freq = std::fabs (freq);
    const float ratio = freq > 0 ? freq / lowestFundamental : 0.5f;
    const float cents = std::log2 (ratio) * 1200.0f;
    const float pitchRange = std::clamp (1 + cents / (1200.0f / 3.0f), 0.0f, (float) (numRanges - 1));
    const unsigned r1 = (unsigned) pitchRange;
    const unsigned r2 = r1 < (unsigned) numRanges - 1 ? r1 + 1 : r1;
    lower = table (t, (int) r2);
    higher = table (t, (int) r1);
    factor = pitchRange - (float) r1;
}

float oscInterpolate (double vri, float incr, unsigned mask, float tableFactor, const float* lower, const float* higher)
{
    double sLower = 0, sHigher = 0;
    unsigned i0 = (unsigned) vri;
    if (incr >= 0.3f) {
        const double f = (double) ((float) vri - (float) i0);
        const unsigned i1 = (i0 + 1) & mask;
        i0 &= mask;
        sHigher = (1 - f) * higher[i0] + f * higher[i1];
        sLower = (1 - f) * lower[i0] + f * lower[i1];
    } else if (incr >= 0.16f) {
        unsigned ri[3];
        for (int k = -1; k <= 1; ++k) ri[k + 1] = (i0 + (unsigned) k) & mask;
        const double t = vri - i0;
        const double a[3] = { 0.5 * t * (t - 1), 1 - t * t, 0.5 * t * (t + 1) };
        for (int k = 0; k < 3; ++k) { sLower += a[k] * lower[ri[k]]; sHigher += a[k] * higher[ri[k]]; }
    } else {
        unsigned ri[5];
        for (int k = -2; k <= 2; ++k) ri[k + 2] = (i0 + (unsigned) k) & mask;
        const double t = vri - i0, t2 = t * t;
        const double a[5] = { t * (t2 - 1) * (t - 2) / 24, -t * (t - 1) * (t2 - 4) / 6, (t2 - 1) * (t2 - 4) / 4,
                              -t * (t + 1) * (t2 - 4) / 6, t * (t2 - 1) * (t + 2) / 24 };
        for (int k = 0; k < 5; ++k) { sLower += a[k] * lower[ri[k]]; sHigher += a[k] * higher[ri[k]]; }
    }
    return (float) ((1 - tableFactor) * sHigher + tableFactor * sLower);
}

// ============================================================== Biquad
BiquadCoefs BiquadCoefs::make (BiquadType type, double frequency, double Q, double nyquist)
{
    BiquadCoefs c;
    auto set = [&c] (double b0, double b1, double b2, double a0, double a1, double a2) {
        const double inv = 1 / a0;
        c.b0 = b0 * inv; c.b1 = b1 * inv; c.b2 = b2 * inv; c.a1 = a1 * inv; c.a2 = a2 * inv;
    };
    const double f = frequency / nyquist;
    switch (type) {
        case BiquadType::lowpass: {
            const double cutoff = std::clamp (f, 0.0, 1.0);
            if (cutoff == 1) set (1, 0, 0, 1, 0, 0);
            else if (cutoff > 0) {
                const double res = std::pow (10.0, Q / 20);
                const double theta = kPiD * cutoff;
                const double alpha = std::sin (theta) / (2 * res);
                const double cosw = std::cos (theta);
                const double beta = (1 - cosw) / 2;
                set (beta, 2 * beta, beta, 1 + alpha, -2 * cosw, 1 - alpha);
            } else set (0, 0, 0, 1, 0, 0);
            break;
        }
        case BiquadType::highpass: {
            const double cutoff = std::clamp (f, 0.0, 1.0);
            if (cutoff == 1) set (0, 0, 0, 1, 0, 0);
            else if (cutoff > 0) {
                const double res = std::pow (10.0, Q / 20);
                const double theta = kPiD * cutoff;
                const double alpha = std::sin (theta) / (2 * res);
                const double cosw = std::cos (theta);
                const double beta = (1 + cosw) / 2;
                set (beta, -2 * beta, beta, 1 + alpha, -2 * cosw, 1 - alpha);
            } else set (1, 0, 0, 1, 0, 0);
            break;
        }
        case BiquadType::bandpass: {
            const double fr = std::max (0.0, f);
            const double q = std::max (0.0, Q);
            if (fr > 0 && fr < 1) {
                const double w0 = kPiD * fr;
                if (q > 0) {
                    const double alpha = std::sin (w0) / (2 * q);
                    const double k = std::cos (w0);
                    set (alpha, 0, -alpha, 1 + alpha, -2 * k, 1 - alpha);
                } else set (1, 0, 0, 1, 0, 0);
            } else set (0, 0, 0, 1, 0, 0);
            break;
        }
    }
    return c;
}

// ============================================================== WaveShaper 4x
namespace {
constexpr int kUpKernel = 128;
constexpr int kDownKernel = 256;

std::array<float, kUpKernel> makeUpKernel()
{
    std::array<float, kUpKernel> k {};
    const double alpha = 0.16, a0 = 0.5 * (1.0 - alpha), a1 = 0.5, a2 = 0.5 * alpha;
    const int n = kUpKernel, half = n / 2;
    const double off = -0.5;
    for (int i = 0; i < n; ++i) {
        const double s = kPiD * (i - half - off);
        const double sinc = ! s ? 1.0 : std::sin (s) / s;
        const double x = (i - off) / n;
        const double window = a0 - a1 * std::cos (2 * kPiD * x) + a2 * std::cos (2 * kPiD * 2.0 * x);
        k[(size_t) i] = (float) (sinc * window);
    }
    return k;
}

std::array<float, kDownKernel / 2> makeDownKernel()
{
    std::array<float, kDownKernel / 2> k {};
    const double alpha = 0.16, a0 = 0.5 * (1.0 - alpha), a1 = 0.5, a2 = 0.5 * alpha;
    const int n = kDownKernel, half = n / 2;
    for (int i = 1; i < n; i += 2) {
        const double s = 0.5 * kPiD * (i - half);
        double sinc = ! s ? 1.0 : std::sin (s) / s;
        sinc *= 0.5;
        const double x = (double) i / n;
        const double window = a0 - a1 * std::cos (2 * kPiD * x) + a2 * std::cos (2 * kPiD * 2.0 * x);
        k[(size_t) (i - 1) / 2] = (float) (sinc * window);
    }
    return k;
}

const std::array<float, kUpKernel>& upKernel() { static const auto k = makeUpKernel(); return k; }
const std::array<float, kDownKernel / 2>& downKernel() { static const auto k = makeDownKernel(); return k; }

// y[i] = sum_j kernel[j] * x[i - j]; `hist` holds (kernelSize - 1) past inputs followed by room for the block
template <size_t K>
void convolve (const std::array<float, K>& kernel, std::vector<float>& hist, const float* src, float* dst, int n)
{
    const int H = (int) K - 1;
    std::memcpy (hist.data() + H, src, sizeof (float) * (size_t) n);
    for (int i = 0; i < n; ++i) {
        const float* x = hist.data() + H + i; // x[0] = current input
        float sum = 0;
        for (int j = 0; j < (int) K; ++j) sum += kernel[(size_t) j] * x[-j];
        dst[i] = sum;
    }
    std::memmove (hist.data(), hist.data() + n, sizeof (float) * (size_t) H);
}
} // namespace

void WaveShaper4x::Up::init (int blockSize)
{
    block = blockSize;
    hist.assign ((size_t) (kUpKernel - 1 + blockSize), 0.0f);
    delay.assign ((size_t) (kUpKernel / 2 + blockSize), 0.0f);
}

void WaveShaper4x::Up::process (const float* src, float* dst)
{
    const int half = kUpKernel / 2;
    std::memcpy (delay.data() + half, src, sizeof (float) * (size_t) block);
    for (int i = 0; i < block; ++i) dst[i * 2] = delay[(size_t) i];
    float odd[512];
    convolve (upKernel(), hist, src, odd, block);
    for (int i = 0; i < block; ++i) dst[i * 2 + 1] = odd[i];
    std::memmove (delay.data(), delay.data() + block, sizeof (float) * (size_t) half);
}

void WaveShaper4x::Down::init (int blockSize)
{
    block = blockSize;
    hist.assign ((size_t) (kDownKernel / 2 - 1 + blockSize / 2), 0.0f);
    input.assign ((size_t) (kDownKernel / 2 + blockSize), 0.0f);
    odd.assign ((size_t) blockSize / 2, 0.0f);
}

void WaveShaper4x::Down::process (const float* src, float* dst)
{
    const int half = kDownKernel / 2;
    const int destFrames = block / 2;
    std::memcpy (input.data() + half, src, sizeof (float) * (size_t) block);
    const float* delayedInput = input.data() + half - 1;
    for (int i = 0; i < destFrames; ++i) odd[(size_t) i] = delayedInput[i * 2];
    convolve (downKernel(), hist, odd.data(), dst, destFrames);
    const float* delayedHalf = input.data();
    for (int i = 0; i < destFrames; ++i) dst[i] += 0.5f * delayedHalf[i * 2];
    std::memmove (input.data(), input.data() + block, sizeof (float) * (size_t) half);
}

WaveShaper4x::WaveShaper4x()
{
    up1.init (kQuantum);
    up2.init (kQuantum * 2);
    down2.init (kQuantum * 4);
    down1.init (kQuantum * 2);
    std::vector<float> c;
    makeDriveCurve (0.0, c);
    curve = c;
}

void WaveShaper4x::reset()
{
    up1.init (kQuantum);
    up2.init (kQuantum * 2);
    down2.init (kQuantum * 4);
    down1.init (kQuantum * 2);
}

void WaveShaper4x::setCurve (const float* c, int length)
{
    if ((int) curve.size() == length) std::memcpy (curve.data(), c, sizeof (float) * (size_t) length);
}

void WaveShaper4x::curveValues (float* io, int n, const float* curve, int len)
{
    // WaveShaperCurveValues: v = clamp((x + 1) * 0.5 * (len - 1), 0, len - 1), linear interpolation (float)
    const float scale = (float) (0.5 * (len - 1));
    const float maxIndex = (float) (len - 1);
    for (int k = 0; k < n; ++k) {
        float v = (io[k] + 1.0f) * scale;
        v = std::min (std::max (v, 0.0f), maxIndex);
        const int i1 = (int) v;
        const int i2 = std::min (i1 + 1, len - 1);
        const float f = v - (float) i1;
        io[k] = (1 - f) * curve[i1] + f * curve[i2];
    }
}

void WaveShaper4x::processQuantum (float* io)
{
    up1.process (io, tmp1.data());
    up2.process (tmp1.data(), tmp2.data());
    curveValues (tmp2.data(), kQuantum * 4, curve.data(), (int) curve.size());
    down2.process (tmp2.data(), tmp1.data());
    down1.process (tmp1.data(), io);
}

void makeDriveCurve (double amount, std::vector<float>& out)
{
    // const k = amount * 100, n = 44100, deg = Math.PI / 180;
    // curve[i] = ((3 + k) * x * 20 * deg) / (Math.PI + k * Math.abs(x)), x = i * 2 / n - 1
    const double k = amount * 100;
    const int n = 44100;
    const double deg = kPiD / 180;
    out.resize ((size_t) n);
    for (int i = 0; i < n; ++i) {
        const double x = (double) i * 2 / n - 1;
        out[(size_t) i] = (float) (((3 + k) * x * 20 * deg) / (kPiD + k * std::abs (x)));
    }
}

} // namespace trommel::webaudio
