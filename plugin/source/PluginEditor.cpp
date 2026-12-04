#include "PluginEditor.h"
#include "BinaryData.h"

namespace trommel::plugin {

namespace {
const juce::Identifier kEvent { "tm" };
float paramValue (juce::RangedAudioParameter& p) { return p.convertFrom0to1 (p.getValue()); }
const char* fillName (int f) { return f == 1 ? "armed" : f == 2 ? "playing" : "idle"; }
} // namespace

std::optional<juce::WebBrowserComponent::Resource> TrommelEditor::getResource (const juce::String& url)
{
    if (url == "/" || url == "/index.html") {
        const auto* d = reinterpret_cast<const std::byte*> (BinaryData::index_html);
        return juce::WebBrowserComponent::Resource { std::vector<std::byte> (d, d + BinaryData::index_htmlSize),
                                                   "text/html; charset=utf-8" };
    }
    return std::nullopt;
}

bool TrommelEditor::Browser::pageAboutToLoad (const juce::String& url)
{
    return url.startsWith (getResourceProviderRoot());
}

TrommelEditor::TrommelEditor (TrommelProcessor& p) : AudioProcessorEditor (&p), proc (p)
{
    browser = std::make_unique<Browser> (juce::WebBrowserComponent::Options {}
        .withBackend (juce::WebBrowserComponent::Options::Backend::webview2)
        .withWinWebView2Options (juce::WebBrowserComponent::Options::WinWebView2 {}
            .withBackgroundColour (juce::Colour (0xffeae6df))
            .withUserDataFolder (juce::File::getSpecialLocation (juce::File::tempDirectory)))
        .withNativeIntegrationEnabled()
        .withKeepPageLoadedWhenBrowserIsHidden()
        .withResourceProvider ([] (const juce::String& url) { return getResource (url); })
        .withEventListener (kEvent, [this] (juce::var msg) { onMessage (msg); }));
    addAndMakeVisible (*browser);
    browser->goToURL (juce::WebBrowserComponent::getResourceProviderRoot());

    setResizable (true, true);
    setResizeLimits (720, 480, 2400, 1800);
    setSize (1280, 860);   // the web page's desktop layout (Tailwind xl breakpoint)
    startTimerHz (60);
}

TrommelEditor::~TrommelEditor()
{
    stopTimer();
    for (const auto& id : gestures)
        if (auto* prm = proc.state.getParameter (id)) prm->endChangeGesture();
}

void TrommelEditor::paint (juce::Graphics& g) { g.fillAll (juce::Colour (0xffeae6df)); }

void TrommelEditor::resized() { browser->setBounds (getLocalBounds()); }

void TrommelEditor::send (juce::DynamicObject::Ptr obj)
{
    browser->emitEventIfBrowserIsVisible (kEvent, juce::var (obj.get()));
}

// ---------------------------------------------------------------- page -> plugin
void TrommelEditor::onMessage (const juce::var& msg)
{
    const auto type = msg["type"].toString();
    if (type == "ready") {
        pageReady = true;
        sendParams (true);
        sendUiState (true);
    } else if (type == "param") {
        const auto id = msg["id"].toString();
        if (auto* prm = proc.state.getParameter (id)) {
            const float v = (float) (double) msg["value"];
            const bool inGesture = gestures.count (id) > 0;
            if (! inGesture) prm->beginChangeGesture();
            prm->setValueNotifyingHost (prm->convertTo0to1 (v));
            if (! inGesture) prm->endChangeGesture();
            sent.set (id, v);   // the page already shows this value: no echo
        }
    } else if (type == "gesture") {
        const auto id = msg["id"].toString();
        if (auto* prm = proc.state.getParameter (id)) {
            const bool begin = (bool) msg["begin"];
            if (begin && gestures.insert (id).second) prm->beginChangeGesture();
            if (! begin && gestures.erase (id) > 0) prm->endChangeGesture();
        }
    } else if (type == "cmd") {
        using Cmd = Instrument::Command;
        const auto name = msg["name"].toString();
        if (name == "play") proc.sendCommand ({ Cmd::Type::play, 0, 0 });
        else if (name == "stop") proc.sendCommand ({ Cmd::Type::stop, 0, 0 });
        else if (name == "record") proc.sendCommand ({ Cmd::Type::record, 0, 0 });
        else if (name == "audition") proc.sendCommand ({ Cmd::Type::audition, (int) msg["lane"], 0 });
        else if (name == "fill") {
            // fill.style = fillStyleSel.value; fill.length = parseInt(fillLengthSel.value)
            auto* style = proc.state.getParameter ("fillStyle");
            auto* length = proc.state.getParameter ("fillLength");
            const int s = juce::roundToInt (paramValue (*style));
            const int l = data::kFillLengths[(size_t) std::clamp (juce::roundToInt (paramValue (*length)), 0, data::kNumFillLengths - 1)].steps;
            proc.sendCommand ({ Cmd::Type::fill, s, l });
        }
        else if (name == "clearAll") proc.clearAll();
        else if (name == "exportWav") exportTake (true);
        else if (name == "exportMidi") exportTake (false);
    }
}

// ---------------------------------------------------------------- plugin -> page
void TrommelEditor::sendParams (bool all)
{
    juce::DynamicObject::Ptr values = new juce::DynamicObject();
    int n = 0;
    for (auto* p : proc.getParameters()) {
        auto* prm = dynamic_cast<juce::RangedAudioParameter*> (p);
        if (prm == nullptr) continue;
        const auto id = prm->getParameterID();
        float v = paramValue (*prm);
        if (juce::approximatelyEqual (prm->getNormalisableRange().interval, 0.01f)) v = std::round (v * 100.0f) / 100.0f;
        if (! all && sent.contains (id) && juce::exactlyEqual (sent[id], v)) continue;
        sent.set (id, v);
        values->setProperty (id, v);
        ++n;
    }
    if (n == 0) return;
    juce::DynamicObject::Ptr msg = new juce::DynamicObject();
    msg->setProperty ("type", "params");
    msg->setProperty ("values", juce::var (values.get()));
    send (msg);
}

void TrommelEditor::sendUiState (bool all)
{
    const auto& u = proc.getUiState();
    auto post = [this] (const char* type, const char* key, juce::var v) {
        juce::DynamicObject::Ptr o = new juce::DynamicObject();
        o->setProperty ("type", type);
        o->setProperty (key, v);
        send (o);
    };
    if (all || u.playhead != sentUi.playhead) post ("playhead", "step", u.playhead);
    if (all || u.fill != sentUi.fill) post ("fill", "state", fillName (u.fill));
    if (all || u.status != sentUi.status) post ("status", "code", u.status);
    if (all || u.record != sentUi.record) post ("record", "on", u.record);
    if (all || u.takeWav != sentUi.takeWav || u.takeMidi != sentUi.takeMidi) {
        juce::DynamicObject::Ptr o = new juce::DynamicObject();
        o->setProperty ("type", "take");
        o->setProperty ("wav", u.takeWav);
        o->setProperty ("midi", u.takeMidi);
        send (o);
    }
    sentUi = u;
}

void TrommelEditor::timerCallback()
{
    if (! pageReady) return;
    sendParams (false);
    sendUiState (false);
}

// ---------------------------------------------------------------- export
void TrommelEditor::exportTake (bool wav)
{
    const auto take = proc.getTakeWriter().lastTake();
    if (take == nullptr || (wav ? take->wav.empty() : take->midi.empty())) return;
    // web: downloadBlob(blob, filename) -> the browser's Downloads folder; here a save dialog
    auto dir = juce::File::getSpecialLocation (juce::File::userHomeDirectory).getChildFile ("Downloads");
    if (! dir.isDirectory()) dir = juce::File::getSpecialLocation (juce::File::userDocumentsDirectory);
    const auto name = wav ? take->wavName : take->midiName;
    chooser = std::make_unique<juce::FileChooser> (wav ? "Save 24-bit WAV" : "Save MIDI", dir.getChildFile (name),
                                                   wav ? "*.wav" : "*.mid");
    chooser->launchAsync (juce::FileBrowserComponent::saveMode | juce::FileBrowserComponent::canSelectFiles
                              | juce::FileBrowserComponent::warnAboutOverwriting,
                          [take, wav] (const juce::FileChooser& fc) {
                              const auto file = fc.getResult();
                              if (file == juce::File()) return;
                              const auto& bytes = wav ? take->wav : take->midi;
                              file.replaceWithData (bytes.data(), bytes.size());
                          });
}

} // namespace trommel::plugin
