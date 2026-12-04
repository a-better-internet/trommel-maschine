#pragma once
#include "Params.h"
#include "TakeWriter.h"
#include <juce_audio_processors/juce_audio_processors.h>

namespace trommel::plugin {

// What the window shows besides the parameters, kept on the message thread from the processor's
// UI event stream (timed like the web page's atAudioTime(): an event shows when its audio is played)
struct UiState {
    int playhead = -1;
    int fill = 0;            // 0 idle, 1 armed, 2 playing
    int status = 0;          // trommel::Status
    bool record = false;
    bool takeWav = false, takeMidi = false;
    bool operator== (const UiState&) const = default;
};

class TrommelProcessor : public juce::AudioProcessor, private juce::Timer {
public:
    TrommelProcessor();
    ~TrommelProcessor() override;

    // ---- AudioProcessor ----
    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;
    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return true; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 3.0; }

    // Programs = the pattern library: program N switches every preset off and preset N on
    int getNumPrograms() override { return data::kNumPresets; }
    int getCurrentProgram() override { return currentProgram; }
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // ---- used by the editor (message thread) ----
    juce::AudioProcessorValueTreeState state;
    void sendCommand (Instrument::Command c);
    void clearAll();             // CLEAR ALL ACTIVE: every preset and step off
    const UiState& getUiState() const { return ui; }
    TakeWriter& getTakeWriter() { return takeWriter; }

private:
    void timerCallback() override;
    void handleUiEvent (const UiEvent& e);
    void setParam (const juce::String& id, float value);

    Instrument instrument;
    ParamRefs refs;
    Settings settings;
    std::vector<float> mono;
    int currentProgram = 0;
    bool prepared = false;
    TakeWriter takeWriter;

    // UI -> audio commands
    std::array<Instrument::Command, 256> commandRing {};
    juce::AbstractFifo commandFifo { 256 };
    std::mutex commandWriteLock;

    // audio -> UI
    std::atomic<double> audioTime { 0 };
    std::vector<UiEvent> pending;   // timed events waiting for their audio
    int32_t currentPlayId = 0;
    UiState ui;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TrommelProcessor)
};

} // namespace trommel::plugin
