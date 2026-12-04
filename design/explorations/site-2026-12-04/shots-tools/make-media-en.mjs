// Demo library for the site's screenshots: films, a series and albums made from placeholder photos
// (Unsplash via Lorem Picsum, see credits.json) and synthesized audio. Nothing here is real media.
//   node tools/shots/make-media.mjs [--photos <dir>] [--out <dir>]
// Defaults: photos in %TEMP%\moonbow-site\photos (photos.mjs get ...), media in %TEMP%\moonbow-site\media.
// Needs ffmpeg on PATH. Every ffmpeg runs with windowsHide: no console window flashes.
import { spawnSync } from 'node:child_process';
import fs from 'node:fs';
import path from 'node:path';
import os from 'node:os';

const args = process.argv.slice(2);
const opt = (k, d) => { const i = args.indexOf(`--${k}`); return i > -1 ? args[i + 1] : d; };
const root = path.join(os.tmpdir(), 'moonbow-site');
const photos = opt('photos', path.join(root, 'photos'));
const out = opt('out', path.join(root, 'media-en'));
const tmp = path.join(root, 'work-en');
fs.mkdirSync(tmp, { recursive: true });

function ff(argv, what) {
  const r = spawnSync('ffmpeg', ['-hide_banner', '-loglevel', 'error', '-y', ...argv], { windowsHide: true, encoding: 'utf8' });
  if (r.status !== 0) throw new Error(`ffmpeg failed (${what}):\n${r.stderr}`);
}
const photo = (id) => path.join(photos, `${id}.jpg`);
const hms = (s) => [Math.floor(s / 3600), Math.floor(s / 60) % 60, s % 60].map((n) => String(n).padStart(2, '0')).join(':');
const exists = (f) => fs.existsSync(f) && fs.statSync(f).size > 0;

// ---- Films: one still each, 1 frame/s, no audio (library cards and the series page only need a frame).
const films = [
  { title: 'The Last Tram', year: 2019, photo: 351, sec: 6482 },
  { title: 'Depth of Field', year: 2021, photo: 223, sec: 5560 },
  { title: 'Short Days', year: 2017, photo: 559, sec: 5822 },
  { title: 'High Water', year: 2022, photo: 1035, sec: 7311 },
  { title: 'Polar Night', year: 2020, photo: 1022, sec: 6105 },
  { title: 'Fog over the Rails', year: 2018, photo: 227, sec: 5398 },
  { title: 'The City Never Sleeps', year: 2023, photo: 579, sec: 6890 },
];
function still(img, sec, file) {
  if (exists(file)) return;
  ff(['-loop', '1', '-framerate', '1', '-i', img, '-t', String(sec), '-vf', 'scale=1920:1080,format=yuv420p', '-r', '1',
    '-c:v', 'libx264', '-preset', 'ultrafast', '-tune', 'stillimage', '-crf', '30', '-g', '600', '-movflags', '+faststart', file], file);
}
const filmDir = path.join(out, 'Videos', 'Movies');
fs.mkdirSync(filmDir, { recursive: true });
for (const f of films) still(photo(f.photo), f.sec, path.join(filmDir, `${f.title} (${f.year}).mp4`));

// ---- Series. "House by the Sea" S01E04 is the hero file: 24 fps, five scenes, chapters, two audio tracks,
// Russian and English subtitles. The other episodes are stills like the films.
const series = [
  { name: 'House by the Sea', season: 1, eps: [870, 1100, 896, 0, 385, 266], sec: [2771, 2650, 2904, 2770, 2588, 3012] },
  { name: 'North Wind', season: 2, eps: [901, 412, 961], sec: [2340, 2512, 2398] },
];
for (const s of series) {
  const dir = path.join(out, 'Videos', 'Series', s.name);
  fs.mkdirSync(dir, { recursive: true });
  s.eps.forEach((id, i) => {
    if (!id) return;
    const ep = `S${String(s.season).padStart(2, '0')}E${String(i + 1).padStart(2, '0')}`;
    still(photo(id), s.sec[i], path.join(dir, `${s.name} ${ep}.mp4`));
  });
}

const hero = path.join(out, 'Videos', 'Series', 'House by the Sea', 'House by the Sea S01E04.mp4');
if (!exists(hero)) {
  const scenes = [ // [photo, seconds]: the seek preview shows another scene than the playing one
    [870, 600], [1019, 540], [499, 560], [537, 520], [845, 550],
  ];
  const total = scenes.reduce((a, [, s]) => a + s, 0); // 2770 s = 46:10
  // Each scene is one 10-second piece encoded once and repeated by the concat demuxer (no re-encode):
  // a 46-minute 24 fps file in seconds instead of minutes.
  const parts = scenes.flatMap(([id, sec], i) => {
    const f = path.join(tmp, `scene${i}.mp4`);
    ff(['-loop', '1', '-framerate', '24', '-i', photo(id), '-t', '10', '-vf', 'scale=1920:1080,format=yuv420p',
      '-c:v', 'libx264', '-preset', 'veryfast', '-tune', 'stillimage', '-crf', '22', '-g', '240', f], `scene ${i}`);
    return Array(sec / 10).fill(f);
  });
  const list = path.join(tmp, 'scenes.txt');
  fs.writeFileSync(list, parts.map((p) => `file '${p.replace(/\\/g, '/')}'`).join('\n'));
  // Chapters (ffmetadata), in milliseconds.
  const names = ['Lighthouse', 'Storm', 'Pier', 'Starfall', 'Surf'];
  let t = 0;
  const meta = [';FFMETADATA1', 'title=House by the Sea · Lighthouse', 'show=House by the Sea', 'episode_id=S01E04', ''];
  scenes.forEach(([, sec], i) => { meta.push('[CHAPTER]', 'TIMEBASE=1/1000', `START=${t * 1000}`, `END=${(t + sec) * 1000}`, `title=${names[i]}`, ''); t += sec; });
  const metaFile = path.join(tmp, 'chapters.txt');
  fs.writeFileSync(metaFile, meta.join('\n'));
  // Subtitles: a line every ~6 s for the whole episode, so any captured moment has one.
  const ru = ['Свет на маяке зажигают в шесть.', 'Ты опять не спал?', 'Шторм обещали к ночи.', 'Смотри, вода уходит.',
    'Отец говорил, что лодки помнят дорогу.', 'Завтра будет тихо.', 'Я досмотрю и приду.', 'Слышишь? Ветер стих.'];
  const en = ['They light the lighthouse at six.', 'You didn\'t sleep again?', 'The storm is due tonight.', 'Look, the tide is going out.',
    'Father said boats remember the way.', 'Tomorrow will be quiet.', 'I\'ll finish this and come.', 'Hear that? The wind has dropped.'];
  const srt = (lines) => {
    const rows = [];
    const ts = (s) => `${hms(Math.floor(s))},${String(Math.round((s % 1) * 1000)).padStart(3, '0')}`;
    for (let i = 0, s = 2; s < total - 4; i++, s += 6) rows.push(`${i + 1}\n${ts(s)} --> ${ts(s + 4.2)}\n${lines[i % lines.length]}\n`);
    return rows.join('\n');
  };
  const subRu = path.join(tmp, 'ru.srt');
  const subEn = path.join(tmp, 'en.srt');
  fs.writeFileSync(subRu, srt(ru));
  fs.writeFileSync(subEn, srt(en));
  // Two quiet audio tracks: sea-like brown noise, different levels.
  ff(['-f', 'concat', '-safe', '0', '-i', list, '-i', metaFile,
    '-f', 'lavfi', '-t', String(total), '-i', 'anoisesrc=color=brown:amplitude=0.08:sample_rate=48000',
    '-f', 'lavfi', '-t', String(total), '-i', 'anoisesrc=color=pink:amplitude=0.03:sample_rate=48000',
    '-i', subRu, '-i', subEn,
    '-map', '0:v', '-map', '2:a', '-map', '3:a', '-map', '5:s', '-map', '4:s', '-map_metadata', '1', '-map_chapters', '1',
    '-c:v', 'copy', '-c:a', 'aac', '-b:a', '48k', '-ac', '2', '-c:s', 'mov_text',
    '-metadata:s:a:0', 'language=rus', '-metadata:s:a:0', 'title=Русский',
    '-metadata:s:a:1', 'language=eng', '-metadata:s:a:1', 'title=English',
    '-metadata:s:s:0', 'language=eng', '-metadata:s:s:0', 'title=English',
    '-metadata:s:s:1', 'language=rus', '-metadata:s:s:1', 'title=Русские',
    '-movflags', '+faststart', hero], 'hero');
}

// ---- Music: synthesized songs with dynamics (intro, verses, choruses, bridge, outro) so the
// waveform seek bar and the visualizers have something to draw. Covers are square crops.
const albums = [
  { artist: 'Lunar Drift', album: 'Glass Hours', year: 2024, genre: 'Ambient', photo: 903, root: 196,
    tracks: ['Glass Hours', 'Low Orbit', 'Night Ferry', 'Slow Signal', 'Moonbow', 'Tidal'] },
  { artist: 'Radio Silence', album: 'Night Air', year: 2022, genre: 'Electronic', photo: 992, root: 220,
    tracks: ['Call Sign', 'Static', 'Long Wave', 'Before Dawn'] },
  { artist: 'Mira Sol', album: 'Canyon', year: 2023, genre: 'Indie', photo: 564, root: 247,
    tracks: ['Warm Stone', 'Echo', 'Sand', 'South Wind', 'Canyon'] },
  { artist: 'Glass Coast', album: 'Low Tide', year: 2021, genre: 'Dream pop', photo: 1002, root: 174,
    tracks: ['Low Tide', 'Saltwater', 'Harbour Lights', 'Undertow'] },
  { artist: 'Northern Light', album: 'Aurora', year: 2020, genre: 'Post-rock', photo: 974, root: 165,
    tracks: ['Aurora', 'Cold Front', 'White Nights'] },
  { artist: 'Surf Line', album: 'Purple', year: 2025, genre: 'Synth-pop', photo: 888, root: 233,
    tracks: ['Purple', 'Planes', 'Above the Clouds', 'Landing'] },
  { artist: 'Quiet Hour', album: 'Lilac', year: 2019, genre: 'Lo-fi', photo: 950, root: 185,
    tracks: ['Lilac', 'Bridge', 'Evening'] },
  { artist: 'The Bridge', album: 'Red Span', year: 2024, genre: 'Rock', photo: 503, root: 147,
    tracks: ['Red Span', 'Cables', 'Bay Wind'] },
];
function song(file, rootHz, sec, seed) {
  if (exists(file)) return;
  // Chord tones (major/minor triad on the root), a pulse at a per-song tempo, a section envelope.
  const minor = seed % 2 === 1;
  const f = [rootHz, rootHz * (minor ? 1.1892 : 1.2599), rootHz * 1.4983, rootHz * 2];
  const bpm = 84 + (seed * 13) % 48;
  const beat = 60 / bpm;
  const L = sec;
  // Sections: intro, verse, chorus, verse, chorus, bridge, chorus, outro.
  const env = `(0.18+0.22*gte(t,${(L * 0.08).toFixed(1)})+0.3*gte(t,${(L * 0.25).toFixed(1)})*lt(t,${(L * 0.38).toFixed(1)})` +
    `+0.3*gte(t,${(L * 0.52).toFixed(1)})*lt(t,${(L * 0.64).toFixed(1)})-0.25*gte(t,${(L * 0.64).toFixed(1)})*lt(t,${(L * 0.74).toFixed(1)})` +
    `+0.35*gte(t,${(L * 0.74).toFixed(1)})*lt(t,${(L * 0.9).toFixed(1)}))*min(1,(${L}-t)/6)*min(1,t/2)`;
  const pulse = `(0.55+0.45*exp(-mod(t,${beat.toFixed(4)})*7))`;
  const tones = f.map((hz, i) => `${(0.32 / (i + 1)).toFixed(3)}*sin(2*PI*${hz.toFixed(2)}*t+${i}*sin(2*PI*0.2*t))`).join('+');
  const hat = `0.07*gte(mod(t,${(beat / 2).toFixed(4)}),${(beat / 2 - 0.03).toFixed(4)})*(random(0)-0.5)`;
  const kick = `0.5*exp(-mod(t,${beat.toFixed(4)})*22)*sin(2*PI*55*t)`;
  const expr = `${env}*(${pulse}*(${tones})+${kick}+${hat})`;
  const wav = path.join(tmp, `song${seed}.wav`);
  ff(['-f', 'lavfi', '-i', `aevalsrc='${expr}':s=22050:d=${sec}`, '-af', 'volume=1.4,alimiter=limit=0.95', wav], `song ${seed}`);
  return wav;
}
let seed = 0;
for (const a of albums) {
  const dir = path.join(out, 'Music', a.artist, a.album);
  fs.mkdirSync(dir, { recursive: true });
  const cover = path.join(dir, 'cover.jpg');
  if (!exists(cover)) ff(['-i', photo(a.photo), '-vf', 'crop=ih:ih,scale=1000:1000', '-q:v', '3', cover], `cover ${a.album}`);
  a.tracks.forEach((title, i) => {
    seed++;
    const sec = 168 + ((seed * 37) % 110);
    const file = path.join(dir, `${String(i + 1).padStart(2, '0')} ${title}.mp3`);
    if (exists(file)) return;
    const wav = song(file, a.root * (1 + (i % 3) * 0.125), sec, seed);
    ff(['-i', wav, '-i', cover, '-map', '0:a', '-map', '1:v', '-c:a', 'libmp3lame', '-b:a', '128k', '-ac', '2', '-ar', '44100', '-c:v', 'mjpeg',
      '-disposition:v', 'attached_pic', '-id3v2_version', '3',
      '-metadata', `title=${title}`, '-metadata', `artist=${a.artist}`, '-metadata', `album_artist=${a.artist}`,
      '-metadata', `album=${a.album}`, '-metadata', `track=${i + 1}/${a.tracks.length}`, '-metadata', `date=${a.year}`,
      '-metadata', `genre=${a.genre}`, file], `mp3 ${title}`);
    fs.rmSync(wav, { force: true });
  });
}

// Synced lyrics for "Glass Hours": the music screen shows them next to the cover.
const lrc = path.join(out, 'Music', 'Lunar Drift', 'Glass Hours', '01 Glass Hours.lrc');
const lines = [
  [4, 'The window light goes out at one o\'clock'], [11, 'The city\'s quieter than I first thought'],
  [18, 'I\'m holding hours made of glass'], [25, 'The sand inside them shows no line at all'],
  [33, 'A pale arc over the black water'], [40, 'Wait long enough and it will turn to colour'],
  [47, 'A pale arc and nothing more'], [54, 'Just you and the quiet of the shore'],
  [63, 'The night goes round just like a record'], [70, 'You\'re silent, and that\'s half the answer'],
  [77, 'I\'m counting frames and not the days'], [84, 'Eight frames, and the harbour lights ablaze'],
  [93, 'A pale arc over the black water'], [100, 'Wait long enough and it will turn to colour'],
  [107, 'A pale arc and nothing more'], [114, 'Just you and the quiet of the shore'],
  [124, 'Glass hours'], [131, 'Glass hours'], [140, ''],
];
const mmss = (s) => `${String(Math.floor(s / 60)).padStart(2, '0')}:${String(s % 60).padStart(2, '0')}.00`;
fs.writeFileSync(lrc, ['[ar:Lunar Drift]', '[al:Glass Hours]', '[ti:Glass Hours]', ...lines.map(([s, l]) => `[${mmss(s)}]${l}`)].join('\n'), 'utf8');

console.log(`media in ${out}`);
