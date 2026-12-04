#include "Params.h"

namespace trommel::plugin {

namespace {
using Layout = juce::AudioProcessorValueTreeState::ParameterLayout;
juce::ParameterID pid (const juce::String& id) { return { id, kParamVersion }; }

juce::NormalisableRange<float> range (const data::SliderSpec& s) { return { (float) s.min, (float) s.max, (float) s.step }; }

std::unique_ptr<juce::AudioParameterInt> intParam (const juce::String& id, const juce::String& name, const data::SliderSpec& s,
                                                   const juce::String& unit)
{
    return std::make_unique<juce::AudioParameterInt> (pid (id), name, (int) s.min, (int) s.max, (int) s.def,
                                                      juce::AudioParameterIntAttributes().withLabel (unit));
}
} // namespace

Layout createParameterLayout()
{
    Layout layout;
    // ---- global (the web page's header) ----
    layout.add (intParam ("tempo", "Tempo", data::kTempo, "BPM"));
    layout.add (intParam ("swing", "Swing", data::kSwing, "%"));
    layout.add (std::make_unique<juce::AudioParameterFloat> (pid ("drive"), "Drive", range (data::kDrive), (float) data::kDrive.def,
        juce::AudioParameterFloatAttributes().withStringFromValueFunction ([] (float v, int) { return juce::String (v, 2); })));
    layout.add (std::make_unique<juce::AudioParameterFloat> (pid ("master"), "Master", range (data::kMaster), (float) data::kMaster.def,
        juce::AudioParameterFloatAttributes().withLabel ("%")
            .withStringFromValueFunction ([] (float v, int) { return juce::String (juce::roundToInt (v * 100)); })
            .withValueFromStringFunction ([] (const juce::String& t) { return t.getFloatValue() / 100.0f; })));
    layout.add (intParam ("humanize", "Humanize", data::kHumanize, "%"));

    juce::StringArray fillStyles, fillLengths;
    for (auto& f : data::kFillStyles) fillStyles.add (juce::String::fromUTF8 (f.label));
    for (auto& f : data::kFillLengths) fillLengths.add (juce::String::fromUTF8 (f.label));
    layout.add (std::make_unique<juce::AudioParameterChoice> (pid ("fillStyle"), "Fill Style", fillStyles, 0));
    layout.add (std::make_unique<juce::AudioParameterChoice> (pid ("fillLength"), "Fill Length", fillLengths, data::kDefaultFillLength));
    layout.add (std::make_unique<juce::AudioParameterBool> (pid ("play"), "Play", false));
    layout.add (std::make_unique<juce::AudioParameterBool> (pid ("followHost"), "Follow Host Transport", true));
    layout.add (std::make_unique<juce::AudioParameterBool> (pid ("fillTrigger"), "Fill Trigger", false));

    // ---- lanes ----
    juce::StringArray sounds;
    for (auto& s : data::kSounds) sounds.add (juce::String::fromUTF8 (s.name));
    for (int l = 0; l < kNumLanes; ++l) {
        const juce::String lane = juce::String::fromUTF8 (data::kLaneNames[(size_t) l]);
        layout.add (std::make_unique<juce::AudioParameterBool> (pid (laneId (l, "mute")), lane + " Mute", false));
        layout.add (std::make_unique<juce::AudioParameterChoice> (pid (laneId (l, "sound")), lane + " Sound", sounds, data::kDefaultSound[(size_t) l]));
        layout.add (std::make_unique<juce::AudioParameterFloat> (pid (laneId (l, "vol")), lane + " Volume", range (data::kLaneVolume), (float) data::kLaneVolume.def));
        layout.add (std::make_unique<juce::AudioParameterFloat> (pid (laneId (l, "pitch")), lane + " Pitch", range (data::kLanePitch), (float) data::kLanePitch.def));
    }
    // ---- steps ----
    for (int l = 0; l < kNumLanes; ++l)
        for (int k = 0; k < kNumSteps; ++k)
            layout.add (std::make_unique<juce::AudioParameterBool> (pid (stepId (l, k)),
                juce::String::fromUTF8 (data::kLaneNames[(size_t) l]) + " Step " + juce::String (k + 1).paddedLeft ('0', 2), false));
    // ---- pattern library ----
    for (int p = 0; p < data::kNumPresets; ++p)
        layout.add (std::make_unique<juce::AudioParameterBool> (pid (presetId (p)),
            "Preset " + juce::String::fromUTF8 (data::kPresets[(size_t) p].name), p == data::kDefaultPreset));
    return layout;
}

void ParamRefs::bind (juce::AudioProcessorValueTreeState& st)
{
    auto get = [&st] (const juce::String& id) { auto* p = st.getRawParameterValue (id); jassert (p != nullptr); return p; };
    tempo = get ("tempo"); swing = get ("swing"); drive = get ("drive"); master = get ("master"); humanize = get ("humanize");
    fillStyle = get ("fillStyle"); fillLength = get ("fillLength"); play = get ("play"); followHost = get ("followHost");
    fillTrigger = get ("fillTrigger");
    for (int l = 0; l < kNumLanes; ++l) {
        lanes[(size_t) l] = { get (laneId (l, "mute")), get (laneId (l, "sound")), get (laneId (l, "vol")), get (laneId (l, "pitch")) };
        for (int k = 0; k < kNumSteps; ++k) steps[(size_t) l][(size_t) k] = get (stepId (l, k));
    }
    for (int p = 0; p < data::kNumPresets; ++p) presets[(size_t) p] = get (presetId (p));
}

void ParamRefs::read (Settings& s) const
{
    auto i = [] (const std::atomic<float>* p) { return (int) std::lround (p->load (std::memory_order_relaxed)); };
    auto f = [] (const std::atomic<float>* p) { return (double) p->load (std::memory_order_relaxed); };
    auto b = [] (const std::atomic<float>* p) { return p->load (std::memory_order_relaxed) >= 0.5f; };
    s.tempo = i (tempo);
    s.swing = i (swing);
    // the web sliders have 0.01 steps: parseFloat("0.37") is the double nearest 0.37, not the float
    s.drive = std::round (f (drive) * 100.0) / 100.0;
    s.master = std::round (f (master) * 100.0) / 100.0;
    s.humanize = i (humanize);
    s.fillStyle = std::clamp (i (fillStyle), 0, data::kNumFillStyles - 1);
    s.fillLength = data::kFillLengths[(size_t) std::clamp (i (fillLength), 0, data::kNumFillLengths - 1)].steps;
    s.play = b (play);
    s.followHost = b (followHost);
    s.fillTrigger = b (fillTrigger);
    for (int l = 0; l < kNumLanes; ++l) {
        auto& ln = lanes[(size_t) l];
        s.lanes[(size_t) l] = { b (ln.mute), std::clamp (i (ln.sound), 0, data::kNumSounds - 1),
                                std::round (f (ln.vol) * 100.0) / 100.0, std::round (f (ln.pitch) * 100.0) / 100.0 };
        for (int k = 0; k < kNumSteps; ++k) s.steps[(size_t) l][(size_t) k] = b (steps[(size_t) l][(size_t) k]) ? 1 : 0;
    }
    for (int p = 0; p < data::kNumPresets; ++p) s.presets[(size_t) p] = b (presets[(size_t) p]);
}

} // namespace trommel::plugin
