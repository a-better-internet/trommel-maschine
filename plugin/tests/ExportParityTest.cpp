// Byte-exact parity of the take export (WAV 24-bit and MIDI) with the web page's encodeWav24 / buildMidi,
// plus the file-name format.
#include "../core/TakeEncoder.h"
#include "support/Base64.h"
#include "support/MiniJson.h"
#include <cstdio>

int main (int argc, char** argv)
{
    const auto golden = minijson::parseFile (argc > 1 ? argv[1] : TM_GOLDEN_EXPORT);
    int failed = 0, n = 0;
    for (const auto& c : golden["cases"].a) {
        std::vector<uint8_t> got;
        std::string what;
        if (c["kind"].str() == "wav") {
            const auto L = minijson::base64DecodeF32 (c["left"].str()), R = minijson::base64DecodeF32 (c["right"].str());
            got = trommel::encodeWav24 ({ L.data(), R.data() }, L.size(), (uint32_t) c["sampleRate"].num());
            what = "wav @ " + std::to_string ((int) c["sampleRate"].num());
        } else {
            std::vector<trommel::TakeNote> notes;
            for (const auto& e : c["notes"].a)
                notes.push_back ({ e["type"].str() == "on", e["time"].num(), e["note"].integer(), e["vel"].integer() });
            got = trommel::buildMidi (notes, c["bpm"].num());
            what = "midi @ " + std::to_string ((int) c["bpm"].num()) + " bpm";
        }
        const auto want = minijson::base64Decode (c["out"].str());
        size_t firstDiff = want.size() == got.size() ? (size_t) -1 : std::min (want.size(), got.size());
        for (size_t i = 0; i < std::min (want.size(), got.size()); ++i) if (want[i] != got[i]) { firstDiff = i; break; }
        const bool ok = firstDiff == (size_t) -1;
        std::printf ("%s %-18s %zu bytes%s\n", ok ? "ok  " : "FAIL", what.c_str(), got.size(),
                     ok ? " identical" : (" first difference at byte " + std::to_string (firstDiff)).c_str());
        failed += ok ? 0 : 1; ++n;
    }
    // File names (index.html: `${base}_24bit-${sr / 1000}kHz_${stamp}.wav`, `${base}_${stamp}.mid`)
    struct { std::string got, want; } names[] = {
        { trommel::wavFileName (trommel::bpmLabel (120, 120), 48000, "20261204-101500"), "trommelmaschine_120bpm_24bit-48kHz_20261204-101500.wav" },
        { trommel::wavFileName (trommel::bpmLabel (98, 140), 44100, "20261204-101500"), "trommelmaschine_98-140bpm_24bit-44.1kHz_20261204-101500.wav" },
        { trommel::midiFileName (trommel::bpmLabel (98, 140), "20261204-101500"), "trommelmaschine_98-140bpm_20261204-101500.mid" },
        { trommel::wavFileName (trommel::bpmLabel (123.5, 123.5), 88200, "x"), "trommelmaschine_123.5bpm_24bit-88.2kHz_x.wav" },
    };
    for (auto& nm : names) {
        const bool ok = nm.got == nm.want;
        std::printf ("%s name %s\n", ok ? "ok  " : "FAIL", nm.got.c_str());
        failed += ok ? 0 : 1; ++n;
    }
    std::printf ("export parity: %d checks, %d failed\n", n, failed);
    return failed == 0 ? 0 : 1;
}
