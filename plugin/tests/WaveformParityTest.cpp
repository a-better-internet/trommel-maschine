// Sample-by-sample comparison with Chromium renders of the web instrument (tests/reference/golden-waveforms.json).
// Reports the residual-to-signal ratio (energy of plugin - web over energy of web) for each render.
#include "../core/Engine.h"
#include "ScenarioRunner.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {
std::vector<float> decodeF32 (const std::string& b64)
{
    static int8_t map[256];
    static bool init = false;
    if (! init) {
        std::memset (map, -1, sizeof map);
        const char* a = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        for (int i = 0; i < 64; ++i) map[(unsigned char) a[i]] = (int8_t) i;
        init = true;
    }
    std::vector<uint8_t> bytes;
    bytes.reserve (b64.size() * 3 / 4);
    uint32_t acc = 0; int bits = 0;
    for (unsigned char c : b64) {
        if (map[c] < 0) continue;
        acc = (acc << 6) | (uint32_t) map[c]; bits += 6;
        if (bits >= 8) { bits -= 8; bytes.push_back ((uint8_t) ((acc >> bits) & 0xFF)); }
    }
    std::vector<float> out (bytes.size() / 4);
    std::memcpy (out.data(), bytes.data(), out.size() * 4);
    return out;
}
}

int main (int argc, char** argv)
{
    const std::string path = argc > 1 ? argv[1] : TM_GOLDEN_WAVEFORMS;
    const auto golden = minijson::parseFile (path);
    const double limitDb = -40.0;
    int failed = 0;
    for (const auto& res : golden["results"].a) {
        const auto& sc = res["scenario"];
        const double sr = sc.numOr ("sampleRate", 48000);
        trommel::Engine engine;
        engine.prepare (sr, 4096, 2048);
        tmtest::ScenarioRunner runner (sc, engine);
        runner.makeNoiseBuffer = [&engine] (trommel::Rng& rng, int) { engine.fillNoise (rng); };
        engine.setDrive (sc["drive"].num());
        engine.setMaster (sc["master"].num());
        runner.run();
        const auto web = decodeF32 (res["audioF32Base64"].str());
        std::vector<float> out (web.size());
        engine.render (out.data(), (int) out.size());
        double sig = 0, err = 0, maxErr = 0;
        for (size_t i = 0; i < web.size(); ++i) {
            const double d = (double) out[i] - web[i];
            sig += (double) web[i] * web[i];
            err += d * d;
            maxErr = std::max (maxErr, std::abs (d));
        }
        const double ratio = 10 * std::log10 (std::max (err, 1e-30) / std::max (sig, 1e-30));
        const bool ok = ratio <= limitDb && sig > 0;
        if (! ok) ++failed;
        std::printf ("%s %-26s %zu samples @ %.0f Hz: residual/signal %.1f dB, max |diff| %.2e\n",
                     ok ? "ok  " : "FAIL", sc["name"].str().c_str(), web.size(), sr, ratio, maxErr);
    }
    std::printf ("waveform parity: %zu renders, %d failed (limit %.0f dB)\n", golden["results"].size(), failed, limitDb);
    return failed == 0 ? 0 : 1;
}
