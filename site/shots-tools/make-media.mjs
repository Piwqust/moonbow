// The demo library behind the screenshots of the site and the READMEs: films, two series and albums with made-up
// titles over real photos, NASA and NOAA footage and old prints (stills.json says whose), and synthesized songs.
//   python site/shots-tools/fetch-stills.py                  the pictures and clips, once
//   node site/shots-tools/make-media.mjs [--lang ru|en]      %TEMP%\moonbow-site2\media-<lang>
// shots.json beside the media tells the capture scripts which files to open. Needs ffmpeg on PATH. Every ffmpeg runs
// with windowsHide: no console window flashes.
import { spawnSync } from 'node:child_process';
import crypto from 'node:crypto';
import fs from 'node:fs';
import os from 'node:os';
import path from 'node:path';

const args = process.argv.slice(2);
const lang = args.includes('--lang') ? args[args.indexOf('--lang') + 1] : 'ru';
const tr = (ru, en) => (lang === 'ru' ? ru : en);
const root = path.join(os.tmpdir(), 'moonbow-site2');
const stills = path.join(root, 'stills');
const out = path.join(root, `media-${lang}`);
const inst = path.join(root, `instruments-${lang}`, tr('Материал', 'Footage'));
const tmp = path.join(root, 'work');  // what both languages share is made once
for (const d of [out, inst, tmp]) fs.mkdirSync(d, { recursive: true });

function ff(argv, what) {
  const r = spawnSync('ffmpeg', ['-hide_banner', '-loglevel', 'error', '-y', ...argv], { windowsHide: true, encoding: 'utf8' });
  if (r.status !== 0) throw new Error(`ffmpeg failed (${what}):\n${r.stderr}`);
}
const still = (id) => path.join(stills, fs.readdirSync(stills).find((f) => path.parse(f).name === id));
const isClip = (file) => /\.(webm|mp4|ogv)$/.test(file);
const exists = (f) => fs.existsSync(f) && fs.statSync(f).size > 0;
const hms = (s) => [Math.floor(s / 3600), Math.floor(s / 60) % 60, s % 60].map((n) => String(n).padStart(2, '0')).join(':');
// 16:9 out of any picture; `up` is the part of the cut that comes off the top (photos keep their subject there).
// Without the photo's ICC profile: ffmpeg would write it into the film, and films have none.
const wide = (up = 0.5) => `sidedata=delete,scale=1920:1080:force_original_aspect_ratio=increase,crop=1920:1080:(iw-1920)/2:(ih-1080)*${up}`;

// ---- Films and episodes: one still each, 1 frame/s, no sound (cards and the series page only need a frame).
function film(id, sec, file, up) {
  const made = path.join(tmp, `${id}-${sec}.mp4`);
  if (!exists(made)) {
    const src = still(id);
    ff([...(isClip(src) ? ['-ss', id === 'jelly' ? '26' : '6'] : []), '-i', src, '-vf', `select=eq(n\\,0),${wide(up)},format=yuv420p,loop=-1:1,setpts=N/TB`, '-t', String(sec), '-r', '1', '-an',
      '-c:v', 'libx264', '-preset', 'ultrafast', '-tune', 'stillimage', '-crf', '24', '-g', '600', '-movflags', '+faststart', made], file);
  }
  fs.mkdirSync(path.dirname(file), { recursive: true });
  fs.copyFileSync(made, file);
  return file;
}
const films = path.join(out, tr('Видео', 'Videos'), tr('Фильмы', 'Movies'));
const shows = path.join(out, tr('Видео', 'Videos'), tr('Сериалы', 'Series'));
const card = (ru, en, year, id, sec, up) => film(id, sec, path.join(films, `${tr(ru, en)} (${year}).mp4`), up);
const moonbow = card('Лунная радуга', 'Moonbow', 2025, 'moonbow', 5560, 0.15);
const rabbit = card('Кролик и книги', 'The Rabbit and the Books', 2023, 'buller', 6105);
card('Рыжая', 'The Red One', 2024, 'panda', 5822, 0.3);
card('Озеро капибар', 'Capybara Lake', 2021, 'capybara', 5398);
card('Манул не в духе', 'A Cat in a Bad Mood', 2020, 'manul2', 6482, 0.35);
card('Река и свет', 'River and Light', 2022, 'river', 6890);
card('Китоглав', 'The Shoebill', 2019, 'shoebill2', 5210, 0.4);

const odd = tr('Странные звери', 'Odd Creatures');
const deep = tr('Глубина', 'The Deep');
const episode = (show, s, e, name) => path.join(shows, show, `${show} S0${s}E0${e} ${name}.mp4`);
const beasts = tr(['Манул', 'Китоглав', 'Долгопят', 'Фенек', 'Кролик', 'Красная панда'], ['Manul', 'Shoebill', 'Tarsier', 'Fennec', 'Rabbit', 'Red Panda']);
const jellies = tr(['Светящаяся', 'Пятнистая', 'Крапива'], ['The Glowing One', 'The Spotted One', 'The Nettle']);
[['manul', 2771, 0.35], ['shoebill', 2650, 0.5], ['tarsier', 2904, 0.4], ['fennec', 2770, 0.6], ['rabbit2', 2588, 0.5], ['panda2', 3012, 0.3]]
  .forEach(([id, sec, up], i) => film(id, sec, episode(odd, 1, i + 1, beasts[i]), up));
[['jelly', 2340], ['spotted', 2512], ['nettle', 2398]].forEach(([id, sec], i) => film(id, sec, episode(deep, 2, i + 1, jellies[i])));

// ---- The hero film: 24 fps, five scenes, chapters, two audio tracks, Russian and English subtitles. The seek preview
// shows another scene than the playing one; the scene in the middle is real moving footage.
const hero = path.join(films, `${tr('Ночь над Аляской', 'Night over Alaska')} (2026).mp4`);
if (!exists(hero)) {
  const scenes = [
    ['tent', 560, tr('Полночь', 'Midnight'), 0.5], ['cabin', 550, tr('Домик', 'The cabin'), 0.85], ['timelapse', 550, tr('Сияние', 'The lights'), 0.6],
    ['purple', 560, tr('Красный край', 'The red edge'), 0.8], ['moonbow', 550, tr('Лунная радуга', 'Moonbow'), 0.15],
  ];
  const total = scenes.reduce((a, s) => a + s[1], 0);  // 2770 s = 46:10
  // Each scene is one 10-second piece encoded once and repeated by the concat demuxer (no re-encode).
  const parts = scenes.flatMap(([id, sec, , up], i) => {
    const f = path.join(tmp, `scene${i}.mp4`);
    const src = still(id);
    // The time-lapse at its brightest, four times slower, without the black bars beside its 3:2 picture.
    const clip = isClip(src);
    if (!exists(f)) ff([...(clip ? ['-ss', '2'] : ['-loop', '1', '-framerate', '24']), '-i', src, '-t', '10', '-vf', `${clip ? 'setpts=4*(PTS-STARTPTS),crop=ih*3/2:ih,' : ''}${wide(up)},fps=24,format=yuv420p`,
      '-an', '-c:v', 'libx264', '-preset', 'veryfast', '-crf', '18', '-g', '240', '-color_range', 'tv', '-colorspace', 'bt709', '-color_primaries', 'bt709',
      '-color_trc', 'bt709', f], `scene ${i}`);
    return Array(sec / 10).fill(f);
  });
  const list = path.join(tmp, 'scenes.txt');
  fs.writeFileSync(list, parts.map((p) => `file '${p.replace(/\\/g, '/')}'`).join('\n'));
  let t = 0;
  const meta = [';FFMETADATA1', ''];
  for (const [, sec, name] of scenes) { meta.push('[CHAPTER]', 'TIMEBASE=1/1000', `START=${t * 1000}`, `END=${(t + sec) * 1000}`, `title=${name}`, ''); t += sec; }
  const metaFile = path.join(tmp, 'chapters.txt');
  fs.writeFileSync(metaFile, meta.join('\n'));
  // A line every 6 s for the whole film, so any captured moment has one (30 % falls on line 3, 90 % on line 8).
  const say = {
    ru: ['Тише. Оно потрескивает.', 'Дверь не закрывай, пусть печка тоже посмотрит.', 'Зелёный цвет даёт кислород.', 'Красный тоже, только выше.',
      'Чайник успеет остыть три раза.', 'Облака обещали к утру.', 'Так может длиться всю ночь.', 'Радуга, только ночью.'],
    en: ['Hush. It crackles.', 'Leave the door open, let the stove watch too.', 'The green comes from oxygen.', 'So does the red, only higher up.',
      'The kettle will go cold three times.', 'They promised clouds by morning.', 'It can go on like this all night.', 'A rainbow, at night.'],
  };
  const srt = (lines) => {
    const rows = [];
    const ts = (s) => `${hms(Math.floor(s))},${String(Math.round((s % 1) * 1000)).padStart(3, '0')}`;
    for (let i = 0, s = 2; s < total - 4; i++, s += 6) rows.push(`${i + 1}\n${ts(s)} --> ${ts(s + 4.2)}\n${lines[i % lines.length]}\n`);
    return rows.join('\n');
  };
  const order = lang === 'ru' ? ['ru', 'en'] : ['en', 'ru'];  // the interface's own language first
  const iso = { ru: 'rus', en: 'eng' }, sub = { ru: 'Русские', en: 'English' }, voice = { ru: 'Русский', en: 'English' };
  for (const l of order) fs.writeFileSync(path.join(tmp, `${l}.srt`), srt(say[l]));
  ff(['-f', 'concat', '-safe', '0', '-i', list, '-i', metaFile,
    '-f', 'lavfi', '-t', String(total), '-i', 'anoisesrc=color=brown:amplitude=0.08:sample_rate=48000',
    '-f', 'lavfi', '-t', String(total), '-i', 'anoisesrc=color=pink:amplitude=0.03:sample_rate=48000',
    ...order.flatMap((l) => ['-i', path.join(tmp, `${l}.srt`)]),
    '-map', '0:v', '-map', '2:a', '-map', '3:a', '-map', '4:s', '-map', '5:s', '-map_metadata', '1', '-map_chapters', '1',
    '-c:v', 'copy', '-c:a', 'aac', '-b:a', '48k', '-ac', '2', '-c:s', 'mov_text',
    ...order.flatMap((l, i) => [`-metadata:s:a:${i}`, `language=${iso[l]}`, `-metadata:s:a:${i}`, `title=${voice[l]}`,
      `-metadata:s:s:${i}`, `language=${iso[l]}`, `-metadata:s:s:${i}`, `title=${sub[l]}`]),
    '-movflags', '+faststart', hero], 'hero');
}

// ---- Music: synthesized songs with dynamics (intro, verses, choruses, bridge, outro) so the waveform seek bar and the
// visualizers have something to draw. `box` is the square cut of the cover: left, top, side, in widths of the picture.
const albums = [
  { artist: 'Lunar Drift', album: ['Белая дуга', 'White Arc'], year: 2024, genre: ['Эмбиент', 'Ambient'], cover: 'friedrich', box: [0.17, 0.02, 0.66], root: 196,
    tracks: [['Белая дуга', 'White Arc'], ['Низкая орбита', 'Low Orbit'], ['Ночной паром', 'Night Ferry'], ['Медленный сигнал', 'Slow Signal'], ['Полнолуние', 'Full Moon'], ['Прилив', 'Tidal']] },
  { artist: ['Лунный зоопарк', 'Moonlight Zoo'], album: ['Два кролика', 'Two Rabbits'], year: 2025, genre: ['Инди', 'Indie'], cover: 'k_rabbits', box: [0.12, 0.28, 0.78], root: 233,
    tracks: [['Два кролика', 'Two Rabbits'], ['Гусь вверх ногами', 'Goose Upside Down'], ['Вальс обезьяны', 'Monkey Waltz'], ['Дуэт уток', 'Duck Duet']] },
  { artist: ['Тишина в эфире', 'Radio Silence'], album: ['Ночные вороны', 'Night Crows'], year: 2022, genre: ['Электроника', 'Electronic'], cover: 'k_crows', box: [0.41, 0.125, 0.385], root: 220,
    tracks: [['Позывной', 'Call Sign'], ['Помехи', 'Static'], ['Длинная волна', 'Long Wave'], ['До рассвета', 'Before Dawn']] },
  { artist: ['Северный свет', 'Northern Light'], album: ['Красный край', 'The Red Edge'], year: 2020, genre: ['Пост-рок', 'Post-rock'], cover: 'purple', box: [0.02, 0.02, 0.62], root: 165,
    tracks: [['Красный край', 'The Red Edge'], ['Холодный фронт', 'Cold Front'], ['Белые ночи', 'White Nights']] },
  { artist: ['Мира Сол', 'Mira Sol'], album: ['Зимородок', 'Kingfisher'], year: 2023, genre: ['Фолк', 'Folk'], cover: 'k_king', box: [0.21, 0.28, 0.607], root: 247,
    tracks: [['Первый снег', 'First Snow'], ['Зимородок', 'Kingfisher'], ['Под мостом', 'Under the Bridge'], ['Оттепель', 'Thaw']] },
  { artist: ['Полоса прибоя', 'Surf Line'], album: ['Десять тысяч медуз', 'Ten Thousand Jellyfish'], year: 2025, genre: ['Синти-поп', 'Synth-pop'], cover: 'spotted', box: [0.2, 0, 0.56], root: 174,
    tracks: [['Десять тысяч медуз', 'Ten Thousand Jellyfish'], ['Солёная вода', 'Saltwater'], ['Огни гавани', 'Harbour Lights']] },
  { artist: ['Тихий час', 'Quiet Hour'], album: ['Утиный дуэт', 'Duck Duet'], year: 2019, genre: ['Лоу-фай', 'Lo-fi'], cover: 'k_ducks', box: [0.31, 0.045, 0.46], root: 185,
    tracks: [['Утиный дуэт', 'Duck Duet'], ['Мост', 'Bridge'], ['Вечер', 'Evening']] },
  { artist: ['Мост', 'The Bridge'], album: ['Гусь над водой', 'Goose over Water'], year: 2021, genre: ['Рок', 'Rock'], cover: 'k_goose', box: [0.24, 0.05, 0.47], root: 147,
    tracks: [['Гусь над водой', 'Goose over Water'], ['Тросы', 'Cables'], ['Ветер с залива', 'Bay Wind']] },
];
const pick = (v) => (Array.isArray(v) ? tr(...v) : v);
function song(rootHz, sec, seed) {
  // Chord tones (major/minor triad on the root), a pulse at a per-song tempo, a section envelope.
  const f = [rootHz, rootHz * (seed % 2 === 1 ? 1.1892 : 1.2599), rootHz * 1.4983, rootHz * 2];
  const beat = 60 / (84 + (seed * 13) % 48);
  const at = (k) => (sec * k).toFixed(1);
  const env = `(0.18+0.22*gte(t,${at(0.08)})+0.3*gte(t,${at(0.25)})*lt(t,${at(0.38)})` +
    `+0.3*gte(t,${at(0.52)})*lt(t,${at(0.64)})-0.25*gte(t,${at(0.64)})*lt(t,${at(0.74)})` +
    `+0.35*gte(t,${at(0.74)})*lt(t,${at(0.9)}))*min(1,(${sec}-t)/6)*min(1,t/2)`;
  const pulse = `(0.55+0.45*exp(-mod(t,${beat.toFixed(4)})*7))`;
  const tones = f.map((hz, i) => `${(0.32 / (i + 1)).toFixed(3)}*sin(2*PI*${hz.toFixed(2)}*t+${i}*sin(2*PI*0.2*t))`).join('+');
  const hat = `0.07*gte(mod(t,${(beat / 2).toFixed(4)}),${(beat / 2 - 0.03).toFixed(4)})*(random(0)-0.5)`;
  const kick = `0.5*exp(-mod(t,${beat.toFixed(4)})*22)*sin(2*PI*55*t)`;
  const wav = path.join(tmp, `song${seed}.wav`);
  if (!exists(wav)) ff(['-f', 'lavfi', '-i', `aevalsrc='${env}*(${pulse}*(${tones})+${kick}+${hat})':s=22050:d=${sec}`, '-af', 'volume=1.4,alimiter=limit=0.95', wav], `song ${seed}`);
  return wav;
}
let seed = 0;
let track = '';
for (const a of albums) {
  const artist = pick(a.artist), album = pick(a.album);
  const dir = path.join(out, tr('Музыка', 'Music'), artist, album);
  fs.mkdirSync(dir, { recursive: true });
  const cover = path.join(dir, 'cover.jpg');
  const [l, t, s] = a.box;
  if (!exists(cover)) ff([...(isClip(still(a.cover)) ? ['-ss', '6'] : []), '-i', still(a.cover), '-vf', `crop=iw*${s}:iw*${s}:iw*${l}:iw*${t},scale=1000:1000`, '-frames:v', '1', '-q:v', '3', cover], `cover ${album}`);
  a.tracks.forEach((names, i) => {
    seed++;
    const title = pick(names);
    const file = path.join(dir, `${String(i + 1).padStart(2, '0')} ${title}.mp3`);
    track ||= file;
    if (exists(file)) return;
    const wav = song(a.root * (1 + (i % 3) * 0.125), 168 + ((seed * 37) % 110), seed);
    ff(['-i', wav, '-i', cover, '-map', '0:a', '-map', '1:v', '-c:a', 'libmp3lame', '-b:a', '128k', '-ac', '2', '-ar', '44100', '-c:v', 'mjpeg',
      '-disposition:v', 'attached_pic', '-id3v2_version', '3',
      '-metadata', `title=${title}`, '-metadata', `artist=${artist}`, '-metadata', `album_artist=${artist}`,
      '-metadata', `album=${album}`, '-metadata', `track=${i + 1}/${a.tracks.length}`, '-metadata', `date=${a.year}`,
      '-metadata', `genre=${pick(a.genre)}`, file], `mp3 ${title}`);
  });
}
// Synced lyrics of the first song: the music screen shows them next to the cover.
const lyrics = [
  [4, 'Свет в окне напротив гаснет ровно в час', 'The window light goes out at one o\'clock'], [11, 'Город тише, чем казалось в первый раз', 'The city\'s quieter than I first thought'],
  [18, 'Я иду туда, где фонарей уж нет', 'I walk to where the street lamps end'], [25, 'Где луна и дождь рисуют белый след', 'Where moon and rain have drawn a bend'],
  [33, 'Белая дуга над чёрною водой', 'A pale arc over the black water'], [40, 'Если долго ждать, она станет цветной', 'Wait long enough and it will turn to colour'],
  [47, 'Белая дуга, и больше ничего', 'A pale arc and nothing more'], [54, 'Только ты и тихий шум у берегов', 'Just you and the quiet of the shore'],
  [63, 'Ночь идёт по кругу, как пластинка', 'The night goes round just like a record'], [70, 'Ты молчишь, и это тоже половинка', 'You\'re silent, and that\'s half the answer'],
  [77, 'Я считаю кадры, а не дни', 'I\'m counting frames and not the days'], [84, 'Восемь кадров, и зажглись огни', 'Eight frames, and the harbour lights ablaze'],
  [93, 'Белая дуга над чёрною водой', 'A pale arc over the black water'], [100, 'Если долго ждать, она станет цветной', 'Wait long enough and it will turn to colour'],
  [107, 'Белая дуга, и больше ничего', 'A pale arc and nothing more'], [114, 'Только ты и тихий шум у берегов', 'Just you and the quiet of the shore'],
  [124, 'Белая дуга', 'A pale arc'], [131, 'Белая дуга', 'A pale arc'], [140, '', ''],
];
fs.writeFileSync(track.replace(/\.mp3$/, '.lrc'), ['[ar:Lunar Drift]', `[ti:${tr('Белая дуга', 'White Arc')}]`,
  ...lyrics.map(([s, ru, en]) => `[${hms(s).slice(3)}.00]${tr(ru, en)}`)].join('\n'), 'utf8');

// ---- The instruments: a still film for the scopes (full-range JPEG to limited-range BT.709, as films are), the first
// song as FLAC for the meters (as loud as a released one, and in stereo), and a torrent nobody has: the app lists it and shows its page without going online.
const graded = path.join(inst, `${tr('Домик под сиянием', 'A Cabin under the Lights')} (2026).mp4`);
if (!exists(graded))
  ff(['-loop', '1', '-framerate', '24', '-i', still('cabin'), '-t', '600', '-vf', `${wide(0.85)},scale=in_range=full:out_range=limited:out_color_matrix=bt709,format=yuv420p`,
    '-c:v', 'libx264', '-preset', 'veryfast', '-tune', 'stillimage', '-crf', '14', '-g', '240', '-color_range', 'tv', '-colorspace', 'bt709', '-color_primaries', 'bt709', '-color_trc', 'bt709', graded], 'graded');
const flac = path.join(inst, 'track.flac');
if (!exists(flac)) ff(['-i', track, '-filter_complex', '[0:a]pan=mono|c0=c0,asplit[m][d];[d]adelay=7,volume=0.16[s];[m][s]amerge,pan=stereo|c0=c0+c1|c1=c0-c1,loudnorm=I=-13:TP=-1:LRA=9,aresample=48000[a]',
  '-map', '[a]', '-map', '0:v', '-c:a', 'flac', '-c:v', 'copy', '-disposition:v', 'attached_pic', flac], 'flac');
const bencode = (v) => {
  if (typeof v === 'number') return Buffer.from(`i${v}e`);
  if (typeof v === 'string') v = Buffer.from(v, 'utf8');
  if (Buffer.isBuffer(v)) return Buffer.concat([Buffer.from(`${v.length}:`), v]);
  if (Array.isArray(v)) return Buffer.concat([Buffer.from('l'), ...v.map(bencode), Buffer.from('e')]);
  const keys = Object.keys(v).sort((a, b) => Buffer.compare(Buffer.from(a), Buffer.from(b)));
  return Buffer.concat([Buffer.from('d'), ...keys.flatMap((k) => [bencode(k), bencode(v[k])]), Buffer.from('e')]);
};
const piece = 4 * 1024 * 1024;
const files = beasts
  .map((name, i) => ({ length: 1_900_000_000 + ((i * 73_000_007) % 410_000_000), path: [`${odd} S01E0${i + 1} ${name} 1080p.mkv`] }));
const pieces = Buffer.concat(Array.from({ length: Math.ceil(files.reduce((a, f) => a + f.length, 0) / piece) }, (_, i) => crypto.createHash('sha1').update(`demo-${i}`).digest()));
const torrent = path.join(inst, `${odd} S01.torrent`);
fs.writeFileSync(torrent, bencode({ announce: 'udp://tracker.invalid:6969/announce', info: { name: `${odd} S01 1080p`, 'piece length': piece, files, pieces } }));

// What was watched, oldest first: the home page and the series page show where each stopped.
// Two episodes to the end, the third begun.
const history = [[episode(odd, 1, 1, beasts[0]), 97], [episode(odd, 1, 2, beasts[1]), 97], [rabbit, 20], [moonbow, 60], [episode(deep, 2, 1, jellies[0]), 40],
  [episode(odd, 1, 3, beasts[2]), 30], [hero, 30]];
fs.writeFileSync(path.join(root, `shots-${lang}.json`), JSON.stringify({
  media: out, hero, track, show: odd.toLowerCase(), album: pick(albums[0].album), history: history.map(([file, percent]) => ({ file, percent })), graded, flac, torrent }, null, 1));
console.log(`media in ${out}`);
