// Writes the sound bench's demo track (src/client/sound/synth.ts) to a 16-bit WAV, so Moonbow's own
// meters can be captured while they read the very samples the site's meters read.
//   node tools/demo-track.mjs [out.wav]
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';
import * as esbuild from 'esbuild';
import { chromium } from 'playwright';

const out = path.resolve(process.argv[2] || path.join(os.tmpdir(), 'moonbow-site', 'demo-track.wav'));
const bundle = await esbuild.build({
  entryPoints: ['src/client/sound/synth.ts'],
  bundle: true,
  format: 'iife',
  globalName: 'synth',
  write: false,
});
const browser = await chromium.launch();
const page = await browser.newPage();
await page.addScriptTag({ content: bundle.outputFiles[0].text });
const { rate, data } = await page.evaluate(async () => {
  const t = await window.synth.renderTrack();
  const pcm = new Int16Array(t.l.length * 2);
  for (let i = 0; i < t.l.length; i++) {
    pcm[i * 2] = Math.max(-32768, Math.min(32767, Math.round(t.l[i] * 32767)));
    pcm[i * 2 + 1] = Math.max(-32768, Math.min(32767, Math.round(t.r[i] * 32767)));
  }
  const bytes = new Uint8Array(pcm.buffer);
  let s = '';
  for (let i = 0; i < bytes.length; i += 0x8000) s += String.fromCharCode.apply(null, bytes.subarray(i, i + 0x8000));
  return { rate: t.rate, data: btoa(s) };
});
await browser.close();

const pcm = Buffer.from(data, 'base64');
const header = Buffer.alloc(44);
header.write('RIFF', 0);
header.writeUInt32LE(36 + pcm.length, 4);
header.write('WAVEfmt ', 8);
header.writeUInt32LE(16, 16);
header.writeUInt16LE(1, 20);
header.writeUInt16LE(2, 22);
header.writeUInt32LE(rate, 24);
header.writeUInt32LE(rate * 4, 28);
header.writeUInt16LE(4, 32);
header.writeUInt16LE(16, 34);
header.write('data', 36);
header.writeUInt32LE(pcm.length, 40);
fs.mkdirSync(path.dirname(out), { recursive: true });
fs.writeFileSync(out, Buffer.concat([header, pcm]));
console.log(`${out} ${(pcm.length / rate / 4).toFixed(1)} s`);
