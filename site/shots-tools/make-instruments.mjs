// Media for the instrument screenshots (capture-instruments.ps1), made only from files in the repository:
//   Лунная радуга (2026).mp4   the app's own moonbow frame (res/images/subtitle-frame.jpg) as a still film
//   Moonbow.flac               the site's demo track (tools/demo-track.mjs), the moonbow frame as cover
//   Дом у моря S01.torrent     an invented season: made-up episodes, a tracker that does not exist
//   node tools/demo-track.mjs && node tools/shots/make-instruments.mjs
import { spawnSync } from 'node:child_process';
import crypto from 'node:crypto';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';

const root = path.join(os.tmpdir(), 'moonbow-site');
const out = path.join(root, 'instruments');
const frame = path.resolve('../res/images/subtitle-frame.jpg');
const wav = path.join(root, 'demo-track.wav');
fs.mkdirSync(out, { recursive: true });

function ff(args, what) {
  const r = spawnSync('ffmpeg', ['-hide_banner', '-loglevel', 'error', '-y', ...args], { windowsHide: true, encoding: 'utf8' });
  if (r.status !== 0) throw new Error(`ffmpeg failed (${what}):\n${r.stderr}`);
}

// The frame is a full-range JPEG; the film is tagged and converted as limited-range BT.709, as films are.
ff(['-loop', '1', '-framerate', '24', '-i', frame, '-t', '600',
  '-vf', 'scale=1280:720:in_range=full:out_range=limited:out_color_matrix=bt709,format=yuv420p',
  '-c:v', 'libx264', '-preset', 'veryfast', '-tune', 'stillimage', '-crf', '14', '-g', '240',
  '-color_range', 'tv', '-colorspace', 'bt709', '-color_primaries', 'bt709', '-color_trc', 'bt709',
  path.join(out, 'Лунная радуга (2026).mp4')], 'film');

const cover = path.join(out, 'cover.jpg');
ff(['-i', frame, '-vf', 'crop=719:719:561:0,scale=1000:1000', '-q:v', '3', cover], 'cover');
ff(['-stream_loop', '8', '-i', wav, '-i', cover, '-map', '0:a', '-map', '1:v', '-c:a', 'flac', '-c:v', 'copy',
  '-disposition:v', 'attached_pic', '-metadata', 'title=Moonbow', '-metadata', 'artist=Lunar Drift',
  '-metadata', 'album=Glass Hours', '-metadata', 'date=2026', path.join(out, 'Moonbow.flac')], 'track');

// A .torrent whose pieces nobody has: the app lists it and shows its page without going online.
const bencode = (v) => {
  if (typeof v === 'number') return Buffer.from(`i${v}e`);
  if (typeof v === 'string') v = Buffer.from(v, 'utf8');
  if (Buffer.isBuffer(v)) return Buffer.concat([Buffer.from(`${v.length}:`), v]);
  if (Array.isArray(v)) return Buffer.concat([Buffer.from('l'), ...v.map(bencode), Buffer.from('e')]);
  const keys = Object.keys(v).sort((a, b) => Buffer.compare(Buffer.from(a), Buffer.from(b)));
  return Buffer.concat([Buffer.from('d'), ...keys.flatMap((k) => [bencode(k), bencode(v[k])]), Buffer.from('e')]);
};
const piece = 4 * 1024 * 1024;
const episodes = ['Маяк', 'Шторм', 'Пирс', 'Звездопад', 'Прибой', 'Полярная ночь'];
const files = episodes.map((name, i) => ({
  length: 1_900_000_000 + ((i * 73_000_007) % 410_000_000),
  path: [`Дом у моря S01E0${i + 1} ${name} 1080p.mkv`],
}));
const total = files.reduce((a, f) => a + f.length, 0);
const pieces = Buffer.concat(Array.from({ length: Math.ceil(total / piece) }, (_, i) => crypto.createHash('sha1').update(`demo-${i}`).digest()));
fs.writeFileSync(path.join(out, 'Дом у моря S01.torrent'), bencode({
  announce: 'udp://tracker.invalid:6969/announce',
  info: { name: 'Дом у моря S01 1080p', 'piece length': piece, files, pieces },
}));
console.log(`instruments in ${out}`);
