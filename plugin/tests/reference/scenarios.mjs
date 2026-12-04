// Scenario list shared by the note-parity (golden-notes) and level-parity (golden-levels) references.
// Every scenario is plain data; the harness applies it to the web page, the C++ test applies it to the port.
//
// Scenario fields:
//   name, seed (Math.random seed), presets (indices of active preset layers),
//   tempo, swing, drive, master, humanize (slider units: 60..200, 0..100, 0..1, 0..1, 0..100),
//   lanes: { laneIndex: { vol, pitch, muted, sound (id), pattern ("0101...") } },
//   steps: number of 16th steps scheduled (step 0 = startPlayback),
//   events: [{ step, type: fill|tempo|swing|humanize|mute|vol|preset|step, ... }] applied right before that step.
import { DRUM_NAMES, SOUNDS, RAW_PRESETS, FILL_STYLES, FILL_LENGTHS } from '../../ui/src/data.generated.js';

function mulberry (seed) {
  let a = seed >>> 0;
  return () => {
    a |= 0; a = a + 0x6D2B79F5 | 0;
    let t = Math.imul(a ^ a >>> 15, 1 | a);
    t = t + Math.imul(t ^ t >>> 7, 61 | t) ^ t;
    return ((t ^ t >>> 14) >>> 0) / 4294967296;
  };
}

const base = (o) => ({ seed: 1, presets: [0], tempo: 120, swing: 0, drive: 0, master: 0.8, humanize: 0, steps: 32, lanes: {}, events: [], ...o });
const round2 = (x) => Math.round(x * 100) / 100;

export function noteScenarios () {
  const out = [];
  const pick = mulberry(20240611);
  const ri = (lo, hi) => lo + Math.floor(pick() * (hi - lo + 1));

  // 1. Every preset on its own, a mix of tempos / swing, humanize off and on
  RAW_PRESETS.forEach((p, i) => {
    out.push(base({ name: `preset/${i}/${p.name}`, seed: 100 + i, presets: [i], tempo: ri(70, 180),
      swing: i % 3 === 0 ? 0 : ri(0, 100), humanize: i % 2 === 0 ? 0 : ri(1, 100), steps: 40 }));
  });

  // 2. Layered presets (composite patterns)
  for (let k = 0; k < 16; k++) {
    const n = 2 + (k % 4);
    const set = new Set();
    while (set.size < n) set.add(ri(0, RAW_PRESETS.length - 1));
    out.push(base({ name: `layers/${k}`, seed: 300 + k, presets: [...set], tempo: ri(80, 170), swing: ri(0, 60),
      humanize: k % 2 ? ri(10, 90) : 0, steps: 48 }));
  }

  // 3. Every fill style x every length, requested at different points, humanize off and on
  FILL_STYLES.forEach((f, si) => {
    FILL_LENGTHS.forEach((l, li) => {
      out.push(base({ name: `fill/${f.id}/${l.steps}`, seed: 500 + si * 3 + li, presets: [si % RAW_PRESETS.length],
        tempo: ri(90, 160), swing: (si + li) % 2 ? ri(0, 70) : 0, humanize: li === 1 ? ri(20, 100) : 0,
        steps: 64, events: [{ step: ri(0, 15), type: 'fill', style: f.id, length: l.steps }] }));
    });
  });
  // Auto fill: many seeds (the style is drawn from Math.random)
  for (let k = 0; k < 12; k++) {
    out.push(base({ name: `fill/auto-seeds/${k}`, seed: 900 + k, presets: [ri(0, RAW_PRESETS.length - 1)], tempo: ri(80, 170),
      humanize: ri(0, 100), steps: 96,
      events: [{ step: 1, type: 'fill', style: 'auto', length: 8 }, { step: 33, type: 'fill', style: 'auto', length: 16 }, { step: 70, type: 'fill', style: 'auto', length: 4 }] }));
  }

  // 4. Fill button edge cases
  out.push(base({ name: 'fill/cancel', steps: 48, events: [{ step: 2, type: 'fill', style: 'toms', length: 8 }, { step: 5, type: 'fill', style: 'toms', length: 8 }] }));
  out.push(base({ name: 'fill/cancel-rearm', steps: 64, events: [{ step: 2, type: 'fill', style: 'toms', length: 8 }, { step: 5, type: 'fill', style: 'toms', length: 8 }, { step: 6, type: 'fill', style: 'snare', length: 16 }] }));
  out.push(base({ name: 'fill/during-fill', humanize: 40, steps: 80, events: [{ step: 3, type: 'fill', style: 'build', length: 8 }, { step: 10, type: 'fill', style: 'kit', length: 16 }] }));
  out.push(base({ name: 'fill/cancel-during-fill', steps: 64, events: [{ step: 3, type: 'fill', style: 'build', length: 8 }, { step: 10, type: 'fill', style: 'kit', length: 16 }, { step: 12, type: 'fill', style: 'kit', length: 16 }] }));
  out.push(base({ name: 'fill/before-play', steps: 48, events: [{ step: 0, type: 'fill', style: 'flams', length: 16 }] }));
  out.push(base({ name: 'fill/late-request', steps: 48, events: [{ step: 9, type: 'fill', style: 'linear', length: 8 }] }));
  out.push(base({ name: 'fill/exact-start', steps: 48, events: [{ step: 8, type: 'fill', style: 'snare', length: 8 }] }));
  out.push(base({ name: 'fill/back-to-back', humanize: 70, steps: 96, events: [{ step: 1, type: 'fill', style: 'traproll', length: 4 },
    { step: 17, type: 'fill', style: 'stutter', length: 8 }, { step: 33, type: 'fill', style: 'batucada', length: 16 }, { step: 49, type: 'fill', style: 'breakchop', length: 16 }] }));
  out.push(base({ name: 'fill/muted-lanes', steps: 48, lanes: { 4: { muted: true }, 9: { muted: true } }, events: [{ step: 1, type: 'fill', style: 'toms', length: 16 }] }));
  out.push(base({ name: 'fill/no-presets', presets: [], steps: 48, events: [{ step: 1, type: 'fill', style: 'kit', length: 8 }] }));

  // 5. Humanize sweep (same groove, every 10%), plus extremes with swing and tempo
  for (let h = 0; h <= 100; h += 10) out.push(base({ name: `humanize/${h}`, seed: 1200 + h, presets: [3], humanize: h, steps: 64 }));
  for (const [tempo, swing, h] of [[60, 0, 100], [200, 0, 100], [60, 100, 100], [200, 100, 100], [133, 57, 1], [97, 23, 99]])
    out.push(base({ name: `humanize/extreme/${tempo}/${swing}/${h}`, seed: 1300 + tempo + swing + h, presets: [1, 5], tempo, swing, humanize: h, steps: 64 }));

  // 6. Every sound, on rotating lanes, with pitch / volume variety (incl. the v < 0.01 cutoff)
  SOUNDS.forEach((s, i) => {
    const lane = i % DRUM_NAMES.length;
    const pattern = '1010010010100101';
    out.push(base({ name: `sound/${s.id}`, seed: 1500 + i, presets: [], tempo: 120, humanize: i % 3 === 0 ? 60 : 0,
      lanes: { [lane]: { sound: s.id, pattern, pitch: round2(0.5 + (i % 7) * 0.25), vol: round2(0.2 + (i % 5) * 0.2) } } }));
  });
  out.push(base({ name: 'edge/vol-below-threshold', lanes: { 0: { vol: 0.01 }, 1: { vol: 0 }, 2: { vol: 0.02 } }, humanize: 100, steps: 48 }));
  out.push(base({ name: 'edge/all-lanes-every-step', presets: [], humanize: 50, lanes: Object.fromEntries(DRUM_NAMES.map((_, i) => [i, { pattern: '1111111111111111' }])) }));

  // 7. Live changes while playing: tempo, swing, humanize, mute, volume, preset layers, step edits
  out.push(base({ name: 'live/tempo-ramp', humanize: 30, steps: 64, events: [60, 80, 100, 140, 180, 200, 61].map((v, k) => ({ step: 3 + k * 8, type: 'tempo', value: v })) }));
  out.push(base({ name: 'live/swing-changes', steps: 64, events: [0, 25, 50, 100, 13].map((v, k) => ({ step: 1 + k * 11, type: 'swing', value: v })) }));
  out.push(base({ name: 'live/humanize-on-off', steps: 64, events: [{ step: 4, type: 'humanize', value: 80 }, { step: 20, type: 'humanize', value: 0 }, { step: 30, type: 'humanize', value: 100 }, { step: 47, type: 'humanize', value: 5 }] }));
  out.push(base({ name: 'live/mute', humanize: 50, steps: 48, events: [{ step: 2, type: 'mute', lane: 0, value: true }, { step: 9, type: 'mute', lane: 2, value: true }, { step: 18, type: 'mute', lane: 0, value: false }] }));
  out.push(base({ name: 'live/volume', steps: 48, events: [{ step: 2, type: 'vol', lane: 0, value: 0.3 }, { step: 9, type: 'vol', lane: 2, value: 0 }, { step: 18, type: 'vol', lane: 2, value: 1 }] }));
  out.push(base({ name: 'live/presets', humanize: 20, steps: 64, events: [{ step: 5, type: 'preset', idx: 7, on: true }, { step: 17, type: 'preset', idx: 0, on: false }, { step: 33, type: 'preset', idx: 40, on: true }, { step: 50, type: 'preset', idx: 7, on: false }] }));
  out.push(base({ name: 'live/steps', presets: [], steps: 48, events: [{ step: 1, type: 'step', lane: 0, index: 4, value: 1 }, { step: 3, type: 'step', lane: 1, index: 4, value: 1 }, { step: 20, type: 'step', lane: 0, index: 4, value: 0 }, { step: 21, type: 'step', lane: 3, index: 6, value: 1 }] }));
  out.push(base({ name: 'live/fill-with-changes', humanize: 65, steps: 80, events: [{ step: 2, type: 'fill', style: 'gallop', length: 16 },
    { step: 18, type: 'tempo', value: 95 }, { step: 20, type: 'mute', lane: 4, value: true }, { step: 26, type: 'swing', value: 40 }, { step: 40, type: 'fill', style: 'clap', length: 8 }] }));

  // 8. Long random sessions (everything at once)
  for (let k = 0; k < 8; k++) {
    const events = [];
    for (let s = 1; s < 128; s++) {
      if (pick() < 0.05) events.push({ step: s, type: 'fill', style: FILL_STYLES[ri(0, FILL_STYLES.length - 1)].id, length: FILL_LENGTHS[ri(0, 2)].steps });
      if (pick() < 0.03) events.push({ step: s, type: 'tempo', value: ri(60, 200) });
      if (pick() < 0.03) events.push({ step: s, type: 'humanize', value: ri(0, 100) });
      if (pick() < 0.02) events.push({ step: s, type: 'swing', value: ri(0, 100) });
      if (pick() < 0.03) events.push({ step: s, type: 'mute', lane: ri(0, 11), value: pick() < 0.5 });
      if (pick() < 0.03) events.push({ step: s, type: 'preset', idx: ri(0, RAW_PRESETS.length - 1), on: pick() < 0.6 });
    }
    out.push(base({ name: `session/${k}`, seed: 2000 + k, presets: [ri(0, RAW_PRESETS.length - 1), ri(0, RAW_PRESETS.length - 1)],
      tempo: ri(60, 200), swing: ri(0, 100), humanize: ri(0, 100), steps: 128, events }));
  }
  return out;
}

// Level parity: short renders (one sound per scenario, then mixes with drive / humanize / fills).
export function levelScenarios () {
  const out = [];
  SOUNDS.forEach((s, i) => {
    out.push(base({ name: `level/sound/${s.id}`, seed: 3000 + i, presets: [], tempo: 120, steps: 16,
      lanes: { 0: { sound: s.id, pattern: '1000100010001000', vol: 0.8, pitch: 1 } } }));
  });
  for (const pitch of [0.5, 0.73, 1.37, 2]) {
    out.push(base({ name: `level/pitch/${pitch}`, seed: 3100, presets: [0], steps: 16, lanes: Object.fromEntries(DRUM_NAMES.map((_, i) => [i, { pitch }])) }));
  }
  [0, 3, 11, 25, 40, 60].forEach((p, k) => out.push(base({ name: `level/preset/${p}`, seed: 3200 + k, presets: [p], steps: 32 })));
  for (const drive of [0.25, 0.5, 1]) out.push(base({ name: `level/drive/${drive}`, seed: 3300, presets: [0, 3], drive, steps: 32 }));
  for (const master of [0, 0.37, 1]) out.push(base({ name: `level/master/${master}`, seed: 3400, presets: [0], master, steps: 16 }));
  out.push(base({ name: 'level/humanize', seed: 3500, presets: [3, 12], humanize: 100, steps: 32 }));
  out.push(base({ name: 'level/fill', seed: 3600, presets: [5], humanize: 50, steps: 48, events: [{ step: 1, type: 'fill', style: 'kit', length: 16 }] }));
  out.push(base({ name: 'level/everything', seed: 3700, presets: [], drive: 0.6, humanize: 40, steps: 32,
    lanes: Object.fromEntries(DRUM_NAMES.map((_, i) => [i, { pattern: '1001001000100100' }])) }));
  for (const sampleRate of [44100, 96000]) {
    out.push(base({ name: `level/sr${sampleRate}`, seed: 3800, sampleRate, presets: [0, 3], drive: 0.3, steps: 32 }));
  }
  return out;
}

// Waveform parity: short renders compared sample by sample (residual-to-signal ratio).
export function waveScenarios () {
  return [
    base({ name: 'wave/kit-drive-humanize', seed: 4000, presets: [], tempo: 140, drive: 0.6, humanize: 50, steps: 8,
      lanes: Object.fromEntries(DRUM_NAMES.map((_, i) => [i, { pattern: i % 2 ? '0100100100100100' : '1001001001001001' }])) }),
    base({ name: 'wave/fill-toms', seed: 4001, presets: [3], tempo: 170, humanize: 80, steps: 16,
      events: [{ step: 1, type: 'fill', style: 'toms', length: 8 }] }),
    base({ name: 'wave/sounds-44k1', seed: 4002, sampleRate: 44100, presets: [], tempo: 150, drive: 0.2, steps: 8,
      lanes: Object.fromEntries(DRUM_NAMES.map((_, i) => [i, { sound: SOUNDS[(i * 4 + 3) % SOUNDS.length].id, pattern: '1000000010000000'.slice(i % 8) + '1000000010000000'.slice(0, i % 8), pitch: 0.8 + (i % 4) * 0.2 }])) }),
  ];
}
