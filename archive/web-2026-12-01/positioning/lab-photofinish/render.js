// Photo finish of three players, drawn from their measured start times. render() is a pure function of the
// config: the same config, assets and scale give the same pixels. Nothing here calls Math.random.
// The rules this file keeps: design/explorations/2026-11-28-photofinish-rules.md.
//
// How a lane works: a slit looks at one column of the screen, and time runs left to right. Whatever stands
// still turns into horizontal stripes: first the desktop, then the player's window with an empty picture.
// When the film starts, its frame is pulled through the slit, so colour only begins at the first frame.

// Rule 2: measured times, qa/perf/compare/results-2026-11-21, 1080p H.264, medians. They are not knobs.
export const PLAYERS = {
  moonbow: { name: 'Moonbow', version: '0.2.0', window: 0.070, first: 0.420 },
  vlc: { name: 'VLC', version: '3.0.24', window: 1.094, first: 1.583 },
  mpc: { name: 'MPC-HC', version: '2.8.5', window: 1.518, first: 2.398 },
};
export const ORDERS = { top: ['moonbow', 'vlc', 'mpc'], middle: ['vlc', 'moonbow', 'mpc'] };

// focus: where the frame's subject is, as a fraction of its width.
export const FRAMES = {
  lighthouse: { label: 'Маяк', focus: 0.50 },
  surfer: { label: 'Сёрфер', focus: 0.27 },
  storm: { label: 'Шторм', focus: 0.55 },
  pier: { label: 'Пирс', focus: 0.53 },
  comet: { label: 'Комета', focus: 0.27 },
};

export const DEFAULTS = {
  seed: 1000, mode: 'screen', frame: 'auto', order: 'top', after: 'next',
  span: 3.1, pass: 1.7, lead: 0.43, warp: 0.10, waves: 2.0, field: 0.74,
  density: 0.55, contrast: 0.55, light: 0.45, grain: 6, hairline: 1.0,
};

// Bounds were chosen so no slider can break a rule: stripes never turn flat, the chrome never disappears.
export const KNOBS = [
  { key: 'span', label: 'Сколько секунд на шкале', min: 2.6, max: 4.0, step: 0.05, unit: ' с' },
  { key: 'pass', label: 'Кадр идёт через щель', min: 0.8, max: 3.2, step: 0.05, unit: ' с' },
  { key: 'lead', label: 'Сюжет после первого кадра', min: 0.05, max: 0.8, step: 0.01, unit: ' с' },
  { key: 'warp', label: 'Разная скорость по высоте', min: 0, max: 0.26, step: 0.01 },
  { key: 'waves', label: 'Волн в искажении', min: 0.5, max: 4, step: 0.1 },
  { key: 'field', label: 'Кадр занимает дорожку', min: 0.5, max: 0.9, step: 0.01 },
  { key: 'density', label: 'Густота полос', min: 0.3, max: 1, step: 0.01 },
  { key: 'contrast', label: 'Контраст полос', min: 0.45, max: 1, step: 0.01 },
  { key: 'light', label: 'Яркость до фильма', min: 0.28, max: 0.8, step: 0.01 },
  { key: 'grain', label: 'Зерно плёнки', min: 0, max: 16, step: 1 },
  { key: 'hairline', label: 'Судейская черта', min: 0, max: 4.0, step: 0.001, unit: ' с' },
];

// Layout in design pixels; render() multiplies by scale.
export const W = 1600;
export const H = 900;
export const X0 = 236;
export const X1 = 1560;
export const LANE_Y = [104, 338, 572];
export const LANE_H = 222;
const RULER_BASE = 90;

const SKIN = {
  screen: { bg: '#0B0C10', ink: '#EEF1F6', muted: '#8E939C', tick: '#6A6F79', edge: 'rgba(255,255,255,0.10)', hair: '#FFFFFF', tagInk: '#0B0C10' },
  print: { bg: '#E7E3DA', ink: '#16171B', muted: '#69655C', tick: '#57534B', edge: 'rgba(0,0,0,0.55)', hair: '#0E0F12', tagInk: '#F3F0E8' },
};

export function mulberry32(a) {
  return () => {
    a = (a + 0x6D2B79F5) | 0;
    let t = Math.imul(a ^ (a >>> 15), 1 | a);
    t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };
}

// Smooth 1-D value noise in [-1, 1].
function noise1(rand, size = 512) {
  const v = Array.from({ length: size }, () => rand() * 2 - 1);
  return (x) => {
    const i = Math.floor(x), f = x - i, s = f * f * (3 - 2 * f);
    const a = v[((i % size) + size) % size], b = v[(((i + 1) % size) + size) % size];
    return a + (b - a) * s;
  };
}

export function frameFor(cfg) {
  if (cfg.frame !== 'auto') return cfg.frame;
  const keys = Object.keys(FRAMES);
  return keys[Math.abs(cfg.seed) % keys.length];
}

/** x (design pixels) of a moment in seconds. */
export const timeToX = (cfg, t) => X0 + (t / cfg.span) * (X1 - X0);
export const xToTime = (cfg, x) => ((x - X0) / (X1 - X0)) * cfg.span;

export function stateAt(player, t) {
  if (t >= player.first) return 'фильм идёт';
  if (t >= player.window) return 'окно без фильма';
  return 'окна ещё нет';
}

// One column of the screen, as the slit sees it while nothing moves. The three lanes share it: it is the
// same PC, so the desktop and the window around the picture look the same for every player (rule 7).
function slitProfiles(cfg, rows) {
  const rand = mulberry32(cfg.seed * 7 + 1);
  const octaves = [noise1(rand), noise1(rand), noise1(rand)];
  const freq = (4 + 18 * cfg.density) / rows;
  const base = 14 + 62 * cfg.light;
  const range = 110 * cfg.contrast;
  const desktop = new Float32Array(rows);
  for (let r = 0; r < rows; r++) {
    const n = octaves[0](r * freq) * 0.55 + octaves[1](r * freq * 3.1) * 0.3 + octaves[2](r * freq * 9.7) * 0.15;
    desktop[r] = base + n * range * 0.6;
  }
  const lines = 4 + Math.round(10 * cfg.density);
  for (let i = 0; i < lines; i++) {
    const r = Math.floor(rand() * rows), h = 1 + Math.floor(rand() * 3);
    const d = (rand() < 0.65 ? 1 : -0.7) * (16 + 42 * rand()) * cfg.contrast;
    for (let k = r; k < Math.min(rows, r + h); k++) desktop[k] += d;
  }

  // Window: a margin of desktop, the title bar, the picture, the control bar, a margin of desktop.
  const video = Math.round(rows * cfg.field);
  const rest = rows - video;
  const title = Math.round(rest * 0.30), controls = Math.round(rest * 0.46);
  const margin = Math.floor((rest - title - controls) / 2);
  const winTop = margin, videoTop = winTop + title, videoBottom = videoTop + video, winBottom = videoBottom + controls;

  const chrome = new Float32Array(rows);
  const kind = new Uint8Array(rows); // 0 desktop, 1 window chrome, 2 picture
  for (let r = 0; r < rows; r++) {
    if (r >= videoTop && r < videoBottom) { kind[r] = 2; chrome[r] = 5 + 2 * rand(); continue; }
    if (r < winTop || r >= winBottom) { kind[r] = 0; chrome[r] = desktop[r]; continue; }
    kind[r] = 1;
    if (r < videoTop) {
      const p = (r - winTop) / Math.max(1, title);
      chrome[r] = p > 0.36 && p < 0.66 ? 70 + 55 * rand() : 28 + 2 * rand();
    } else {
      const p = (r - videoBottom) / Math.max(1, controls);
      if (p > 0.20 && p < 0.30) chrome[r] = 96;            // seek bar
      else if (p > 0.52 && p < 0.80) chrome[r] = 40 + 62 * rand(); // buttons
      else chrome[r] = 20 + 2 * rand();
    }
    if (r === winTop || r === winBottom - 1) chrome[r] = 62;
  }
  return { desktop, chrome, kind, videoTop, video };
}

const grainCache = new Map();
function grainField(seed, w, h) {
  const key = `${seed}:${w}:${h}`;
  let g = grainCache.get(key);
  if (!g) {
    const rand = mulberry32(seed);
    g = new Float32Array(w * h);
    for (let i = 0; i < g.length; i++) g[i] = rand() + rand() - 1;
    if (grainCache.size > 6) grainCache.clear();
    grainCache.set(key, g);
  }
  return g;
}

function paintLane(ctx, cfg, assets, laneIndex, scale) {
  const player = PLAYERS[ORDERS[cfg.order][laneIndex]];
  const x = Math.round(X0 * scale), y = Math.round(LANE_Y[laneIndex] * scale);
  const w = Math.round((X1 - X0) * scale), h = Math.round(LANE_H * scale);
  const pps = w / cfg.span; // device pixels per second, the same on every lane (rule 1)
  const slit = slitProfiles(cfg, h);
  // The film: the first shot starts so that its subject crosses the slit `lead` seconds after the first
  // frame; then, if cfg.after is 'next', the following shots play. All lanes play the same film, so a later
  // lane is simply less far into it.
  const frameKey = frameFor(cfg);
  const keys = Object.keys(FRAMES);
  const u0 = (FRAMES[frameKey] || { focus: 0.5 }).focus - cfg.lead / cfg.pass;
  const firstShot = (1 - u0) * cfg.pass;
  const shotAt = (since) => {
    if (cfg.after !== 'next' || since < firstShot) return { film: assets.frames[frameKey], u: u0, local: since };
    const k = Math.floor((since - firstShot) / cfg.pass);
    const key = keys[(keys.indexOf(frameKey) + 1 + k) % keys.length];
    return { film: assets.frames[key], u: 0, local: since - firstShot - k * cfg.pass };
  };

  const warpRand = mulberry32(cfg.seed * 13 + 5);
  const wave = noise1(warpRand), wave2 = noise1(warpRand);
  const speed = new Float32Array(slit.video);
  for (let r = 0; r < slit.video; r++) {
    const p = (r / slit.video) * cfg.waves;
    speed[r] = 1 + cfg.warp * (wave(p) * 0.8 + wave2(p * 2.7) * 0.2);
  }

  const grain = grainField(cfg.seed * 31 + laneIndex, w, h);
  const img = ctx.createImageData(w, h);
  const out = img.data;

  for (let c = 0; c < w; c++) {
    const right = (c + 1) / pps;
    // How much of this column is after the window appeared and after the film started (sub-pixel edges).
    const win = Math.min(1, Math.max(0, (right - player.window) * pps));
    const run = Math.min(1, Math.max(0, (right - player.first) * pps));
    const shot = shotAt(Math.max(0, (c + 0.5) / pps - player.first));
    const fw = shot.film.width, fh = shot.film.height, src = shot.film.data;
    for (let r = 0; r < h; r++) {
      const i = (r * w + c) * 4;
      const lum = slit.desktop[r] + (slit.chrome[r] - slit.desktop[r]) * win;
      // Rule 4: everything before the film is grey (the same cool grey as the player's own window).
      let red = lum, green = lum + 1, blue = lum + 5;
      if (run > 0 && slit.kind[r] === 2) {
        const v = r - slit.videoTop;
        const u = Math.min(1, Math.max(0, shot.u + (shot.local / cfg.pass) * speed[v]));
        const sx = u * (fw - 1.001);
        const sy = Math.min(fh - 1.001, Math.max(0, ((v + 0.5) / slit.video) * fh - 0.5));
        const ix = sx | 0, iy = sy | 0, ax = sx - ix, ay = sy - iy;
        const p00 = (iy * fw + ix) * 4, p01 = p00 + 4, p10 = p00 + fw * 4, p11 = p10 + 4;
        const w00 = (1 - ax) * (1 - ay), w01 = ax * (1 - ay), w10 = (1 - ax) * ay, w11 = ax * ay;
        const fr = src[p00] * w00 + src[p01] * w01 + src[p10] * w10 + src[p11] * w11;
        const fg = src[p00 + 1] * w00 + src[p01 + 1] * w01 + src[p10 + 1] * w10 + src[p11 + 1] * w11;
        const fb = src[p00 + 2] * w00 + src[p01 + 2] * w01 + src[p10 + 2] * w10 + src[p11 + 2] * w11;
        red += (fr - red) * run; green += (fg - green) * run; blue += (fb - blue) * run;
      }
      const g = grain[r * w + c] * cfg.grain;
      out[i] = red + g; out[i + 1] = green + g; out[i + 2] = blue + g; out[i + 3] = 255;
    }
  }
  ctx.putImageData(img, x, y);
}

const seconds = (t, digits = 3) => t.toFixed(digits).replace('.', ',') + ' с';

function text(ctx, str, x, y, { size = 15, weight = 400, color, align = 'left', spacing = 0 } = {}) {
  ctx.font = `${weight} ${size}px OnestPF, sans-serif`;
  ctx.fillStyle = color;
  ctx.textAlign = align;
  ctx.textBaseline = 'alphabetic';
  ctx.letterSpacing = `${spacing}px`;
  ctx.fillText(str, x, y);
  ctx.letterSpacing = '0px';
  return ctx.measureText(str).width + spacing * str.length;
}

/** Draws the photo finish into a canvas of (1600*scale) x (900*scale). */
export function render(canvas, cfg, assets, scale = 1) {
  canvas.width = Math.round(W * scale);
  canvas.height = Math.round(H * scale);
  const ctx = canvas.getContext('2d', { willReadFrequently: true });
  const skin = SKIN[cfg.mode] || SKIN.screen;

  ctx.setTransform(1, 0, 0, 1, 0, 0);
  ctx.fillStyle = skin.bg;
  ctx.fillRect(0, 0, canvas.width, canvas.height);
  for (let i = 0; i < 3; i++) paintLane(ctx, cfg, assets, i, scale);
  ctx.setTransform(scale, 0, 0, scale, 0, 0);

  // Rule 6: time is read from the scale (a tick every 0.1 s, a figure at each second) and the line.
  ctx.fillStyle = skin.tick;
  ctx.fillRect(X0, RULER_BASE, X1 - X0, 1);
  const ticks = Math.floor(cfg.span * 10 + 1e-6);
  for (let k = 0; k <= ticks; k++) {
    const x = timeToX(cfg, k / 10);
    const len = k % 10 === 0 ? 18 : k % 5 === 0 ? 12 : 7;
    ctx.fillRect(Math.min(x, X1 - 1), RULER_BASE - len, 1, len);
    // Figures sit beside their tick, so the judges' line at a whole second never crosses them out.
    const flipped = x > X1 - 34;
    if (k % 10 === 0) text(ctx, `${k / 10} с`, flipped ? x - 6 : x + 6, RULER_BASE - 24, { size: 15, color: skin.muted, align: flipped ? 'right' : 'left' });
  }

  // Rule 7: three equal lanes, the same treatment for all, nobody highlighted.
  ctx.lineWidth = 1;
  ORDERS[cfg.order].forEach((key, i) => {
    const p = PLAYERS[key], top = LANE_Y[i], mid = top + LANE_H / 2;
    ctx.strokeStyle = skin.edge;
    ctx.strokeRect(X0 - 0.5, top - 0.5, X1 - X0 + 1, LANE_H + 1);
    text(ctx, String(i + 1), 44, mid + 14, { size: 40, weight: 300, color: skin.muted });
    text(ctx, p.name, 88, mid, { size: 23, weight: 600, color: skin.ink, spacing: -0.3 });
    text(ctx, p.version, 88, mid + 24, { size: 14, color: skin.muted });
  });

  // The judges' line (the site draws its own and passes hairline: null).
  if (cfg.hairline !== null) {
  const t = Math.min(cfg.span, Math.max(0, cfg.hairline));
  const hx = timeToX(cfg, t);
  ctx.fillStyle = skin.hair;
  ctx.fillRect(hx - 0.75, 36, 1.5, LANE_Y[2] + LANE_H - 36);
  const flip = hx > X1 - 190;
  ctx.font = '600 15px OnestPF, sans-serif';
  const tag = seconds(t), tw = ctx.measureText(tag).width + 18;
  const tx = flip ? hx - tw : hx;
  ctx.fillRect(tx, 20, tw, 24);
  text(ctx, tag, tx + 9, 37, { size: 15, weight: 600, color: skin.tagInk });
  ORDERS[cfg.order].forEach((key, i) => {
    const label = stateAt(PLAYERS[key], t);
    ctx.font = '500 14px OnestPF, sans-serif';
    const lw = ctx.measureText(label).width + 16;
    const lx = flip ? hx - lw - 1 : hx + 1;
    ctx.fillStyle = 'rgba(0,0,0,0.74)';
    ctx.fillRect(lx, LANE_Y[i] + 10, lw, 22);
    text(ctx, label, lx + 8, LANE_Y[i] + 26, { size: 14, weight: 500, color: '#FFFFFF' });
  });
  }

  // Rule 9: the honest caption is part of the picture and cannot be switched off.
  const y1 = 838;
  const used = text(ctx, 'ВИЗУАЛИЗАЦИЯ ЗАМЕРА', 44, y1, { size: 13, weight: 700, color: skin.ink, spacing: 1.1 });
  text(ctx, 'Не запись экрана: полосы и кадр построены по измеренным временам.', 44 + used + 16, y1, { size: 14, color: skin.muted });
  text(ctx, 'Moonbow 0.2.0 · VLC 3.0.24 · MPC-HC 2.8.5 · 21.11.2026 · i9-14900K, RTX 4080, Windows 11 · первый кадр 1080p, медианы · qa/perf/compare · кадры: Unsplash',
    44, y1 + 25, { size: 14, color: skin.muted });
}

/**
 * Loads the font and the film frames once. base is the folder this file is served from; inline holds the same
 * files as data URIs in the single-file build, which has to open from disk.
 */
export async function loadAssets(base = './', inline = null) {
  const fontUrl = inline ? inline.font : `${base}../../../res/fonts/Onest-Variable.ttf`;
  const font = new FontFace('OnestPF', `url("${fontUrl}")`, { weight: '100 900' });
  await font.load();
  document.fonts.add(font);
  const frames = {};
  await Promise.all(Object.keys(FRAMES).map(async (key) => {
    const img = new Image();
    img.src = inline ? inline.frames[key] : `${base}frames/${key}.jpg`;
    await img.decode();
    const c = document.createElement('canvas');
    c.width = img.naturalWidth; c.height = img.naturalHeight;
    const g = c.getContext('2d', { willReadFrequently: true });
    g.drawImage(img, 0, 0);
    frames[key] = g.getImageData(0, 0, c.width, c.height);
  }));
  return { frames };
}

/**
 * The checks of the two honesty rules, on real pixels: with a solid red film, the first red column of each
 * lane must sit at its measured first frame (rules 2 and 4), nothing before it may be coloured, and the same
 * config must give the same pixels (the save button depends on it).
 */
export function selfCheck(assets, scale = 1) {
  const red = new ImageData(64, 64);
  for (let i = 0; i < red.data.length; i += 4) red.data.set([230, 20, 20, 255], i);
  const test = { frames: { ...assets.frames, __red: red } };
  const results = [];
  for (const order of Object.keys(ORDERS)) {
    for (const span of [2.6, 3.1, 4.0]) {
      const cfg = { ...DEFAULTS, order, span, frame: '__red', grain: 0, hairline: 0 };
      const canvas = document.createElement('canvas');
      render(canvas, cfg, test, scale);
      const ctx = canvas.getContext('2d');
      ORDERS[order].forEach((key, i) => {
        const x = Math.round(X0 * scale), w = Math.round((X1 - X0) * scale);
        const y = Math.round((LANE_Y[i] + LANE_H / 2) * scale);
        const row = ctx.getImageData(x, y, w, 1).data;
        let first = -1, colouredBefore = 0;
        const expected = Math.floor(PLAYERS[key].first * (w / span));
        for (let c = 0; c < w; c++) {
          const [r, g, b] = [row[c * 4], row[c * 4 + 1], row[c * 4 + 2]];
          const chroma = Math.max(r, g, b) - Math.min(r, g, b);
          if (first < 0 && r - g > 30) first = c;
          if (c < expected && chroma > 12 && Math.abs(c - (timeToX(cfg, 0) - X0)) > 3) colouredBefore++;
        }
        results.push({ key, span, order, first, expected, colouredBefore, ok: Math.abs(first - expected) <= 1 && colouredBefore === 0 });
      });
    }
  }
  const a = document.createElement('canvas'), b = document.createElement('canvas');
  render(a, DEFAULTS, assets, scale);
  render(b, DEFAULTS, assets, scale);
  const deterministic = a.toDataURL() === b.toDataURL();
  return { ok: deterministic && results.every((r) => r.ok), deterministic, failed: results.filter((r) => !r.ok), checked: results.length };
}
