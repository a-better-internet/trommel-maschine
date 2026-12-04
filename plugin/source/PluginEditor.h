#pragma once
// The plugin window: the web instrument's own page (ui/dist/index.html, built from index.html) in a
// native web view. See ui/src/main.js for the message protocol.
#include "PluginProcessor.h"
#include <juce_gui_extra/juce_gui_extra.h>
#include <set>

namespace trommel::plugin {

class TrommelEditor : public juce::AudioProcessorEditor, private juce::Timer {
public:
    explicit TrommelEditor (TrommelProcessor&);
    ~TrommelEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    struct Browser : juce::WebBrowserComponent {
        using WebBrowserComponent::WebBrowserComponent;
        bool pageAboutToLoad (const juce::String& url) override;   // single page: never navigate away
    };

    void timerCallback() override;
    void onMessage (const juce::var& msg);
    void sendParams (bool all);
    void sendUiState (bool all);
    void exportTake (bool wav);
    void send (juce::DynamicObject::Ptr obj);
    static std::optional<juce::WebBrowserComponent::Resource> getResource (const juce::String& url);

    TrommelProcessor& proc;
    std::unique_ptr<Browser> browser;
    bool pageReady = false;
    juce::HashMap<juce::String, float> sent;           // last value the page knows, per parameter
    std::set<juce::String> gestures;                   // parameters with a gesture open from the page
    UiState sentUi;
    std::unique_ptr<juce::FileChooser> chooser;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TrommelEditor)
};

} // namespace trommel::plugin
