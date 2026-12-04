#pragma once
// Receives the recorded take from the audio thread (lock-free FIFOs) and, on a background thread,
// collects it and encodes the 24-bit WAV and the MIDI file exactly like the web page's encoder
// (core/TakeEncoder). The web page records 2 channels from its mono graph; so does this.
#include "../core/Instrument.h"
#include <juce_core/juce_core.h>
#include <juce_events/juce_events.h>
#include <functional>
#include <mutex>

namespace trommel::plugin {

struct Take {
    std::vector<uint8_t> wav, midi;
    juce::String wavName, midiName;
};

class TakeWriter : public TakeSink, private juce::Thread {
public:
    TakeWriter();
    ~TakeWriter() override;

    // Message thread, while the audio thread is not running
    void prepare (double sampleRate);

    // True from the end of a take until it is encoded (the web page's recorder.finalizing)
    bool isBusy() const { return busy.load(); }

    // Called on the message thread when a take has been encoded (wav / midi may be empty)
    std::function<void (bool hasWav, bool hasMidi)> onTakeReady;

    // Message thread
    std::shared_ptr<const Take> lastTake() const;
    void clearLastTake();

    // TakeSink (audio thread)
    void takeAudio (const float* mono, int numFrames) override;
    void takeNote (const TakeNote& note) override;
    void takeEnd (double sampleRate, double bpmStart, double bpmMin, double bpmMax) override;
    void takeCancel() override;

    // The web page's timestamp(): YYYYMMDD-hhmmss, local time
    static juce::String timestamp (const juce::Time& t);

private:
    struct Control { bool end = false; double sampleRate = 0, bpmStart = 0, bpmMin = 0, bpmMax = 0; };

    void run() override;
    void drain();
    void finish (const Control& c);

    std::vector<float> audioRing;
    juce::AbstractFifo audioFifo { 1 };
    std::vector<TakeNote> noteRing;
    juce::AbstractFifo noteFifo { 1 };
    std::array<Control, 16> controlRing {};
    juce::AbstractFifo controlFifo { 16 };
    std::atomic<bool> busy { false }, overflow { false };

    // writer thread only
    std::vector<float> audio;
    std::vector<TakeNote> notes;

    mutable std::mutex takeLock;
    std::shared_ptr<const Take> take;
};

} // namespace trommel::plugin
