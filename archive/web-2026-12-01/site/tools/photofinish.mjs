// The three lanes of the speed section, rendered from design/lab/photofinish/render.js (the language the
// owner approved on 2026-11-28, rules in design/explorations/2026-11-28-photofinish-rules.md) with the times
// of src/data/site.ts. Writes public/race/lane-1..3.webp: one lane each, without the ruler, names or the
// judges' line, which the page draws in HTML so they stay text. Times are measured values, never knobs.
//   node tools/photofinish.mjs
import fs from 'node:fs';
import path from 'node:path';
import sharp from 'sharp';
import { chromium } from 'playwright';

const lab = path.resolve('../design/lab/photofinish');
const out = path.resolve('public/race');
fs.mkdirSync(out, { recursive: true });
const uri = (file, mime) => `data:${mime};base64,${fs.readFileSync(file).toString('base64')}`;
const source = fs.readFileSync(path.join(lab, 'render.js'), 'utf8').replace(/^export /gm, '');
const names = 'render, loadAssets, PLAYERS, ORDERS, FRAMES, DEFAULTS, X0, X1, LANE_Y, LANE_H, W, H';
const frames = Object.fromEntries(['lighthouse', 'surfer', 'storm', 'pier', 'comet'].map((k) => [k, uri(path.join(lab, 'frames', `${k}.jpg`), 'image/jpeg')]));
frames.moonbow = uri(path.resolve('public/frames/moonbow.jpg'), 'image/jpeg');
const font = uri(path.resolve('../res/fonts/Onest-Variable.ttf'), 'font/ttf');

const browser = await chromium.launch();
const page = await browser.newPage({ viewport: { width: 1600, height: 900 } });
await page.setContent('<canvas id="c"></canvas>');
await page.addScriptTag({ content: `window.PF = (() => {\n${source}\nreturn { ${names} };\n})();` });
const scale = 1.25;
const result = await page.evaluate(async ({ frames, font, scale }) => {
  const PF = window.PF;
  PF.FRAMES.moonbow = { label: 'Лунная радуга', focus: 0.78 };
  const assets = await PF.loadAssets('./', { font, frames });
  const canvas = document.getElementById('c');
  const cfg = { ...PF.DEFAULTS, frame: 'moonbow', order: 'top', after: 'next', hairline: null, grain: 5 };
  PF.render(canvas, cfg, assets, scale);
  const lanes = PF.LANE_Y.map((y) => ({ x: Math.round(PF.X0 * scale), y: Math.round(y * scale), w: Math.round((PF.X1 - PF.X0) * scale), h: Math.round(PF.LANE_H * scale) }));
  return { png: canvas.toDataURL('image/png'), lanes, span: cfg.span, x0: PF.X0, x1: PF.X1 };
}, { frames, font, scale });
await browser.close();

const png = Buffer.from(result.png.split(',')[1], 'base64');
for (const [i, l] of result.lanes.entries()) {
  const file = path.join(out, `lane-${i + 1}.webp`);
  await sharp(png).extract({ left: l.x, top: l.y, width: l.w, height: l.h }).webp({ quality: 80 }).toFile(file);
  console.log(path.basename(file), `${(fs.statSync(file).size / 1024).toFixed(0)} KB`);
}
console.log(`span ${result.span} s over ${result.lanes[0].w} px`);
