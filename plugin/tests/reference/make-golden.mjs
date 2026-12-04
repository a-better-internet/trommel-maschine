// Regenerates golden-notes.json (and, with --levels, golden-levels.json) from the web instrument in Chromium.
//   node plugin/tests/reference/make-golden.mjs [--levels] [--only <substring>]
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { withHarness, scenarioSeconds } from './harness.mjs';
import { noteScenarios, levelScenarios, waveScenarios } from './scenarios.mjs';

const here = path.dirname(fileURLToPath(import.meta.url));
const args = process.argv.slice(2);
const only = args.includes('--only') ? args[args.indexOf('--only') + 1] : null;
const doLevels = args.includes('--levels');
const doWaves = args.includes('--waves');

await withHarness(async ({ run, sha256, browserVersion }) => {
  const meta = { source: 'index.html', sourceSha256: sha256, chromium: browserVersion, generated: new Date().toISOString() };
  if (doWaves) {
    const results = [];
    for (const sc of waveScenarios()) {
      const seconds = scenarioSeconds(sc, 0.6);
      const r = await run(sc, { render: { window: 0.25, keepAudio: true }, seconds });
      results.push({ scenario: sc, seconds, audioF32Base64: Buffer.from(new Float32Array(r.audio).buffer).toString('base64') });
      console.log(sc.name, r.audio.length, 'samples');
    }
    fs.writeFileSync(path.join(here, 'golden-waveforms.json'), JSON.stringify({ meta, results }));
    return;
  }
  if (!doLevels) {
    const scenarios = noteScenarios().filter(s => !only || s.name.includes(only));
    const results = [];
    let totalHits = 0;
    for (const sc of scenarios) {
      const r = await run(sc);
      totalHits += r.hits.length;
      results.push({ scenario: sc, hits: r.hits, stepTimes: r.stepTimes, rngCalls: r.rngCalls });
    }
    fs.writeFileSync(path.join(here, 'golden-notes.json'), JSON.stringify({ meta, results }));
    console.log(`golden-notes.json: ${results.length} scenarios, ${totalHits} hits`);
  } else {
    const scenarios = levelScenarios().filter(s => !only || s.name.includes(only));
    const results = [];
    for (const sc of scenarios) {
      const r = await run(sc, { render: { window: 0.25 }, seconds: scenarioSeconds(sc) });
      results.push({ scenario: sc, seconds: scenarioSeconds(sc), levels: r.levels, hits: r.hits.length });
      console.log(sc.name, (20 * Math.log10(r.levels.rmsAll + 1e-12)).toFixed(2), 'dBFS rms', (20 * Math.log10(r.levels.peak + 1e-12)).toFixed(2), 'dBFS peak');
    }
    fs.writeFileSync(path.join(here, 'golden-levels.json'), JSON.stringify({ meta, results }));
    console.log(`golden-levels.json: ${results.length} scenarios`);
  }
});
