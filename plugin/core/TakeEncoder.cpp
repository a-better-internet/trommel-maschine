#include "TakeEncoder.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace trommel {

namespace {
void put32 (std::vector<uint8_t>& b, size_t o, uint32_t v) { for (int i = 0; i < 4; ++i) b[o + (size_t) i] = (uint8_t) (v >> (8 * i)); }
void put16 (std::vector<uint8_t>& b, size_t o, uint16_t v) { b[o] = (uint8_t) v; b[o + 1] = (uint8_t) (v >> 8); }
void str (std::vector<uint8_t>& b, size_t o, const char* s) { for (size_t i = 0; s[i]; ++i) b[o + i] = (uint8_t) s[i]; }

// JS Math.round: floor(x + 0.5)
double jsRound (double x) { return std::floor (x + 0.5); }

// JS Number -> String for the label (integers print without decimals)
std::string jsNumber (double v)
{
    char buf[64];
    std::snprintf (buf, sizeof buf, "%.2f", v);
    std::string s = buf;
    while (! s.empty() && s.back() == '0') s.pop_back();
    if (! s.empty() && s.back() == '.') s.pop_back();
    return s;
}
} // namespace

std::vector<uint8_t> encodeWav24 (const std::vector<const float*>& channels, size_t frames, uint32_t sampleRate)
{
    const uint32_t numCh = (uint32_t) channels.size();
    const uint32_t blockAlign = numCh * 3, dataSize = (uint32_t) frames * blockAlign;
    std::vector<uint8_t> b (44 + (size_t) dataSize, 0);
    str (b, 0, "RIFF"); put32 (b, 4, 36 + dataSize); str (b, 8, "WAVE");
    str (b, 12, "fmt "); put32 (b, 16, 16);
    put16 (b, 20, 1);
    put16 (b, 22, (uint16_t) numCh);
    put32 (b, 24, sampleRate);
    put32 (b, 28, sampleRate * blockAlign);
    put16 (b, 32, (uint16_t) blockAlign);
    put16 (b, 34, 24);
    str (b, 36, "data"); put32 (b, 40, dataSize);
    size_t o = 44;
    for (size_t i = 0; i < frames; ++i) {
        for (uint32_t c = 0; c < numCh; ++c) {
            double s = channels[c][i];
            s = s > 1 ? 1 : s < -1 ? -1 : s;
            if (std::isnan (s)) s = 0;
            const int32_t v = (int32_t) jsRound (s < 0 ? s * 0x800000 : s * 0x7FFFFF);
            b[o++] = (uint8_t) (v & 0xFF);
            b[o++] = (uint8_t) ((v >> 8) & 0xFF);
            b[o++] = (uint8_t) ((v >> 16) & 0xFF);
        }
    }
    return b;
}

std::vector<uint8_t> buildMidi (std::vector<TakeNote> notes, double bpm)
{
    std::stable_sort (notes.begin(), notes.end(), [] (const TakeNote& a, const TakeNote& b) { return a.time < b.time; });
    const int PPQN = 960;
    std::vector<uint8_t> ev;
    long long lastTicks = 0;
    auto vlq = [&ev] (long long val) {
        if (val == 0) { ev.push_back (0); return; }
        uint8_t tmp[10]; int n = 0;
        tmp[n++] = (uint8_t) (val & 0x7F);
        while (val >>= 7) tmp[n++] = (uint8_t) ((val & 0x7F) | 0x80);
        while (n > 0) ev.push_back (tmp[--n]);
    };
    for (const auto& e : notes) {
        const long long ticks = (long long) jsRound (e.time * (bpm / 60) * PPQN);
        const long long delta = std::max (0LL, ticks - lastTicks);
        lastTicks = std::max (lastTicks, ticks);
        vlq (delta);
        if (e.on) { ev.push_back (0x99); ev.push_back ((uint8_t) e.note); ev.push_back ((uint8_t) e.vel); }
        else { ev.push_back (0x89); ev.push_back ((uint8_t) e.note); ev.push_back (0); }
    }
    ev.insert (ev.end(), { 0x00, 0xFF, 0x2F, 0x00 });

    const long long us = (long long) jsRound (60000000.0 / bpm);
    std::vector<uint8_t> track = { 0x00, 0xFF, 0x51, 0x03, (uint8_t) ((us >> 16) & 0xFF), (uint8_t) ((us >> 8) & 0xFF), (uint8_t) (us & 0xFF) };
    track.insert (track.end(), ev.begin(), ev.end());
    const uint32_t len = (uint32_t) track.size();
    std::vector<uint8_t> out = { 0x4D, 0x54, 0x68, 0x64, 0x00, 0x00, 0x00, 0x06, 0x00, 0x00, 0x00, 0x01,
                                 (uint8_t) ((PPQN >> 8) & 0xFF), (uint8_t) (PPQN & 0xFF),
                                 0x4D, 0x54, 0x72, 0x6B, (uint8_t) (len >> 24), (uint8_t) (len >> 16), (uint8_t) (len >> 8), (uint8_t) len };
    out.insert (out.end(), track.begin(), track.end());
    return out;
}

std::string bpmLabel (double bpmMin, double bpmMax)
{
    return bpmMin == bpmMax ? jsNumber (bpmMin) : jsNumber (bpmMin) + "-" + jsNumber (bpmMax);
}

std::string wavFileName (const std::string& bpm, double sampleRate, const std::string& stamp)
{
    return "trommelmaschine_" + bpm + "bpm_24bit-" + jsNumber (sampleRate / 1000) + "kHz_" + stamp + ".wav";
}

std::string midiFileName (const std::string& bpm, const std::string& stamp)
{
    return "trommelmaschine_" + bpm + "bpm_" + stamp + ".mid";
}

} // namespace trommel
