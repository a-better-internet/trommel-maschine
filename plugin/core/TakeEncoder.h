#pragma once
// Ports of the web recorder's export functions (index.html): encodeWav24, buildMidi and the file names.
#include <cstdint>
#include <string>
#include <vector>

namespace trommel {

// encodeWav24(channels, sampleRate): 24-bit signed little-endian PCM, RIFF format tag 1, samples clipped to +-1
std::vector<uint8_t> encodeWav24 (const std::vector<const float*>& channels, size_t frames, uint32_t sampleRate);

struct TakeNote {
    bool on = true;
    double time = 0;   // seconds from the take start
    int note = 36;
    int vel = 100;     // 0 for note-off
};
// buildMidi(notes, bpm): format 0, 960 PPQN, tempo meta, notes on channel 10 (stable sort by time)
std::vector<uint8_t> buildMidi (std::vector<TakeNote> notes, double bpm);

// `${min}` or `${min}-${max}` (web tempo is an integer; host tempos keep up to 2 decimals)
std::string bpmLabel (double bpmMin, double bpmMax);
// trommelmaschine_<bpm>bpm_24bit-<rate>kHz_<stamp>.wav  /  trommelmaschine_<bpm>bpm_<stamp>.mid
std::string wavFileName (const std::string& bpm, double sampleRate, const std::string& stamp);
std::string midiFileName (const std::string& bpm, const std::string& stamp);

} // namespace trommel
