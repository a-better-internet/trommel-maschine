# Trommel Maschine — Mac plugin (AU · VST3 · Standalone)

The browser instrument [`index.html`](../index.html) (branch `claude/elegant-hypatia-n0ys94`, commit `52cd959`)
ported to a JUCE 9 plugin: Audio Unit, VST3 and Standalone app, universal binary (Apple Silicon + Intel),
macOS 11+. Built, tested, validated with `auval` and packaged by
[`.github/workflows/plugin-macos.yml`](../.github/workflows/plugin-macos.yml).

* Phase 0 source pin-down and the full feature inventory: [`docs/PHASE0-INVENTORY.md`](docs/PHASE0-INVENTORY.md)
* Installing: [`packaging/INSTALL-mac.txt`](packaging/INSTALL-mac.txt)

![The plugin window, playing (rendered by the host test under Xvfb with WebKitGTK)](docs/plugin-window-linux.png)

| | |
|---|---|
| Name / manufacturer code / plugin code | Trommel Maschine / `Abin` / `Trml` (AU type `aumu`) |
| Bundle id | `net.abetterinternet.trommelmaschine` |
| I/O | no audio input, stereo out (mono instrument on both channels), no MIDI in, MIDI out |
| Parameters | 326, all automatable — every control, every step and every pattern-library preset |
| Programs | 76 = the pattern library |

## How it is built

```
index.html ──(tools/extract-data.mjs)──> core/Data.generated.h, ui/src/data.generated.js   sounds, presets, fills, ranges
           ──(ui/build.mjs)───────────> ui/dist/index.html                                the plugin window

core/        pure C++20, no JUCE: the web page's logic and Web Audio graph
  Sequencer    getCompositePattern, scheduleNote, nextNote, fills, humanizer — line-for-line port
  Sounds       the 48 sound recipes (tone / noise / metal / partials voices)
  WebAudio     Chromium's oscillator wavetables, AudioParam automation, biquads, 4x-oversampled WaveShaper
  Engine       the audio graph, rendered in 128-frame quanta on an absolute frame clock like an AudioContext
  Instrument   transport (free run + host sync), MIDI out, recorder tap, UI event stream (real-time safe)
  TakeEncoder  encodeWav24 / buildMidi / file names
source/      the JUCE plugin: parameters, processor, take writer thread, editor (native web view)
tests/       parity tests against Chromium, instrument tests, host test, UI parity test
```

Every random number is drawn in the same order as the web page, so with the same seed the plugin makes
the same decisions as the page — that is what the note-parity test checks.

## Feature map (web → plugin)

| Web page (`docs/PHASE0-INVENTORY.md`) | Plugin |
|---|---|
| Tempo, Swing, Drive, Master, Humanize sliders | parameters `tempo`, `swing`, `drive`, `master`, `humanize` (same ranges, steps, defaults, readouts) |
| Play / Stop | buttons (commands); also the automatable `play` parameter; DAW transport when SYNC is on |
| Record → WAV 24 / MIDI export | same buttons; recorder tap in `Instrument`, encoding on a background thread, save dialog |
| Fill button, Style (22), Length (3), key `F` | same; `fillStyle`, `fillLength` parameters; `fillTrigger` parameter for automation |
| 12 lanes × mute / sound (48) / volume / pitch | `l{lane}_mute`, `l{lane}_sound`, `l{lane}_vol`, `l{lane}_pitch` |
| 12 × 16 manual steps | `s{lane}_{step}` (e.g. "Kick Step 05") |
| Pattern library: 76 layerable presets, House Basic on at start | `p{index}` ("Preset House Basic"), `p0` on by default; also the 76 programs |
| Clear All Active | same button (all presets and steps off; sounds, volumes, pitches, mutes kept) |
| Lane name click = audition; sound change auditions | same |
| Status line, playhead, fill-button states, record-button state, step colours, readouts | same DOM and styles, driven by the processor |
| Sound engine: 4 voice types, per-hit humanize low-pass, drive WaveShaper (4x), master gain | `core/Engine` (Chromium's algorithms) |
| Humanize (timing / velocity / tone / pitch, limb model, drifts) | `core/Sequencer` (line-for-line) |
| Fills (21 types + Auto, lengths, crash landing, between-step events) | `core/Sequencer` (line-for-line) |

Nothing was dropped, merged or simplified.

## Proof of parity (measured)

The reference data is produced by driving the **real, unmodified** `index.html` in headless Chromium
158.0.8127.36 (`tests/reference/harness.mjs`): `Math.random` is replaced by a seeded generator, `AudioContext`
by an `OfflineAudioContext`, and a probe records every `sound.play(...)` call. The page's own code makes
every decision.

| Test | What | Result |
|---|---|---|
| Note parity (`tm_note_parity`) | 263 scenarios (every preset, every sound, every fill style × length, swing, tempo changes, humanize 0–100, mutes, live edits): time, velocity, pitch, cutoff of every hit and the RNG call count | **15,013 hits, 0 failed**; worst relative error 2.53e-16 (tolerance 1e-9). Mutation check: a 0.1 ms timing change fails 102 scenarios, one changed fill velocity fails 8 |
| Level parity (`tm_level_parity`) | 69 scenarios rendered by Chromium vs the plugin engine: overall RMS, RMS per 250 ms window, peak | **0 failed**; worst overall RMS diff **0.0004 dB**, worst window **0.0013 dB**, worst peak **0.0002 dB** (tolerances 0.75 / 1.5 / 2.0 dB) |
| Waveform parity (`tm_waveform_parity`) | sample-by-sample residual vs Chromium | residual/signal **−67.8 dB** (drive + humanize), **−80.8 dB** (tom fill), **−106.3 dB** (all sounds at 44.1 kHz); limit −40 dB |
| Export parity (`tm_export_parity`) | WAV and MIDI files written by the page's encoder vs the plugin's | **byte-identical** (6 files) + 4 file-name checks |
| Instrument (`tm_instrument_test`) | plugin transport vs the offline reference path; host sync; recording; audition; stress | **327 checks, 0 failed**: free-run output **bit-identical** in 68 scenarios × 3 block-size patterns (1…4096 frames); host grid within **0.5 frame** of exact in 54 cases (3 rates × 3 tempos × 2 swings × 3 block sizes); loops never double or drop a downbeat; 44.1–192 kHz × block sizes 1/17/1024/8192 with everything on at maximum: finite, peak 0.567, 0 voices stolen |
| Sanitizers | all of the above under ASan + UBSan | clean |
| Host test (`TrommelHostTest`) | loads the **built** VST3 and AU (arm64, and the VST3 also as x86_64 under Rosetta) through JUCE hosting like a DAW | all 326 parameters, 76 programs, state round trip; **audio bit-identical** to the core in free run (8 s with live parameter changes and fills) and in host sync (swing, humanize, a host loop); **MIDI out identical** (sample-exact for VST3; per block for AU, because JUCE's AU *host* code drops the in-block offsets of MIDI coming out of a plugin); kicks on the host beat grid (0.00 frames off); the editor opens, and clicking its Play button plays (checked under Xvfb) |
| `auval -strict` | Apple's AU validator, arm64 and x86_64 | **AU VALIDATION SUCCEEDED** on both |
| UI parity (`tests/ui/ui-parity.mjs`) | plugin window vs the web page in Chromium, pixel by pixel | **0 differing pixels** at 1280 px and 1100 px wide and after the same edits in both |

Notes:
* Level and waveform numbers compare against Chromium's `OfflineAudioContext`. The small waveform residuals
  come from the order of floating-point operations in Chromium's SIMD code paths, not from different behaviour.
* "Bit-identical" for the instrument and host tests means the plugin's real-time path (any block size,
  live scheduling, the JUCE wrapper) produces exactly the samples of the offline path that is compared with
  Chromium above.

## Intentional differences from the web version

Behaviour

1. **Host sync (new).** With SYNC on (default) the pattern follows the DAW: step *k* sits at PPQ `k/4`
   (odd steps later by `swing/100 × ⅛` beat, the same MPC swing), tempo comes from the host, Play/Stop follow
   the host transport. The bar always loops every 4 beats aligned to PPQ 0, whatever the host's time signature.
   While the host plays, the plugin's Play button does nothing and Stop only cancels a queued fill. On a host
   jump (loop, seek) everything scheduled ahead is dropped and playback continues from the new position.
   With SYNC off, or in the Standalone app, Play/Stop/Tempo work exactly like the web page.
2. **First host-synced step.** A step exactly at the moment the host starts (or jumps) can sound up to ~4 ms
   late (the web page's "never schedule in the past" clamp: render horizon + 1 ms).
3. **Scheduling look-ahead.** The web page schedules 100 ms ahead from a 25 ms timer; the plugin schedules
   0.35 step + 128 frames ahead from the audio callback. The notes are identical (see tests); a live edit
   (step, tempo, preset) is picked up sooner in the plugin.
4. **True silence when stopped.** Chromium's WaveShaper keeps outputting the drive curve's DC value forever
   after the first sound (−104 dBFS at drive 0, about −78 dBFS at drive 0.6). The plugin matches this while
   the transport runs and outputs exact zeros 4 render quanta after the last voice once stopped.
5. **Voice limit.** 1024 simultaneous voices (oldest stolen) and 512 per-hit humanize filters (a hit without one
   plays undarkened); Chromium has no fixed limit. The stress test (all 76 presets + all 192 steps, 200 BPM,
   humanize 100, a fill every half second) never needs more: 0 voices stolen.
6. **Random numbers.** The web page uses the browser's unseeded `Math.random`; the plugin uses mulberry32 seeded
   per instance (the tests seed both sides identically). Different instances humanize differently, like two
   browser tabs.
7. **Sample rate.** The plugin runs at the host's rate (tested 44.1–192 kHz); the web page asks for 48 kHz.
   Recordings are written at the host rate (still 24-bit stereo), and the file name shows that rate.

Additions (things the web page does not have)

8. **MIDI out.** Every hit is sent as MIDI on channel 10 (the General MIDI notes of the web's MIDI export,
   velocity `round(v × 127)` clamped 1–127, note-off after 100 ms). Auditions send no MIDI. No MIDI input
   (as agreed): the VST3 declares none; an Audio Unit instrument (`aumu`) always has a MIDI input by
   definition of the format, and the plugin ignores whatever arrives there.
9. **SYNC button** (`followHost` parameter) between Stop and Record, styled like the transport buttons. It is
   hidden for the UI pixel comparison; everything else in the window is the web page.
10. **Automation parameters** `play` and `fillTrigger` (a rising edge = pressing Fill with the current Style and
    Length). Play is kept in step with the Play/Stop buttons.
11. **Programs.** The 76 programs are the pattern library: choosing program *N* turns every preset off and
    preset *N* on. In the window, presets stay layers exactly like the web page.

Host and platform conventions

12. **Projects never auto-play:** Play is switched off when a project or preset is loaded.
13. **Export** opens a save dialog (pre-filled with the web page's file name, in `~/Downloads`) instead of a
    browser download.
14. **File-name BPM** can show up to 2 decimals when the DAW tempo is fractional (the web tempo is always an
    integer). The time stamp is taken when encoding finishes rather than at the moment Stop Recording is
    pressed (a fraction of a second later).
15. **UI timing.** The playhead, fill and status updates are shown when the host has rendered that audio
    (the web page uses `ctx.currentTime`, also without output-latency compensation).
16. **Keyboard `F`** works while the plugin window has keyboard focus; some DAWs keep keys for themselves.
17. **Window** opens at 1280 × 860 (the page's desktop layout) and is resizable; the page scrolls inside it,
    like a browser window of that size.
18. **Sample-rate change** in the host re-initialises the instrument (stops playback, like reloading the page).

## Building

```bash
cmake -S plugin -B build -DCMAKE_BUILD_TYPE=Release        # fetches JUCE 9.0.6; universal on macOS
cmake --build build --config Release
cd build && ctest -C Release --output-on-failure            # core parity + instrument tests
./build/TrommelHostTest_artefacts/Release/TrommelHostTest "build/TrommelMaschine_artefacts/Release/VST3/Trommel Maschine.vst3" --editor
```

`-DTM_BUILD_PLUGIN=OFF` builds only the core and its tests (no JUCE); `-DTM_SANITIZE=ON` adds ASan/UBSan;
`-DFETCHCONTENT_SOURCE_DIR_JUCE=/path/to/JUCE` uses a local JUCE checkout.

### When `index.html` changes

```bash
node plugin/tools/extract-data.mjs                     # regenerate the data tables (sounds, presets, fills, ranges)
cd plugin/ui && npm ci && npm run build && cd ../..     # regenerate the plugin window (CI fails if it is stale)
# reference data from the real page in Chromium (needs `playwright` with Chromium):
node plugin/tests/reference/make-golden.mjs             # golden-notes.json
node plugin/tests/reference/make-golden.mjs --levels    # golden-levels.json
node plugin/tests/reference/make-golden.mjs --waves     # golden-waveforms.json
node plugin/tests/reference/make-export-golden.mjs      # golden-export.json
node plugin/tests/ui/ui-parity.mjs                      # plugin window vs web page
```

Changes to the page's sound or sequencing *code* (not just data) have to be ported to `core/` by hand; the
parity tests then show whether the port is exact.

## Licences

* **JUCE 9** is dual-licensed: AGPLv3 or a commercial licence. This repository is public, so building it under
  AGPLv3 costs nothing — but distributing plugin binaries under AGPLv3 means the plugin's source must be
  available under AGPLv3 as well. Closed-source distribution needs a JUCE commercial licence. The repository
  has no licence file yet; choosing one is the owner's decision.
* **Chromium / Blink** (BSD-3-Clause, © The Chromium Authors): `core/WebAudio.cpp` re-implements Chromium's
  Web Audio algorithms (oscillator wavetables, AudioParam automation timing, biquad coefficients, the
  WaveShaper's 4x oversampling filters) so the output matches the browser.
* **Steinberg VST3 SDK** (via JUCE) — VST is a registered trademark of Steinberg Media Technologies GmbH.
* **Font Awesome Free 6.0.0** (inlined in the plugin window): icons CC BY 4.0, font SIL OFL 1.1, CSS MIT.
* **Space Grotesk** (via @fontsource, inlined): SIL Open Font License 1.1.
* **Tailwind CSS 3.4.17** (compiled into the plugin window): MIT.
