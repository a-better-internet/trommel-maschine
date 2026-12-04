// Sample-by-sample comparison with Chromium renders of the web instrument (tests/reference/golden-waveforms.json).
// Reports the residual-to-signal ratio (energy of plugin - web over energy of web) for each render.
#include "../core/Engine.h"
#include "ScenarioRunner.h"
#include "support/Base64.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>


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
        const auto web = minijson::base64DecodeF32 (res["audioF32Base64"].str());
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
