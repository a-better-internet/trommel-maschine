// Exact note parity against the web instrument running in Chromium (tests/reference/golden-notes.json).
// For every scenario, every hit must match: lane, sound, time, velocity, pitch, tone cutoff and the number
// of Math.random() draws consumed up to that hit (which proves the random streams stay in lock-step).
#include "ScenarioRunner.h"
#include <cmath>
#include <cstdio>
#include <string>

namespace {
struct NullSink : trommel::VoiceSink {
    void tone (double, const trommel::ToneParams&) override {}
    void noise (double, const trommel::NoiseParams&, double) override {}
    void metal (double, const trommel::MetalParams&) override {}
    void partials (double, const trommel::PartialsParams&) override {}
};

double relErr (double a, double b) { return std::abs (a - b) / std::max (1.0, std::max (std::abs (a), std::abs (b))); }
} // namespace

int main (int argc, char** argv)
{
    const std::string path = argc > 1 ? argv[1] : TM_GOLDEN_NOTES;
    const auto golden = minijson::parseFile (path);
    const auto& results = golden["results"];
    const double tol = 1e-9;

    int failedScenarios = 0;
    size_t totalHits = 0;
    double worst[4] = { 0, 0, 0, 0 };
    for (const auto& res : results.a) {
        const auto& sc = res["scenario"];
        const std::string name = sc["name"].str();
        NullSink sink;
        tmtest::ScenarioRunner runner (sc, sink);
        const auto st = runner.run();
        const auto& ref = res["hits"];

        std::string err;
        if (st.hits.size() != ref.size())
            err = "hit count " + std::to_string (st.hits.size()) + " != " + std::to_string (ref.size());
        for (size_t i = 0; err.empty() && i < ref.size(); ++i) {
            const auto& r = ref[i];
            const auto& h = st.hits[i];
            const double d[4] = { relErr (h.hit.time, r[2].num()), relErr (h.hit.v, r[3].num()),
                                  relErr (h.hit.pitch, r[4].num()), relErr (h.hit.cutoff, r[5].num()) };
            for (int k = 0; k < 4; ++k) worst[k] = std::max (worst[k], d[k]);
            char buf[512];
            if (h.hit.lane != r[0].integer() || std::string (trommel::data::kSounds[(size_t) h.hit.sound].id) != r[1].str()
                || d[0] > tol || d[1] > tol || d[2] > tol || d[3] > tol || (double) h.rngCalls != r[6].num()) {
                std::snprintf (buf, sizeof buf,
                    "hit %zu: got lane %d %s t=%.12f v=%.12f p=%.12f c=%.6f rng=%llu | want lane %d %s t=%.12f v=%.12f p=%.12f c=%.6f rng=%.0f",
                    i, h.hit.lane, trommel::data::kSounds[(size_t) h.hit.sound].id, h.hit.time, h.hit.v, h.hit.pitch, h.hit.cutoff,
                    (unsigned long long) h.rngCalls, r[0].integer(), r[1].str().c_str(), r[2].num(), r[3].num(), r[4].num(), r[5].num(), r[6].num());
                err = buf;
            }
        }
        if (err.empty() && (double) runner.getRng().callCount() != res["rngCalls"].num())
            err = "total Math.random() calls " + std::to_string (runner.getRng().callCount()) + " != " + std::to_string ((long long) res["rngCalls"].num());
        for (size_t k = 0; err.empty() && k < st.stepTimes.size(); ++k)
            if (relErr (st.stepTimes[k], res["stepTimes"][k + 1].num()) > tol) err = "step time " + std::to_string (k + 1);

        totalHits += ref.size();
        if (! err.empty()) {
            ++failedScenarios;
            std::printf ("FAIL %s: %s\n", name.c_str(), err.c_str());
        }
    }
    std::printf ("note parity: %zu scenarios, %zu hits, %d failed; worst relative error time %.3g vel %.3g pitch %.3g cutoff %.3g (tolerance %.0e)\n",
                 results.size(), totalHits, failedScenarios, worst[0], worst[1], worst[2], worst[3], tol);
    return failedScenarios == 0 ? 0 : 1;
}
