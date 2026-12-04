// Visual parity of the plugin window with the web page: renders both in Chromium at the same size and
// compares the pixels. The plugin-only SYNC button is hidden for the comparison.
//   node tests/ui/ui-parity.mjs [outDir]      (run `npm ci` in plugin/ui first)
//
// No network: the web page's CDN requests are answered locally with the same packages — the Tailwind
// Play CDN with Tailwind 3.4.17 compiled from the web page's own source, cdnjs Font Awesome 6.0.0 and
// Google Fonts Space Grotesk from npm. So this checks the plugin's markup and UI code against the page's.
import fs from 'node:fs';
import path from 'node:path';
import { createRequire } from 'node:module';
import { fileURLToPath } from 'node:url';
const require = createRequire(import.meta.url);
const { chromium } = require('playwright');
const uiRequire = createRequire(path.resolve(path.dirname(fileURLToPath(import.meta.url)), '..', '..', 'ui', 'package.json'));
const tailwindcss = uiRequire('tailwindcss');
const postcss = uiRequire('postcss');
const here = path.dirname(fileURLToPath(import.meta.url));
const root = path.resolve(here, '..', '..', '..');
const outDir = process.argv[2] || path.join(here, 'out');
fs.mkdirSync(outDir, { recursive: true });

const webHtml = fs.readFileSync(path.join(root, 'index.html'), 'utf8');
const twCss = (await postcss([tailwindcss({ content: [{ raw: webHtml, extension: 'html' }] })])
  .process('@tailwind base;\n@tailwind components;\n@tailwind utilities;\n', { from: undefined })).css;
const faDir = path.dirname(uiRequire.resolve('@fortawesome/fontawesome-free/package.json'));
const sgDir = path.dirname(uiRequire.resolve('@fontsource/space-grotesk/package.json'));
const sgCss = ['400', '700'].map(w => fs.readFileSync(path.join(sgDir, `${w}.css`), 'utf8')).join('\n')
  .replace(/url\(\.\/files\//g, 'url(https://fonts.gstatic.com/local/');
async function routeCdn (page) {
  await page.route('**/*', (route) => {
    const url = route.request().url();
    if (url.startsWith('file://')) return route.continue();
    if (url.startsWith('https://cdn.tailwindcss.com'))
      return route.fulfill({ contentType: 'text/javascript', body: `document.head.insertAdjacentHTML('afterbegin', ${JSON.stringify('<style>' + twCss + '</style>')});` });
    if (url.endsWith('/font-awesome/6.0.0/css/all.min.css'))
      return route.fulfill({ contentType: 'text/css', path: path.join(faDir, 'css', 'all.min.css') });
    const wf = url.match(/\/font-awesome\/6\.0\.0\/webfonts\/([\w.-]+)$/);
    if (wf) return route.fulfill({ path: path.join(faDir, 'webfonts', wf[1]) });
    if (url.startsWith('https://fonts.googleapis.com/css2')) return route.fulfill({ contentType: 'text/css', body: sgCss });
    const gf = url.match(/^https:\/\/fonts\.gstatic\.com\/local\/([\w.-]+)$/);
    if (gf) return route.fulfill({ path: path.join(sgDir, 'files', gf[1]) });
    return route.abort();
  });
}

const browser = await chromium.launch();
const shots = {};
for (const [name, file] of [['web', path.join(root, 'index.html')], ['plugin', path.join(root, 'plugin', 'ui', 'dist', 'index.html')]]) {
  for (const width of [1280, 1100, 'edited']) {
    const vw = width === 'edited' ? 1280 : width;
    const page = await browser.newPage({ viewport: { width: vw, height: 900 }, deviceScaleFactor: 1 });
    await routeCdn(page);
    await page.goto('file://' + file, { waitUntil: 'networkidle' });
    await page.addStyleTag({ content: '#syncBtn{display:none!important} *{animation:none!important;transition:none!important;caret-color:transparent!important}' });
    await page.evaluate(() => document.fonts.ready);
    if (width === 'edited') {
      // the same clicks in both pages: presets, steps, mute, lane sliders, sound and fill selects
      await page.click('.preset-btn[data-preset-idx="0"]');
      await page.click('.preset-btn[data-preset-idx="5"]');
      await page.click('.preset-btn[data-preset-idx="40"]');
      const rows = page.locator('#sequencer > div');
      await rows.nth(0).locator('.step-btn').nth(3).click();
      await rows.nth(5).locator('.step-btn').nth(10).click();
      await rows.nth(2).locator('button[title="Mute"]').click();
      await rows.nth(7).locator('input[title="Pitch"]').fill('1.6');
      await rows.nth(7).locator('input[title="Pitch"]').dispatchEvent('input');
      await page.locator('#tempoSlider').fill('150');
      await page.locator('#tempoSlider').dispatchEvent('input');
      await page.locator('#driveSlider').fill('0.37');
      await page.locator('#driveSlider').dispatchEvent('input');
      await page.selectOption('#fillStyle', 'traproll');
      await page.selectOption('#fillLength', '16');
    }
    await page.waitForTimeout(300);
    const p = path.join(outDir, `${name}-${width}.png`);
    await page.screenshot({ path: p, fullPage: true });
    shots[`${name}-${width}`] = await page.screenshot({ fullPage: true, type: 'png' });
    await page.close();
  }
}
// pixel compare in the browser (canvas)
const page = await browser.newPage();
let worst = 0;
for (const width of [1280, 1100, 'edited']) {
  const res = await page.evaluate(async ([a, b]) => {
    const load = (b64) => new Promise((ok) => { const i = new Image(); i.onload = () => ok(i); i.src = 'data:image/png;base64,' + b64; });
    const [ia, ib] = await Promise.all([load(a), load(b)]);
    const w = Math.max(ia.width, ib.width), h = Math.max(ia.height, ib.height);
    const px = (img) => { const c = document.createElement('canvas'); c.width = w; c.height = h; const g = c.getContext('2d'); g.fillStyle = '#ff00ff'; g.fillRect(0, 0, w, h); g.drawImage(img, 0, 0); return g.getImageData(0, 0, w, h).data; };
    const da = px(ia), db = px(ib);
    let diff = 0;
    for (let i = 0; i < da.length; i += 4) {
      if (Math.abs(da[i] - db[i]) + Math.abs(da[i + 1] - db[i + 1]) + Math.abs(da[i + 2] - db[i + 2]) > 48) diff++;
    }
    return { w, h, sizeA: [ia.width, ia.height], sizeB: [ib.width, ib.height], diff, frac: diff / (w * h) };
  }, [shots[`web-${width}`].toString('base64'), shots[`plugin-${width}`].toString('base64')]);
  worst = Math.max(worst, res.frac);
  console.log(`width ${width}: web ${res.sizeA.join('x')} plugin ${res.sizeB.join('x')}, differing pixels ${res.diff} (${(res.frac * 100).toFixed(3)} %)`);
}
await browser.close();
process.exit(worst <= 0.005 ? 0 : 1);
