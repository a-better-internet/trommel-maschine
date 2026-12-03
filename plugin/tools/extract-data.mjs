// Extracts every data table from the web instrument (index.html) and writes
//   plugin/core/Data.generated.h      (C++ single source of truth)
//   plugin/ui/src/data.generated.js   (same data for the plugin UI)
// Nothing here is typed by hand: re-run after any change to the web version.
//
//   node plugin/tools/extract-data.mjs [path/to/index.html]
import fs from 'node:fs';
import path from 'node:path';
import crypto from 'node:crypto';
import vm from 'node:vm';
import { fileURLToPath } from 'node:url';

const here = path.dirname(fileURLToPath(import.meta.url));
const pluginDir = path.resolve(here, '..');
const srcPath = path.resolve(process.argv[2] || path.join(pluginDir, '..', 'index.html'));
const html = fs.readFileSync(srcPath, 'utf8');
const sha = crypto.createHash('sha256').update(html).digest('hex');

const grab = (re, what) => {
  const m = html.match(re);
  if (!m) throw new Error(`extract-data: could not find ${what}`);
  return m[1];
};
const evalJs = (src) => vm.runInNewContext(`(${src})`);

const RAW_PRESETS = evalJs(grab(/const RAW_PRESETS = (\[[\s\S]*?\n      \]);/, 'RAW_PRESETS'));
const DRUM_NAMES = evalJs(grab(/const DRUM_NAMES = (\[.*?\]);/, 'DRUM_NAMES'));
const DEFAULT_SOUNDS = evalJs(grab(/const DEFAULT_SOUNDS = (\{[\s\S]*?\});/, 'DEFAULT_SOUNDS'));
const SOUND_GROUPS = evalJs(grab(/const SOUND_GROUPS = (\[.*?\]);/, 'SOUND_GROUPS'));
const LIMBS = evalJs(grab(/const LIMBS = (\{[\s\S]*?\n      \});/, 'LIMBS'));
const FILL_TYPES = evalJs(grab(/const FILL_TYPES = (\[[\s\S]*?\]);/, 'FILL_TYPES'));
const METAL_RATIOS = evalJs(grab(/const METAL_RATIOS = (\[.*?\]);/, 'METAL_RATIOS'));
const NUM_STEPS = Number(grab(/const NUM_STEPS = (\d+);/, 'NUM_STEPS'));
const CATEGORY_THEMES = evalJs(grab(/const categoryThemes = (\{[\s\S]*?\});/, 'categoryThemes'));

// Sound library metadata, in declaration order (the order is the parameter choice index)
const SOUNDS = [...grab(/const SOUNDS = \{([\s\S]*?)\n      \};/, 'SOUNDS')
  .matchAll(/^\s+(\w+):\s+\{ name: '([^']+)', group: '([^']+)', midi: (\d+),/gm)]
  .map(m => ({ id: m[1], name: m[2], group: m[3], midi: Number(m[4]) }));

// Fill dropdowns (labels, groups and order exactly as in the markup)
const fillStyleHtml = grab(/<select id="fillStyle"[^>]*>([\s\S]*?)<\/select>/, 'fillStyle select');
const FILL_STYLES = [];
{
  let group = '';
  for (const m of fillStyleHtml.matchAll(/<optgroup label="([^"]+)">|<option value="(\w+)"[^>]*>([^<]+)<\/option>|<\/optgroup>/g)) {
    if (m[1]) group = m[1];
    else if (m[2]) FILL_STYLES.push({ id: m[2], label: m[3].replace('&amp;', '&'), group });
    else group = '';
  }
}
const fillLenHtml = grab(/<select id="fillLength"[^>]*>([\s\S]*?)<\/select>/, 'fillLength select');
const FILL_LENGTHS = [...fillLenHtml.matchAll(/<option value="(\d+)"( selected)?>([^<]+)<\/option>/g)]
  .map(m => ({ steps: Number(m[1]), label: m[3], selected: !!m[2] }));

// Global sliders
const SLIDERS = {};
for (const m of html.matchAll(/<input type="range" id="(\w+)Slider" min="([\d.]+)" max="([\d.]+)"(?: step="([\d.]+)")? value="([\d.]+)">/g)) {
  SLIDERS[m[1]] = { min: Number(m[2]), max: Number(m[3]), step: Number(m[4] || 1), def: Number(m[5]) };
}
// Per-lane faders
const laneVol = html.match(/volInput\.min = "([\d.]+)"; volInput\.max = "([\d.]+)"; volInput\.step = "([\d.]+)"/);
const lanePitch = html.match(/pitchInput\.min = "([\d.]+)"; pitchInput\.max = "([\d.]+)"; pitchInput\.step = "([\d.]+)"/);
const trackInit = html.match(/vol: ([\d.]+),\s*pitch: ([\d.]+),/);
if (!laneVol || !lanePitch || !trackInit) throw new Error('extract-data: lane fader specs not found');
const LANE_VOL = { min: +laneVol[1], max: +laneVol[2], step: +laneVol[3], def: +trackInit[1] };
const LANE_PITCH = { min: +lanePitch[1], max: +lanePitch[2], step: +lanePitch[3], def: +trackInit[2] };
const DEFAULT_PRESET = Number(grab(/activePresets\.add\((\d+)\); \/\/ /, 'default preset'));

// ---- sanity checks ----
const fail = (msg) => { throw new Error('extract-data: ' + msg); };
if (DRUM_NAMES.length !== 12) fail('expected 12 lanes');
if (SOUNDS.length !== 48) fail(`expected 48 sounds, found ${SOUNDS.length}`);
if (RAW_PRESETS.length !== 76) fail(`expected 76 presets, found ${RAW_PRESETS.length}`);
if (FILL_STYLES.length !== 22) fail(`expected 22 fill styles, found ${FILL_STYLES.length}`);
for (const t of FILL_TYPES) if (!FILL_STYLES.find(s => s.id === t)) fail('fill type without option: ' + t);
for (const p of RAW_PRESETS) for (const [lane, pat] of Object.entries(p.patterns)) {
  if (!DRUM_NAMES.includes(lane)) fail(`preset ${p.name} uses unknown lane ${lane}`);
  if (!/^[01]{16}$/.test(pat)) fail(`preset ${p.name}/${lane} has a bad pattern`);
}
for (const lane of DRUM_NAMES) {
  if (!SOUNDS.find(s => s.id === DEFAULT_SOUNDS[lane])) fail('bad default sound for ' + lane);
  if (!LIMBS[lane]) fail('no limb for ' + lane);
}

// ---- C++ ----
const q = (s) => JSON.stringify(s);
const num = (x) => { const s = String(x); return /[.e]/.test(s) ? s : s + '.0'; };
const cpp = `// GENERATED by plugin/tools/extract-data.mjs from ${path.basename(srcPath)} — do not edit.
// Source sha256: ${sha}
#pragma once
#include <array>

namespace trommel::data {

inline constexpr const char* kSourceSha256 = ${q(sha)};
inline constexpr int kNumLanes = ${DRUM_NAMES.length};
inline constexpr int kNumSteps = ${NUM_STEPS};
inline constexpr int kNumSounds = ${SOUNDS.length};
inline constexpr int kNumPresets = ${RAW_PRESETS.length};
inline constexpr int kNumFillStyles = ${FILL_STYLES.length};   // dropdown entries (incl. Auto)
inline constexpr int kNumFillTypes = ${FILL_TYPES.length};     // FILL_TYPES (Auto picks from these)
inline constexpr int kNumFillLengths = ${FILL_LENGTHS.length};
inline constexpr int kNumSoundGroups = ${SOUND_GROUPS.length};
inline constexpr int kDefaultPreset = ${DEFAULT_PRESET};

inline constexpr std::array<const char*, kNumLanes> kLaneNames { ${DRUM_NAMES.map(q).join(', ')} };

struct SoundInfo { const char* id; const char* name; const char* group; int midi; };
inline constexpr std::array<SoundInfo, kNumSounds> kSounds {{
${SOUNDS.map(s => `    { ${q(s.id)}, ${q(s.name)}, ${q(s.group)}, ${s.midi} },`).join('\n')}
}};
inline constexpr std::array<const char*, kNumSoundGroups> kSoundGroups { ${SOUND_GROUPS.map(q).join(', ')} };

// Default sound index per lane
inline constexpr std::array<int, kNumLanes> kDefaultSound { ${DRUM_NAMES.map(l => SOUNDS.findIndex(s => s.id === DEFAULT_SOUNDS[l])).join(', ')} };

struct LimbInfo { double scatter; double pocket; bool hands; };
inline constexpr std::array<LimbInfo, kNumLanes> kLimbs {{
${DRUM_NAMES.map(l => `    { ${num(LIMBS[l].scatter)}, ${num(LIMBS[l].pocket)}, ${LIMBS[l].hands} }, // ${l}`).join('\n')}
}};

// Pattern library. patterns[lane] is a 16-char "0101..." string or nullptr if the preset leaves that lane alone.
struct PresetInfo { const char* name; const char* category; std::array<const char*, kNumLanes> patterns; };
inline constexpr std::array<PresetInfo, kNumPresets> kPresets {{
${RAW_PRESETS.map(p => `    { ${q(p.name)}, ${q(p.category)}, { ${DRUM_NAMES.map(l => p.patterns[l] ? q(p.patterns[l]) : 'nullptr').join(', ')} } },`).join('\n')}
}};

struct FillStyleInfo { const char* id; const char* label; const char* group; };
inline constexpr std::array<FillStyleInfo, kNumFillStyles> kFillStyles {{
${FILL_STYLES.map(f => `    { ${q(f.id)}, ${q(f.label)}, ${q(f.group)} },`).join('\n')}
}};
// FILL_TYPES in source order (Auto = FILL_TYPES[floor(rng * N)])
inline constexpr std::array<const char*, kNumFillTypes> kFillTypes { ${FILL_TYPES.map(q).join(', ')} };

struct FillLengthInfo { int steps; const char* label; };
inline constexpr std::array<FillLengthInfo, kNumFillLengths> kFillLengths {{ ${FILL_LENGTHS.map(f => `{ ${f.steps}, ${q(f.label)} }`).join(', ')} }};
inline constexpr int kDefaultFillLength = ${FILL_LENGTHS.findIndex(f => f.selected)};

inline constexpr std::array<double, ${METAL_RATIOS.length}> kMetalRatios { ${METAL_RATIOS.map(num).join(', ')} };

struct SliderSpec { double min, max, step, def; };
${Object.entries(SLIDERS).map(([k, s]) => `inline constexpr SliderSpec k${k[0].toUpperCase() + k.slice(1)} { ${num(s.min)}, ${num(s.max)}, ${num(s.step)}, ${num(s.def)} };`).join('\n')}
inline constexpr SliderSpec kLaneVolume { ${num(LANE_VOL.min)}, ${num(LANE_VOL.max)}, ${num(LANE_VOL.step)}, ${num(LANE_VOL.def)} };
inline constexpr SliderSpec kLanePitch { ${num(LANE_PITCH.min)}, ${num(LANE_PITCH.max)}, ${num(LANE_PITCH.step)}, ${num(LANE_PITCH.def)} };

} // namespace trommel::data
`;

// ---- JS (UI) ----
const js = `// GENERATED by plugin/tools/extract-data.mjs from ${path.basename(srcPath)} — do not edit.
// Source sha256: ${sha}
export const SOURCE_SHA256 = ${q(sha)};
export const DRUM_NAMES = ${JSON.stringify(DRUM_NAMES)};
export const NUM_STEPS = ${NUM_STEPS};
export const DEFAULT_SOUNDS = ${JSON.stringify(DEFAULT_SOUNDS)};
export const SOUND_GROUPS = ${JSON.stringify(SOUND_GROUPS)};
export const SOUNDS = ${JSON.stringify(SOUNDS, null, 1)};
export const RAW_PRESETS = ${JSON.stringify(RAW_PRESETS, null, 1)};
export const FILL_STYLES = ${JSON.stringify(FILL_STYLES, null, 1)};
export const FILL_LENGTHS = ${JSON.stringify(FILL_LENGTHS)};
export const SLIDERS = ${JSON.stringify(SLIDERS)};
export const LANE_VOL = ${JSON.stringify(LANE_VOL)};
export const LANE_PITCH = ${JSON.stringify(LANE_PITCH)};
export const CATEGORY_THEMES = ${JSON.stringify(CATEGORY_THEMES, null, 1)};
export const DEFAULT_PRESET = ${DEFAULT_PRESET};
`;

const outCpp = path.join(pluginDir, 'core', 'Data.generated.h');
const outJs = path.join(pluginDir, 'ui', 'src', 'data.generated.js');
fs.mkdirSync(path.dirname(outCpp), { recursive: true });
fs.mkdirSync(path.dirname(outJs), { recursive: true });
fs.writeFileSync(outCpp, cpp);
fs.writeFileSync(outJs, js);
console.log(`extract-data: ${DRUM_NAMES.length} lanes, ${SOUNDS.length} sounds, ${RAW_PRESETS.length} presets, ` +
  `${FILL_STYLES.length} fill styles, ${FILL_LENGTHS.length} fill lengths, ${Object.keys(SLIDERS).length} global sliders`);
