// Level parity against the web instrument rendered by Chromium's OfflineAudioContext
// (tests/reference/golden-levels.json): RMS per 250 ms window, overall RMS and peak.
//   tm_level_parity [golden.json] [--dump <name-substring> <out.f32>]
#include "../core/Engine.h"
#include "ScenarioRunner.h"
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

namespace {
double db (double x) { return 20 * std::log10 (std::max (x, 1e-9)); }
}

int main (int argc, char** argv)
{
    std::string path = TM_GOLDEN_LEVELS, dumpName, dumpPath;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp (argv[i], "--dump") == 0 && i + 2 < argc) { dumpName = argv[i + 1]; dumpPath = argv[i + 2]; i += 2; }
        else path = argv[i];
    }
    const auto golden = minijson::parseFile (path);
    // Tolerances (dB): overall RMS, each 250 ms window with signal (> -60 dBFS), peak
    const double tolAll = 0.75, tolWin = 1.5, tolPeak = 2.0;

    int failed = 0;
    double worstAll = 0, worstWin = 0, worstPeak = 0;
    std::string worstAllName, worstWinName, worstPeakName;
    for (const auto& res : golden["results"].a) {
        const auto& sc = res["scenario"];
        const std::string name = sc["name"].str();
        const double sr = sc.numOr ("sampleRate", 48000);

        trommel::Engine engine;
        engine.prepare (sr, 4096, 2048);
        trommel::VoiceSink& sink = engine;
        tmtest::ScenarioRunner runner (sc, sink);
        runner.makeNoiseBuffer = [&engine] (trommel::Rng& rng, int) { engine.fillNoise (rng); };
        engine.setDrive (sc["drive"].num());
        engine.setMaster (sc["master"].num());
        runner.run();

        const auto& lv = res["levels"];
        const int length = (int) std::ceil (sr * res["seconds"].num());
        std::vector<float> out ((size_t) length);
        engine.render (out.data(), length);

        if (! dumpName.empty() && name.find (dumpName) != std::string::npos) {
            std::ofstream f (dumpPath, std::ios::binary);
            f.write ((const char*) out.data(), (std::streamsize) (out.size() * sizeof (float)));
            std::printf ("dumped %s -> %s\n", name.c_str(), dumpPath.c_str());
        }

        const int win = (int) std::lround (sr * lv["window"].num());
        double peak = 0, sumAll = 0, maxWinErr = 0;
        int nWin = 0, worstIdx = -1;
        for (int s = 0; s + win <= length; s += win, ++nWin) {
            double acc = 0;
            for (int i = s; i < s + win; ++i) { acc += (double) out[(size_t) i] * out[(size_t) i]; peak = std::max (peak, (double) std::abs (out[(size_t) i])); }
            sumAll += acc;
            const double rms = std::sqrt (acc / win), ref = lv["rms"][(size_t) nWin].num();
            if (db (ref) > -60 || db (rms) > -60) {
                const double e = std::abs (db (rms) - db (ref));
                if (e > maxWinErr) { maxWinErr = e; worstIdx = nWin; }
            }
        }
        const double rmsAll = std::sqrt (sumAll / ((double) nWin * win));
        const double eAll = std::abs (db (rmsAll) - db (lv["rmsAll"].num()));
        const double ePeak = std::abs (db (peak) - db (lv["peak"].num()));
        if (eAll > worstAll) { worstAll = eAll; worstAllName = name; }
        if (maxWinErr > worstWin) { worstWin = maxWinErr; worstWinName = name; }
        if (ePeak > worstPeak) { worstPeak = ePeak; worstPeakName = name; }
        const bool ok = nWin == (int) lv["rms"].size() && eAll <= tolAll && maxWinErr <= tolWin && ePeak <= tolPeak;
        std::printf ("%s %-34s rms %7.2f dB (web %7.2f, diff %+.3f)  worst window diff %.3f dB (#%d)  peak %7.2f dB (web %7.2f)\n",
                     ok ? "ok  " : "FAIL", name.c_str(), db (rmsAll), db (lv["rmsAll"].num()), db (rmsAll) - db (lv["rmsAll"].num()),
                     maxWinErr, worstIdx, db (peak), db (lv["peak"].num()));
        if (! ok) ++failed;
    }
    std::printf ("level parity: %zu scenarios, %d failed. worst overall RMS diff %.4f dB (%s), worst window %.4f dB (%s), worst peak %.4f dB (%s). tolerances %.2f / %.2f / %.2f dB\n",
                 golden["results"].size(), failed, worstAll, worstAllName.c_str(), worstWin, worstWinName.c_str(), worstPeak, worstPeakName.c_str(), tolAll, tolWin, tolPeak);
    return failed == 0 ? 0 : 1;
}
