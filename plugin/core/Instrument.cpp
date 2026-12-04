#include "Instrument.h"
#include <algorithm>
#include <cmath>

namespace trommel {

namespace {
double jsRound (double x) { return std::floor (x + 0.5); }
int midiVelocity (double v) { return (int) std::min (127.0, std::max (1.0, jsRound (v * 127))); }
}

Instrument::Instrument() : seq (rng)
{
    seq.listener = this;
}

void Instrument::prepare (double sampleRate, uint32_t seed)
{
    sr = sampleRate;
    rng.seed (seed);
    seq.resetHumanizer();            // page load: the humanizer's Drift objects draw from Math.random
    engine.prepare (sr);
    engine.fillNoise (rng);          // initAudio(): the shared noise buffer
    seq.resetFill();
    mode = Mode::idle;
    midiCount = 0;
    rec = {};
    lastDrive = -1;
    newPlayId();
    emit (UiKind::playhead, -1);
}

// ------------------------------------------------------------------ settings
void Instrument::applySettings (const Settings& s)
{
    for (int l = 0; l < kNumLanes; ++l) {
        auto& tr = seq.tracks[(size_t) l];
        const auto& ls = s.lanes[(size_t) l];
        tr.vol = ls.vol;
        tr.pitch = ls.pitch;
        tr.muted = ls.mute;
        tr.sound = std::clamp (ls.sound, 0, data::kNumSounds - 1);
        for (int k = 0; k < kNumSteps; ++k) tr.pattern[(size_t) k] = s.steps[(size_t) l][(size_t) k] ? 1 : 0;
    }
    seq.activePresets = s.presets;
    seq.swing = std::clamp (s.swing, 0, 100);
    seq.humanize = std::clamp (s.humanize, 0, 100) / 100.0;
    if (s.drive != lastDrive) { engine.setDrive (s.drive); lastDrive = s.drive; }
    engine.setMaster (s.master);
    cur = s;
}

// ------------------------------------------------------------------ transport
void Instrument::startPlayback()
{
    if (mode != Mode::idle) return;   // if (isPlaying) return;
    mode = Mode::free;
    newPlayId();
    seq.now = engine.renderHorizon();
    seq.startFreeRun (engine.outputTime());   // humanizer.reset(); currentStep = 0; nextNoteTime = currentTime + 0.05
    nextScheduleTime = seq.nextNoteTime;
    if (rec.state == RecState::armed) emit (UiKind::status, (int32_t) Status::recArmed);
    else if (rec.state == RecState::recording) emit (UiKind::status, (int32_t) Status::recording);
    else emit (UiKind::status, (int32_t) Status::playing);
}

void Instrument::stopPlayback()
{
    if (mode == Mode::host) {
        // The host owns the transport: Stop only cancels a queued / running fill.
        seq.resetFill();
        return;
    }
    mode = Mode::idle;
    newPlayId();
    seq.resetFill();
    emit (UiKind::status, (int32_t) (isRecording() ? Status::recordingPaused : Status::stopped));
    emit (UiKind::playhead, -1);
}

void Instrument::pressPlay()
{
    startPlayback();
    if (mode == Mode::free) emit (UiKind::setPlayParam, 1);
}

void Instrument::pressStop()
{
    stopPlayback();
    emit (UiKind::setPlayParam, 0);
}

void Instrument::pressFill (int styleIndex, int lengthSteps)
{
    seq.now = engine.renderHorizon();
    const bool wasRequested = seq.fillRequested();
    seq.fillButton (std::clamp (styleIndex, 0, data::kNumFillStyles - 1), lengthSteps);
    if (! wasRequested && ! isPlaying()) emit (UiKind::status, (int32_t) Status::fillArmedPressPlay);
}

void Instrument::audition (int lane)
{
    if (lane < 0 || lane >= kNumLanes) return;
    const auto& tr = seq.tracks[(size_t) lane];
    // SOUNDS[tr.sound].play(ctx.currentTime + 0.02, tr.vol, tr.pitch) — no humanize, mute or MIDI
    engine.beginHit (20000);
    playSound (tr.sound, engine.outputTime() + 0.02, tr.vol, tr.pitch, engine, rng, engine.noiseDuration());
    engine.endHit();
}

void Instrument::pressRecord (bool takeBusy)
{
    if (takeBusy || rec.state == RecState::finishing) return;
    if (rec.state == RecState::off) {
        rec.state = RecState::armed;
        rec.bpmStart = rec.bpmMin = rec.bpmMax = tempoNow;
        emit (UiKind::recordButton, 1);
        emit (UiKind::status, (int32_t) Status::recArmed);
        const bool wasIdle = mode == Mode::idle;
        startPlayback();   // no-op if already playing; recording starts on the next bar
        if (wasIdle && mode == Mode::free) emit (UiKind::setPlayParam, 1);
        return;
    }
    emit (UiKind::recordButton, 0);
    if (rec.state == RecState::armed) {   // never reached a downbeat: nothing captured
        rec.state = RecState::off;
        if (takeSink) takeSink->takeCancel();
        emit (UiKind::status, (int32_t) (isPlaying() ? Status::playing : Status::stopped));
        return;
    }
    // Stop the WAV where scheduling has reached so every logged MIDI note is in the audio too
    const double now = engine.outputTime();
    const double stopAt = isPlaying() ? std::max (nextScheduleTime, now) : now;
    rec.stopFrame = std::max (rec.startFrame, (uint64_t) std::max (0.0, jsRound (stopAt * sr)));
    rec.state = RecState::finishing;
    emit (UiKind::status, (int32_t) Status::encoding);
}

double Instrument::hostStepPpq (int64_t k) const
{
    // MPC swing: odd 16ths are late by swing/100 * half a step
    return (double) k * 0.25 + ((k % 2) != 0 ? cur.swing / 100.0 * 0.125 : 0.0);
}

// ------------------------------------------------------------------ process
void Instrument::process (const Settings& settings, const HostPosition& host, const Command* commands, int numCommands,
                          float* mono, int numFrames, MidiOut* midi, TakeSink* take, bool takeBusy)
{
    takeSink = take;
    applySettings (settings);
    const uint64_t F = engine.outputFrame();
    const double T0 = engine.outputTime();
    seq.now = engine.renderHorizon();

    // ---- host transport ----
    const bool hostPlaying = settings.followHost && host.playing && host.hasPpq;
    if (hostPlaying) {
        const double bpm = host.hasBpm && host.bpm > 0 ? host.bpm : settings.tempo;
        auto firstStepAtOrAfter = [this] (double ppq) {
            int64_t k = (int64_t) std::ceil (ppq * 4 - 1e-9);
            if (((k - 1) % 2) != 0 && hostStepPpq (k - 1) >= ppq - 1e-9) --k;
            return k;
        };
        if (mode != Mode::host) {
            if (mode == Mode::free) emit (UiKind::setPlayParam, 0);
            mode = Mode::host;
            newPlayId();
            seq.resetHumanizer();                 // like startPlayback()
            nextAbsStep = firstStepAtOrAfter (host.ppq);
            emit (UiKind::status, (int32_t) (rec.state == RecState::armed ? Status::recArmed
                                             : rec.state == RecState::recording ? Status::recording : Status::playing));
        } else if (std::abs (host.ppq - expectedPpq) > 1e-3) {
            // Jump (loop, seek): drop what was scheduled ahead and continue from the new position
            const uint64_t cut = (uint64_t) std::ceil (engine.renderHorizon() * sr);
            engine.cancelVoicesFrom (cut);
            const uint64_t offCut = cut + (uint64_t) jsRound (0.1 * sr);
            int w = 0;
            for (int i = 0; i < midiCount; ++i) {
                const auto& e = midiQ[(size_t) i];
                const bool isOn = (e.b0 & 0xF0) == 0x90;
                if (isOn ? e.frame >= cut : e.frame >= offCut) continue;
                midiQ[(size_t) w++] = e;
            }
            midiCount = w;
            newPlayId();
            nextAbsStep = firstStepAtOrAfter (host.ppq);
        }
        blockPpq = host.ppq;
        blockTime = T0;
        blockBpm = bpm;
        tempoNow = bpm;
        expectedPpq = host.ppq + (double) numFrames / sr * bpm / 60.0;
    } else {
        if (mode == Mode::host) {   // host stopped
            mode = Mode::idle;
            newPlayId();
            seq.resetFill();
            emit (UiKind::status, (int32_t) (isRecording() ? Status::recordingPaused : Status::stopped));
            emit (UiKind::playhead, -1);
        }
        tempoNow = settings.tempo;
    }

    // ---- parameter edges and commands ----
    if (settings.play && ! prevPlayParam) startPlayback();
    if (! settings.play && prevPlayParam && mode == Mode::free) stopPlayback();
    prevPlayParam = settings.play;
    if (settings.fillTrigger && ! prevFillTrigger) pressFill (settings.fillStyle, settings.fillLength);
    prevFillTrigger = settings.fillTrigger;
    for (int i = 0; i < numCommands; ++i) {
        const auto& c = commands[i];
        switch (c.type) {
            case Command::Type::play: pressPlay(); break;
            case Command::Type::stop: pressStop(); break;
            case Command::Type::fill: pressFill (c.a, c.b); break;
            case Command::Type::audition: audition (c.a); break;
            case Command::Type::record: pressRecord (takeBusy); break;
        }
    }

    if (rec.state == RecState::recording) {
        rec.bpmMin = std::min (rec.bpmMin, tempoNow);
        rec.bpmMax = std::max (rec.bpmMax, tempoNow);
    }

    // ---- schedule everything that can sound before the end of the next render quantum (+ look-ahead) ----
    const double stepDur = 15.0 / tempoNow;
    const double until = (double) (F + (uint64_t) numFrames + Engine::kQuantum) / sr + kLookaheadSteps * stepDur;
    schedule (until, host);

    // ---- render ----
    engine.setKeepAlive (isPlaying());
    engine.render (mono, numFrames);

    // ---- recorder tap (sample-accurate start / stop, like the web recorder worklet) ----
    if (take != nullptr && (rec.state == RecState::recording || rec.state == RecState::finishing)) {
        const uint64_t a = std::max (F, rec.startFrame);
        uint64_t b = F + (uint64_t) numFrames;
        if (rec.state == RecState::finishing) b = std::min (b, rec.stopFrame);
        if (b > a) take->takeAudio (mono + (a - F), (int) (b - a));
        if (rec.state == RecState::finishing && F + (uint64_t) numFrames >= rec.stopFrame) {
            take->takeEnd (sr, rec.bpmStart, rec.bpmMin, rec.bpmMax);
            rec.state = RecState::off;
        }
    }

    // ---- MIDI out ----
    const uint64_t end = F + (uint64_t) numFrames;
    int w = 0;
    for (int i = 0; i < midiCount; ++i) {
        const auto& e = midiQ[(size_t) i];
        if (e.frame < end) {
            if (midi) midi->midiEvent ((int) (e.frame > F ? e.frame - F : 0), e.b0, e.b1, e.b2);
        } else {
            midiQ[(size_t) w++] = e;
        }
    }
    midiCount = w;
}

void Instrument::schedule (double until, const HostPosition&)
{
    if (mode == Mode::free) {
        // scheduler(): while (nextNoteTime < currentTime + scheduleAheadTime) { scheduleNote(); nextNote(); }
        while (seq.nextNoteTime < until) {
            seq.scheduleNote (seq.currentStep, seq.nextNoteTime, tempoNow);
            seq.nextNote (tempoNow);
        }
        nextScheduleTime = seq.nextNoteTime;
    } else if (mode == Mode::host) {
        const double stepDur = 15.0 / blockBpm;
        for (int guard = 0; guard < 4096; ++guard) {
            const double t = blockTime + (hostStepPpq (nextAbsStep) - blockPpq) * 60.0 / blockBpm;
            if (t >= until) { nextScheduleTime = t; break; }
            if (t >= blockTime - stepDur) {
                const int step = (int) (((nextAbsStep % kNumSteps) + kNumSteps) % kNumSteps);
                seq.scheduleNote (step, t, blockBpm);
            }
            ++nextAbsStep;
        }
    }
}

void Instrument::queueMidi (uint64_t frame, uint8_t b0, uint8_t b1, uint8_t b2)
{
    if (midiCount < kMaxMidi) midiQ[(size_t) midiCount++] = { frame, b0, b1, b2 };
}

// ------------------------------------------------------------------ sequencer callbacks
void Instrument::onHit (const Hit& h)
{
    engine.beginHit (h.cutoff);
    playSound (h.sound, h.time, h.v, h.pitch, engine, rng, engine.noiseDuration());
    engine.endHit();

    const int note = data::kSounds[(size_t) h.sound].midi;
    const int vel = midiVelocity (h.v);
    const uint64_t on = (uint64_t) std::max (0.0, jsRound (h.time * sr));
    queueMidi (on, 0x99, (uint8_t) note, (uint8_t) vel);                                       // channel 10
    queueMidi ((uint64_t) std::max (0.0, jsRound ((h.time + 0.1) * sr)), 0x89, (uint8_t) note, 0);

    if (rec.state == RecState::recording && h.time >= rec.startTime - 0.05 && takeSink != nullptr) {
        const double noteTime = std::max (0.0, h.time - rec.startTime);
        takeSink->takeNote ({ true, noteTime, note, vel });
        takeSink->takeNote ({ false, noteTime + 0.1, note, 0 });
    }
}

void Instrument::onStepScheduled (int step, double time)
{
    emit (UiKind::playhead, step, time);
    if (rec.state == RecState::armed && step == 0) {
        rec.state = RecState::recording;
        rec.startTime = time;
        rec.startFrame = (uint64_t) std::max (0.0, jsRound (time * sr));
        emit (UiKind::status, (int32_t) Status::recording, time);
    }
}

void Instrument::onFillUi (FillUi state, double time)
{
    emit (UiKind::fill, state == FillUi::idle ? 0 : state == FillUi::armed ? 1 : 2, time);
}

} // namespace trommel
