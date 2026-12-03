// Regenerates golden-notes.json (and, with --levels, golden-levels.json) from the web instrument in Chromium.
//   node plugin/tests/reference/make-golden.mjs [--levels] [--only <substring>]
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
import { withHarness, scenarioSeconds } from './harness.mjs';
import { noteScenarios, levelScenarios } from './scenarios.mjs';

const here = path.dirname(fileURLToPath(import.meta.url));
const args = process.argv.slice(2);
const only = args.includes('--only') ? args[args.indexOf('--only') + 1] : null;
const doLevels = args.includes('--levels');

await withHarness(async ({ run, sha256 }) => {
  const meta = { source: 'index.html', sourceSha256: sha256, chromium: null, generated: new Date().toISOString() };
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
