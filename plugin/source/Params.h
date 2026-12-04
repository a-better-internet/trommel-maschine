#pragma once
// The plugin's parameters: every control of the web instrument, automatable.
//   global:   tempo swing drive master humanize fillStyle fillLength play followHost fillTrigger
//   per lane: l{lane}_mute l{lane}_sound l{lane}_vol l{lane}_pitch            (lane 0..11)
//   steps:    s{lane}_{step}                                                  (step 0..15)
//   presets:  p{index}                                                        (index 0..75, the pattern library)
#include "../core/Instrument.h"
#include <juce_audio_processors/juce_audio_processors.h>

namespace trommel::plugin {

constexpr int kParamVersion = 1;
constexpr int kNumParams = 10 + kNumLanes * 4 + kNumLanes * kNumSteps + data::kNumPresets;

inline juce::String laneId (int lane, const char* what) { return "l" + juce::String (lane) + "_" + what; }
inline juce::String stepId (int lane, int step) { return "s" + juce::String (lane) + "_" + juce::String (step); }
inline juce::String presetId (int index) { return "p" + juce::String (index); }

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

// Raw (denormalised) value pointers for the audio thread
struct ParamRefs {
    std::atomic<float>* tempo = nullptr; std::atomic<float>* swing = nullptr; std::atomic<float>* drive = nullptr;
    std::atomic<float>* master = nullptr; std::atomic<float>* humanize = nullptr; std::atomic<float>* fillStyle = nullptr;
    std::atomic<float>* fillLength = nullptr; std::atomic<float>* play = nullptr; std::atomic<float>* followHost = nullptr;
    std::atomic<float>* fillTrigger = nullptr;
    struct Lane { std::atomic<float>* mute = nullptr; std::atomic<float>* sound = nullptr; std::atomic<float>* vol = nullptr; std::atomic<float>* pitch = nullptr; };
    std::array<Lane, kNumLanes> lanes {};
    std::array<std::array<std::atomic<float>*, kNumSteps>, kNumLanes> steps {};
    std::array<std::atomic<float>*, data::kNumPresets> presets {};

    void bind (juce::AudioProcessorValueTreeState& state);
    void read (Settings& s) const;
};

} // namespace trommel::plugin
