# Phase 0 — Source and feature inventory

## Source being ported

| | |
|---|---|
| Repository | `a-better-internet/trommel-maschine` |
| Branch | `claude/elegant-hypatia-n0ys94` |
| Commit | `52cd959` (2026-12-03, "Add humanize control and 6 more drum fills") |
| File | `index.html` (single page, 1,820 lines, vanilla JS + Web Audio, Tailwind via CDN) |

Other candidates checked:

| Branch | File | Verdict |
|---|---|---|
| `main` (`16fe60c`) | `index.html` (860 lines) | Strict ancestor of the branch above (0 commits of its own). Missing the sound library, 3 lanes, fills, humanize and WAV recording. **Not used.** |

No other branches or entry files exist. Screenshot of the source as rendered in Chromium: `web-reference.png`
(icons from the Font Awesome CDN were blocked in the sandbox; everything else is as shipped).

DOM count in that render: 299 buttons (192 steps + 76 presets + 12 mutes + 12 lane-name audition buttons + Play, Stop, Record, WAV, MIDI, Fill, Clear All),
14 dropdowns (12 lane sounds + fill style + fill length), 29 sliders (5 global + 12 × volume + 12 × pitch). Every one is listed below.

---

## 1. Global controls

| Control | Type | Range | Step | Default | Units / display |
|---|---|---|---|---|---|
| Tempo | slider | 60 – 200 | 1 | 120 | BPM, shown as integer |
| Swing | slider | 0 – 100 | 1 | 0 | %, MPC-style: even 16ths lengthened by `swing/100 × step × 0.5`, odd 16ths shortened by the same |
| Drive | slider | 0 – 1 | 0.01 | 0.00 | shown with 2 decimals; regenerates the WaveShaper curve |
| Master | slider | 0 – 1 | 0.01 | 0.80 | shown as %; sets master gain directly (no smoothing) |
| Humanize | slider | 0 – 100 | 1 | 0 | %; see §6 |

## 2. Transport and commands

| Command | Behaviour |
|---|---|
| Play (blue circle) | Starts the sequencer from step 1, 50 ms after the press. No-op if already playing. Resets the humanizer drift. |
| Stop (red square) | Stops scheduling, clears playhead, cancels any queued/active fill and pending crash. Sounds already scheduled ring out. |
| Record (black circle) | Toggle. On: arms; recording starts on the next downbeat (step 1); starts playback if stopped. Off: finishes the take (see §8). Ignored while a take is encoding. |
| WAV 24 (yellow, hidden until a take exists) | Downloads the last take as WAV. |
| MIDI (white, hidden until a take exists) | Downloads the last take as MIDI. |
| Fill | Queues a fill (see §5). Pressing again while queued cancels it. |
| Clear All Active | Turns off every pattern-library preset and clears every manual step in all lanes. Does not touch sounds, volumes, pitches or mutes. |
| Lane name (click) | Auditions that lane's current sound at its volume and pitch. |

### Keyboard
| Key | Action |
|---|---|
| `F` / `f` | Same as the Fill button. Ignored with Cmd/Ctrl/Alt, on key-repeat, or while focus is in an input/select. |

There is no spacebar shortcut in the web version.

## 3. Sequencer

* 12 lanes × 16 steps (16th notes, one bar of 4/4). Steps 1, 5, 9, 13 are shaded as beat markers.
* Each lane has: **Mute** toggle (default off), **sound** dropdown (48 sounds, §4), **Volume** slider 0–1 step 0.01 default 0.8, **Pitch** slider 0.5–2 step 0.01 default 1.0 (multiplies every frequency of the sound).
* Lanes and default sounds:

| # | Lane | Default sound |
|---|---|---|
| 1 | Kick | Classic Kick |
| 2 | Snare | Classic Snare |
| 3 | Hi-Hat | Classic Hat |
| 4 | Open Hat | Open Hat |
| 5 | Tom Low | Classic Tom Low |
| 6 | Tom Mid | Classic Tom Mid |
| 7 | Tom High | Classic Tom High |
| 8 | Clap | Classic Clap |
| 9 | Rim | Rim Click |
| 10 | Cymbal | Classic Crash |
| 11 | Perc 1 | Cowbell |
| 12 | Perc 2 | Conga High |

* A step plays if it is set **manually** (red) **or** set by **any active pattern-library preset** (blue). Clicking a step toggles only the manual layer; a blue step clicked becomes red, clicking again returns it to blue.
* Display: playhead outline on the current step column, synced to the audio.

## 4. Sound library (48 sounds, each with a General MIDI drum note used for MIDI export)

* **Kicks (6):** Classic Kick 36 · 808 Boom 36 · 909 Punch 36 · Acoustic Kick 35 · Sub Kick 35 · Hard Kick 36
* **Snares & Claps (10):** Classic Snare 38 · 808 Snare 38 · 909 Snare 40 · Lo-Fi Snare 38 · Brush 40 · Rim Click 37 · Rimshot 37 · Classic Clap 39 · 808 Clap 39 · Finger Snap 39
* **Hats & Cymbals (10):** Classic Hat 42 · 808 Closed Hat 42 · Open Hat 46 · Pedal Hat 44 · Classic Crash 49 · Big Crash 57 · Ride 51 · Ride Bell 53 · China 52 · Splash 55
* **Toms (6):** Classic Tom Low 41 · Classic Tom Mid 45 · Classic Tom High 48 · Floor Tom 43 · 808 Tom 47 · Syn Tom 50
* **Percussion (12):** Cowbell 56 · Agogo 67 · Clave 75 · Wood Block 76 · Shaker 82 · Maracas 70 · Tambourine 54 · Conga High 62 · Conga Low 64 · Bongo 60 · Timbale 65 · Triangle 81
* **FX (4):** Laser Zap 27 · Blip 28 · Noise Burst 30 · Reverse Swell 57

Changing a lane's sound auditions it immediately. Every sound is synthesized (no samples) from four voice types (§9).

## 5. Fills

* **Style** dropdown, 22 entries in this order (index saved in projects):
  Auto (Random) · *Rock & Acoustic:* Tom Roll, Around the Kit, Triplet Toms, Flams, Linear, Double Kick, Breakdown, Paradiddle, Blast Beat, Cymbal Swell · *Snare & Groove:* Snare Roll, Build-Up, Funk Ghosts, Dropout, Percussion, Batucada · *Electronic:* Kick Roll, Clap Riser, Stutter, Break Chop, Trap Hat Roll
* **Length** dropdown: 1 Beat (4 steps) · ½ Bar (8 steps, default) · 1 Bar (16 steps).
* Queued fill starts at step `16 − length` of the first bar where that step hasn't been scheduled yet; it replaces **all** lanes for those steps; then the next downbeat adds Cymbal + Kick at full velocity (the "crash landing") on top of the pattern.
* Fill events can sit between steps (32nds at +0.5, triplets at +⅓/+⅔, flam grace notes at −0.12 step).
* Style and length are read when Fill is pressed, not when it starts.
* Button display: idle (black/yellow), queued (yellow, blinking), playing (red).
* Auto picks a random style per press; Tom Roll randomly ascends (25 %) instead of descending; Stutter repeats whatever the pattern plays on the fill's first step (Kick + Snare if nothing).

## 6. Humanize (0–100 %)

Off at 0 (hits exactly on the grid, velocity unchanged). Above 0, for every scheduled hit:

* **Timing:** whole-kit Ornstein-Uhlenbeck drift (τ 3 s, 7 ms) + per-lane drift (τ 0.8 s, 5 ms) + per-hit Gaussian scatter (6 ms × limb factor, ×1.3 in fills, clipped at ±2.5 σ) + limb pocket (snare +4 ms, hats −2 ms, …) + off-hand +3 ms + fill rush (−6 ms × progress); scaled by humanize^1.3; clipped to ±22 % of a step.
* **Velocity:** metric accents (beat 1.0 / "&" 0.88 / "e","a" 0.76, half depth in fills), off-hand −6 %, Gaussian ±7 %, phrase drift (τ 5 s, ±6 %); scaled linearly; clamped 0.02–1.2.
* **Tone:** a per-hit low-pass (Q 0.5) whose cutoff falls as the hit gets softer (`20 kHz × 0.12^(darkness·h)` × random ±10 %), only inserted when below 16 kHz; pitch ×(1 + h·(0.012·(v−0.85) + 0.003·N)).
* Limb table: Kick (feet, steadiest), Snare, Hi-Hat, Open Hat, 3 toms, Clap, Rim, Cymbal, Perc 1, Perc 2 — each with scatter, pocket and hands/feet flag.

## 7. Pattern library (76 presets, 6 categories; order is saved in projects)

Presets are **layers**: any number can be active at once; each toggles independently (black when active). At start-up **House Basic** is active.

* **Electronic & Dance (15):** House Basic, Techno Pulse, Electro Break, Synthwave, Glitch / IDM, Trance Anthem, Deep House, Acid House, French Touch, Minimal Techno, Hardstyle, Jungle, Breakbeat, Electro Swing, Synth Pop
* **Urban & Bass (16):** Trap Beat, Dubstep, Drum & Bass, Lo-Fi Boom Bap, UK Garage, Drill, Classic Hip Hop, G-Funk, East Coast Boom Bap, R&B Smooth, Neo Soul, Grime, Phonk, Jersey Club, Reggae Drop, Miami Bass
* **Funk, Soul & Disco (11):** Funky Groove, Disco Fever, P-Funk, Motown, James Brown Snare, Boogie Shuffle, Nu Disco, Minneapolis Sound, Soul Ballad, Rare Groove, Go-Go
* **Latin & World (14):** Afrobeat, Bossa Nova, Reggaeton, Salsa Clave, Samba, Cha Cha, Mambo, Rumba, Calypso, Soca, Tango, Afro-Cuban, Cumbia, Merengue
* **Rock & Pop (11):** Kraut Shuffle, Punk Rock, Classic Rock, Hard Rock, Indie Pop, Grunge, Surf Rock, New Wave, Yacht Rock, Motorik Pulse, Prog Polyrhythm
* **Jazz & Blues (9):** Jazz Swing, Blues Shuffle, Bebop, Smooth Jazz, Dixieland, March, Second Line, Funk-Jazz Fusion, Bossa-Jazz

(The source comment says "70 patterns"; the data contains 76.) Presets only set step patterns on the original 9 lanes; they never change sounds, volumes, tempo or other controls.

## 8. Recording and export

* Arming waits for the next downbeat, then captures **both** the master output and MIDI from that exact sample.
* Stop point: the time scheduling has reached (so every logged MIDI note is in the audio), or "now" if the transport is stopped.
* **WAV:** stereo, 24-bit signed PCM, at the audio context rate (48 kHz requested), RIFF format tag 1, clipped to ±1.
* **MIDI:** format 0, 960 PPQN, tempo meta = tempo when recording started, notes on channel 10 (GM drums), velocity = lane volume × hit velocity × 127, note-off 100 ms after each note-on. Humanized timing and velocity are included.
* **File names:** `trommelmaschine_<BPM>bpm_24bit-<rate>kHz_<YYYYMMDD-HHMMSS>.wav` and `trommelmaschine_<BPM>bpm_<YYYYMMDD-HHMMSS>.mid`; `<BPM>` becomes `<min>-<max>` if tempo changed during the take.

## 9. Signal chain (from the Web Audio graph code)

```
per hit:  voice(s) ──> [per-hit LowPass, only when humanize darkens the hit] ──┐
                                                                               ▼
                         WaveShaper (drive curve, 44 100 points, oversample 4x)
                                                                               ▼
                         Gain "Master" (0–1)  ──>  destination (mono upmixed to stereo)
                                                └─> recorder tap (stereo, sample-accurate start/stop)
```

Voice types (all frequencies clamped to 0.45 × sample rate):

* **tone** — OscillatorNode (sine / square / triangle / sawtooth, band-limited) with optional exponential pitch sweep → Gain envelope.
* **noise** — slice of a shared 3-second white-noise buffer from a random offset → BiquadFilter (lowpass / highpass / bandpass, Q) → Gain envelope.
* **metal** — 6 square oscillators at base × {2, 3, 4.16, 5.43, 6.79, 8.21} → bandpass (Q 1) → highpass → Gain envelope.
* **partials** — N oscillators → one BiquadFilter → Gain envelope.
* **Envelope** (all voices): `setValueAtTime(0.0001, t)` → `linearRampToValueAtTime(vol, t+attack)` → `exponentialRampToValueAtTime(0.0001, t+attack+dur)`; sources stop at `t+attack+dur+0.05`.
* Drive curve: `((3+k)·x·20°)/(π + k·|x|)`, k = drive × 100 (output peaks ≈ 0.33–0.35 of full scale).
* Scheduler: 25 ms timer, 100 ms look-ahead, step = ¼ beat, swing per §1.

## 10. Randomness (exact parity depends on these)

All from `Math.random()`, unseeded, in this call order per hit:

1. Start-up: 144 000 calls fill the 3 s noise buffer (at 48 kHz).
2. `noise()` voices: 1 call per noise voice for the buffer offset (e.g. a clap uses 3).
3. Humanizer: Box-Muller Gaussians (2+ calls each) for drift init, drift steps, scatter, velocity, cutoff and pitch — in a fixed order per hit.
4. Fills: Auto style choice (1 call), Tom Roll direction (1 call).

## 11. Displays and other UI state

* Status line: READY · PLAYING · STOPPED · REC ARMED · RECORDING (pulsing) · RECORDING PAUSED · ENCODING… · TAKE READY · FILL ARMED · PRESS PLAY.
* Record button turns red with a pulsing white dot while recording.
* Playhead, step colours (manual red / preset blue / beat-marker shading), active preset buttons, fill button state, mute button yellow when muted, value readouts under every global slider.
