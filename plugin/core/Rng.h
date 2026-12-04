#pragma once
#include <cmath>
#include <cstdint>

namespace trommel { inline constexpr double kPi = 3.141592653589793; }

namespace trommel {

// mulberry32: the same generator the reference harness installs as Math.random in Chromium,
// so the C++ port consumes an identical random stream (bit-exact, 32-bit unsigned math).
class Rng {
public:
    explicit Rng (uint32_t seed = 0x5EED1234u) : state (seed) {}

    void seed (uint32_t s) { state = s; calls = 0; }

    // JS: a = a + 0x6D2B79F5 | 0; t = Math.imul(a ^ a >>> 15, 1 | a);
    //     t = t + Math.imul(t ^ t >>> 7, 61 | t) ^ t; return ((t ^ t >>> 14) >>> 0) / 4294967296;
    double next()
    {
        ++calls;
        state += 0x6D2B79F5u;
        uint32_t t = (state ^ (state >> 15)) * (1u | state);
        t = (t + ((t ^ (t >> 7)) * (61u | t))) ^ t;
        return (double) (t ^ (t >> 14)) / 4294967296.0;
    }

    // Box-Muller, identical call pattern to the web gauss()
    double gauss()
    {
        double u = 0, v = 0;
        while (u <= 0) u = next();   // next() is in [0, 1): same as the web's `while (u === 0)`
        while (v <= 0) v = next();
        return std::sqrt (-2.0 * std::log (u)) * std::cos (2.0 * kPi * v);
    }

    uint64_t callCount() const { return calls; }

private:
    uint32_t state;
    uint64_t calls = 0;
};

} // namespace trommel
