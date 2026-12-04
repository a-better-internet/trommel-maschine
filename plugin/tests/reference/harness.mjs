// Drives the REAL web instrument (index.html) in Chromium to produce reference data.
//
// The page's own code makes every decision. The harness only:
//   1. replaces Math.random with mulberry32(seed) before any page script runs (counts calls too),
//   2. swaps AudioContext for an OfflineAudioContext (so audio can be rendered deterministically),
//   3. adds a probe right after playHit's sound.play(...) call and exposes a test handle `window.__tm`
//      (two text insertions, each asserted to match exactly once — no audio or note code is changed),
//   4. blocks all network requests (CDN CSS/fonts are irrelevant to sound and would add randomness).
import fs from 'node:fs';
import path from 'node:path';
import crypto from 'node:crypto';
import { createRequire } from 'node:module';
import { fileURLToPath } from 'node:url';

const require = createRequire(import.meta.url);
const { chromium } = require('playwright');

const here = path.dirname(fileURLToPath(import.meta.url));
export const defaultWebPath = path.resolve(here, '..', '..', '..', 'index.html');

function insertOnce (src, anchor, insertion, where = 'after') {
  const first = src.indexOf(anchor);
  if (first < 0 || src.indexOf(anchor, first + 1) >= 0) throw new Error('harness: anchor must match exactly once: ' + anchor);
  return where === 'after'
    ? src.slice(0, first + anchor.length) + insertion + src.slice(first + anchor.length)
    : src.slice(0, first) + insertion + src.slice(first);
}

export function loadWebSource (webPath = defaultWebPath) {
  const original = fs.readFileSync(webPath, 'utf8');
  let html = original;
  html = insertOnce(html, '        finally { voiceOut = null; }\n',
    '        if (window.__tmProbe) window.__tmProbe(lane, track.sound, time, v, track.pitch * pitchMul, cutoff);\n');
  html = insertOnce(html, '      // Turn on first preset by default\n', `      window.__tm = {
        tracks, activePresets, fill, humanizer, DRUM_NAMES, PRESETS, SOUNDS,
        startPlayback, scheduleNote, nextNote,
        stopScheduler: () => clearTimeout(timerID),
        get currentStep () { return currentStep; },
        get nextNoteTime () { return nextNoteTime; },
        getCtx: () => ctx,
      };
`, 'before');
  return { html, sha256: crypto.createHash('sha256').update(original).digest('hex') };
}

// Runs inside the page before any page script.
function initScript ({ seed, sampleRate, seconds }) {
  let a = seed >>> 0;
  window.__rngCalls = 0;
  Math.random = function () {
    window.__rngCalls++;
    a |= 0; a = a + 0x6D2B79F5 | 0;
    let t = Math.imul(a ^ a >>> 15, 1 | a);
    t = t + Math.imul(t ^ t >>> 7, 61 | t) ^ t;
    return ((t ^ t >>> 14) >>> 0) / 4294967296;
  };
  const Offline = window.OfflineAudioContext;
  window.AudioContext = function () {
    const ctx = new Offline({ numberOfChannels: 2, length: Math.ceil(sampleRate * seconds), sampleRate });
    ctx.resume = () => Promise.resolve();
    return ctx;
  };
  window.webkitAudioContext = window.AudioContext;
}

// Runs inside the page: applies a scenario and schedules every step through the page's own functions.
async function runScenarioInPage ({ sc, render }) {
  const tm = window.__tm;
  const hits = [];
  window.__tmProbe = (lane, sound, time, v, pitch, cutoff) =>
    hits.push([tm.DRUM_NAMES.indexOf(lane), sound, time, v, pitch, cutoff, window.__rngCalls]);

  const setSlider = (id, value) => {
    const el = document.getElementById(id);
    el.value = String(value);
    el.dispatchEvent(new Event('input'));
  };
  const lane = (i) => tm.tracks[tm.DRUM_NAMES[i]];
  const applyEvent = (ev) => {
    switch (ev.type) {
      case 'fill':
        document.getElementById('fillStyle').value = ev.style;
        document.getElementById('fillLength').value = String(ev.length);
        document.getElementById('fillBtn').click();
        break;
      case 'tempo': setSlider('tempoSlider', ev.value); break;
      case 'swing': setSlider('swingSlider', ev.value); break;
      case 'humanize': setSlider('humanizeSlider', ev.value); break;
      case 'mute': lane(ev.lane).muted = ev.value; break;
      case 'vol': lane(ev.lane).vol = ev.value; break;
      case 'preset': if (ev.on) tm.activePresets.add(ev.idx); else tm.activePresets.delete(ev.idx); break;
      case 'step': lane(ev.lane).pattern[ev.index] = ev.value; break;
      default: throw new Error('unknown event ' + ev.type);
    }
  };

  // ---- initial state ----
  tm.activePresets.clear();
  for (const p of sc.presets) tm.activePresets.add(p);
  for (const [i, cfg] of Object.entries(sc.lanes || {})) {
    const tr = lane(Number(i));
    if (cfg.vol !== undefined) tr.vol = cfg.vol;
    if (cfg.pitch !== undefined) tr.pitch = cfg.pitch;
    if (cfg.muted !== undefined) tr.muted = cfg.muted;
    if (cfg.sound !== undefined) tr.sound = cfg.sound;
    if (cfg.pattern !== undefined) cfg.pattern.split('').forEach((c, k) => { tr.pattern[k] = Number(c); });
  }
  setSlider('tempoSlider', sc.tempo);
  setSlider('swingSlider', sc.swing);
  setSlider('driveSlider', sc.drive);
  setSlider('masterSlider', sc.master);
  setSlider('humanizeSlider', sc.humanize);

  const eventsAt = (k) => (sc.events || []).filter(e => e.step === k);
  eventsAt(0).forEach(applyEvent);

  // startPlayback(): initAudio (noise buffer), humanizer.reset(), schedules step 0 via the page scheduler
  tm.startPlayback();
  tm.stopScheduler(); // the harness drives scheduleNote/nextNote itself (no wall-clock timers)
  const stepTimes = [0.05];
  for (let k = 1; k < sc.steps; k++) {
    eventsAt(k).forEach(applyEvent);
    stepTimes.push(tm.nextNoteTime);
    tm.scheduleNote(tm.currentStep, tm.nextNoteTime);
    tm.nextNote();
  }

  const out = { hits, rngCalls: window.__rngCalls, stepTimes };
  if (render) {
    const buf = await tm.getCtx().startRendering();
    const sr = buf.sampleRate;
    const L = buf.getChannelData(0), R = buf.getChannelData(1);
    const win = Math.round(sr * render.window);
    const rms = [];
    let peak = 0, sumAll = 0;
    for (let s = 0; s + win <= L.length; s += win) {
      let acc = 0;
      for (let i = s; i < s + win; i++) { acc += L[i] * L[i]; peak = Math.max(peak, Math.abs(L[i]), Math.abs(R[i])); }
      sumAll += acc;
      rms.push(Math.sqrt(acc / win));
    }
    out.levels = { sampleRate: sr, window: render.window, rms, peak, rmsAll: Math.sqrt(sumAll / (rms.length * win)) };
    if (render.keepAudio) out.audio = Array.from(L);
  }
  return out;
}

export async function withHarness (fn, { webPath } = {}) {
  const { html, sha256 } = loadWebSource(webPath);
  const browser = await chromium.launch();
  try {
    const run = async (sc, { render = null, seconds = 1 } = {}) => {
      const context = await browser.newContext();
      try {
        const page = await context.newPage();
        const errors = [];
        page.on('pageerror', e => errors.push(e.message));
        await page.route('**/*', route => {
          if (route.request().url() === 'http://trommel.test/index.html')
            return route.fulfill({ contentType: 'text/html', body: html });
          return route.abort();
        });
        await page.addInitScript(initScript, { seed: sc.seed, sampleRate: sc.sampleRate || 48000, seconds });
        await page.goto('http://trommel.test/index.html');
        await page.waitForFunction(() => !!window.__tm);
        const result = await page.evaluate(runScenarioInPage, { sc, render });
        if (errors.length) throw new Error(`page errors in ${sc.name}: ${errors.join('; ')}`);
        return result;
      } finally {
        await context.close();
      }
    };
    return await fn({ run, sha256, browserVersion: browser.version() });
  } finally {
    await browser.close();
  }
}

// Duration (s) of a scenario's schedule plus a tail, for sizing the offline render
export function scenarioSeconds (sc, tail = 2.5) {
  let tempo = sc.tempo, t = 0.05;
  for (let k = 1; k < sc.steps; k++) {
    for (const e of sc.events || []) if (e.step === k && e.type === 'tempo') tempo = e.value;
    t += 15 / tempo * 1.5;
  }
  return t + tail;
}
