// Byte-exact reference for the take export: runs the web page's own encodeWav24() and buildMidi()
// (extracted from index.html) on deterministic input and stores the resulting files.
//   node plugin/tests/reference/make-export-golden.mjs
import fs from 'node:fs';
import path from 'node:path';
import vm from 'node:vm';
import { fileURLToPath } from 'node:url';
import { defaultWebPath } from './harness.mjs';

const here = path.dirname(fileURLToPath(import.meta.url));
const src = fs.readFileSync(defaultWebPath, 'utf8');
function extractFunction (name) {
  const start = src.indexOf(`function ${name}(`);
  if (start < 0 || src.indexOf(`function ${name}(`, start + 1) >= 0) throw new Error('need exactly one ' + name);
  let depth = 0, i = src.indexOf('{', start);
  for (; i < src.length; i++) {
    if (src[i] === '{') depth++;
    else if (src[i] === '}' && --depth === 0) break;
  }
  return src.slice(start, i + 1);
}
const ctx = { Blob, Uint8Array, ArrayBuffer, DataView, Math };
vm.createContext(ctx);
vm.runInContext(extractFunction('encodeWav24') + '\n' + extractFunction('buildMidi') + '\nthis.encodeWav24 = encodeWav24; this.buildMidi = buildMidi;', ctx);

let a = 12345;
const rnd = () => { a |= 0; a = a + 0x6D2B79F5 | 0; let t = Math.imul(a ^ a >>> 15, 1 | a); t = t + Math.imul(t ^ t >>> 7, 61 | t) ^ t; return ((t ^ t >>> 14) >>> 0) / 4294967296; };

const cases = [];
// WAV: includes clipping (> 1, < -1), exact +-1, zero, tiny values and rounding edges
for (const [sr, frames] of [[48000, 3000], [44100, 1500]]) {
  const L = new Float32Array(frames), R = new Float32Array(frames);
  for (let i = 0; i < frames; i++) { L[i] = (rnd() * 2 - 1) * 1.3; R[i] = Math.sin(i * 0.01) * (i % 7 === 0 ? 1 : 0.5); }
  L[0] = 1; L[1] = -1; L[2] = 0; L[3] = 1 / 0x7FFFFF / 2; L[4] = -1 / 0x800000 / 2; L[5] = 2; L[6] = -2;
  const blob = ctx.encodeWav24([L, R], sr);
  const bytes = Buffer.from(await blob.arrayBuffer());
  cases.push({ kind: 'wav', sampleRate: sr, left: Buffer.from(L.buffer).toString('base64'), right: Buffer.from(R.buffer).toString('base64'), out: bytes.toString('base64') });
}
// MIDI: unsorted notes, equal times, humanized fractional times, several tempos
for (const bpm of [120, 97, 200, 60]) {
  const notes = [];
  for (let k = 0; k < 400; k++) {
    const t = Math.floor(rnd() * 64) * 0.125 * 120 / bpm + (rnd() - 0.5) * 0.02 * (k % 3);
    const note = [36, 38, 42, 46, 49, 56][k % 6], vel = 1 + Math.floor(rnd() * 127);
    notes.push({ type: 'on', time: Math.max(0, t), note, vel });
    notes.push({ type: 'off', time: Math.max(0, t) + 0.1, note, vel: 0 });
  }
  const blob = ctx.buildMidi(notes, bpm);
  cases.push({ kind: 'midi', bpm, notes, out: Buffer.from(await blob.arrayBuffer()).toString('base64') });
}
fs.writeFileSync(path.join(here, 'golden-export.json'), JSON.stringify({ meta: { source: 'index.html' }, cases }));
console.log('golden-export.json:', cases.length, 'cases');
