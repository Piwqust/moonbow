import { gsap } from 'gsap';
import { renderTrack, LOOP, type Track } from './synth';
import { LoudnessMeter, NONE } from './loudness';

const INK = '242,240,235';
const ACCENT = '230,184,106';
const MIST = '#A3A6B0';
const FONT = '11px "Geist Mono", ui-monospace, Consolas, monospace';
const VU_REF = -6;
const BANDS = 48;

const VU_MARKS: [number, number][] = [
  [-20, 0],
  [-10, 0.28],
  [-7, 0.41],
  [-5, 0.52],
  [-3, 0.64],
  [-2, 0.72],
  [-1, 0.8],
  [0, 0.87],
  [1, 0.93],
  [2, 0.97],
  [3, 1],
];

const vuFrac = (v: number) => {
  if (v <= VU_MARKS[0][0]) return 0;
  for (let i = 1; i < VU_MARKS.length; i++) {
    if (v <= VU_MARKS[i][0]) {
      const [a, fa] = VU_MARKS[i - 1];
      const [b, fb] = VU_MARKS[i];
      return fa + ((v - a) / (b - a)) * (fb - fa);
    }
  }
  return 1;
};

function fft(re: Float64Array, im: Float64Array) {
  const n = re.length;
  for (let i = 1, j = 0; i < n; i++) {
    let bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) {
      [re[i], re[j]] = [re[j], re[i]];
      [im[i], im[j]] = [im[j], im[i]];
    }
  }
  for (let len = 2; len <= n; len <<= 1) {
    const ang = (-2 * Math.PI) / len;
    const wr = Math.cos(ang);
    const wi = Math.sin(ang);
    for (let i = 0; i < n; i += len) {
      let cr = 1;
      let ci = 0;
      for (let k = 0; k < len / 2; k++) {
        const a = i + k;
        const b = i + k + len / 2;
        const tr = re[b] * cr - im[b] * ci;
        const ti = re[b] * ci + im[b] * cr;
        re[b] = re[a] - tr;
        im[b] = im[a] - ti;
        re[a] += tr;
        im[a] += ti;
        const t = cr * wr - ci * wi;
        ci = cr * wi + ci * wr;
        cr = t;
      }
    }
  }
}

export function initSoundBench(root: HTMLElement): () => void {
  const html = document.documentElement;
  const isEn = html.lang === 'en';
  const reduced = !html.classList.contains('motion');
  const q = <T extends HTMLElement>(s: string) => root.querySelector<T>(s)!;
  const playBtn = q<HTMLButtonElement>('[data-sound-play]');
  const resetBtn = q<HTMLButtonElement>('[data-sound-reset]');
  const timeEl = q('[data-sound-time]');
  const stateEl = q('[data-sound-state]');
  const strip = q<HTMLCanvasElement>('[data-sound-wave]');
  const gonio = q<HTMLCanvasElement>('[data-sound-gonio]');
  const vu = q<HTMLCanvasElement>('[data-sound-vu]');
  const spec = q<HTMLCanvasElement>('[data-sound-spec]');
  const out = {
    i: q('[data-lufs-i]'),
    m: q('[data-lufs-m]'),
    s: q('[data-lufs-s]'),
    lra: q('[data-lufs-lra]'),
    corr: q('[data-corr]'),
    bal: q('[data-bal]'),
    vuL: q('[data-vu-l]'),
    vuR: q('[data-vu-r]'),
  };

  const txt = isEn
    ? {
        muted: 'Muted. Meters read live samples.',
        playing: 'Playing locally in your browser.',
        reduced: 'Single snapshot. Press Play to listen.',
        preparing: 'Synthesizing track…',
        play: 'Play',
        pause: 'Pause',
        db: 'dB',
      }
    : {
        muted: 'Без звука. Приборы читают трек и так.',
        playing: 'Играет локально в браузере.',
        reduced: 'Один замер. Play запускает трек.',
        preparing: 'Синтез трека…',
        play: 'Слушать',
        pause: 'Пауза',
        db: 'дБ',
      };

  let track: Track | null = null;
  let loudness: LoudnessMeter;
  let ctx: AudioContext | null = null;
  let node: AudioBufferSourceNode | null = null;
  let gain: GainNode | null = null;
  let playing = false;
  let visible = false;
  let disposed = false;
  let base = 0;
  let t0 = 0;
  let last = 0;
  const vuAvg = [0, 0];
  const vuVal = [-30, -30];
  const peaks = new Float32Array(BANDS);
  const bars = new Float32Array(BANDS);
  const peakAge = new Float32Array(BANDS);
  const dprOf = () => Math.min(window.devicePixelRatio || 1, 2);
  const win = new Float64Array(4096).map((_, i) => 0.5 - 0.5 * Math.cos((2 * Math.PI * i) / 4095));
  const re = new Float64Array(4096);
  const im = new Float64Array(4096);
  let envelope: Float32Array | null = null;
  let lastNums = 0;

  const pos = () => {
    const now = playing && ctx ? ctx.currentTime : performance.now() / 1000;
    return (((base + (now - t0)) % LOOP) + LOOP) % LOOP;
  };

  function size(c: HTMLCanvasElement) {
    const d = dprOf();
    const w = c.clientWidth || 120;
    const h = c.clientHeight || 80;
    if (c.width !== Math.round(w * d) || c.height !== Math.round(h * d)) {
      c.width = Math.round(w * d);
      c.height = Math.round(h * d);
    }
    const g = c.getContext('2d')!;
    g.setTransform(d, 0, 0, d, 0, 0);
    return { g, w, h };
  }

  const fmt = (v: number, digits = 1) => {
    if (v <= NONE + 1) return '−∞';
    const str = v.toFixed(digits).replace('-', '−');
    return isEn ? str : str.replace('.', ',');
  };

  function feed(to: number) {
    if (!track) return;
    const n = track.l.length;
    const kv = 1 - Math.exp(-1 / (track.rate * 0.065));
    let i = last;
    let guard = 0;
    while (i !== to && guard++ < n) {
      const l = track.l[i];
      const r = track.r[i];
      loudness.add(l, r);
      vuAvg[0] += (Math.abs(l) - vuAvg[0]) * kv;
      vuAvg[1] += (Math.abs(r) - vuAvg[1]) * kv;
      i = i + 1 === n ? 0 : i + 1;
    }
    last = to;
    for (let c = 0; c < 2; c++) {
      vuVal[c] = 20 * Math.log10(Math.max(1e-6, vuAvg[c] * (Math.PI / 2))) - VU_REF;
    }
  }

  function window4096(end: number, fn: (l: number, r: number, k: number) => void, count: number) {
    if (!track) return;
    const n = track.l.length;
    for (let k = 0; k < count; k++) {
      const idx = (((end - count + k) % n) + n) % n;
      fn(track.l[idx], track.r[idx], k);
    }
  }

  function drawStrip(p: number) {
    const { g, w, h } = size(strip);
    g.clearRect(0, 0, w, h);
    if (!envelope) return;
    const cols = Math.max(12, Math.floor(w / 3));
    g.fillStyle = `rgba(${INK},0.28)`;
    for (let x = 0; x < cols; x++) {
      const v = envelope[Math.floor((x / cols) * (envelope.length / 2)) * 2 + 1] || 0;
      const bh = Math.max(2, v * (h - 6));
      g.fillRect(x * 3, (h - bh) / 2, 2, bh);
    }
    const px = (p / LOOP) * w;
    g.fillStyle = `rgba(${ACCENT},0.16)`;
    g.fillRect(0, 0, px, h);
    g.fillStyle = `rgba(${ACCENT},0.95)`;
    g.fillRect(Math.round(px), 0, 2, h);
  }

  function drawGonio() {
    const { g, w, h } = size(gonio);
    g.fillStyle = 'rgba(11, 13, 18, 0.35)';
    g.fillRect(0, 0, w, h);
    const cx = w / 2;
    const cy = h / 2;
    const R = Math.min(w, h) / 2 - 14;
    g.strokeStyle = `rgba(${INK},0.12)`;
    g.lineWidth = 1;
    g.beginPath();
    g.arc(cx, cy, R, 0, Math.PI * 2);
    g.moveTo(cx, cy - R);
    g.lineTo(cx, cy + R);
    g.moveTo(cx - R * 0.707, cy - R * 0.707);
    g.lineTo(cx + R * 0.707, cy + R * 0.707);
    g.moveTo(cx + R * 0.707, cy - R * 0.707);
    g.lineTo(cx - R * 0.707, cy + R * 0.707);
    g.stroke();
    g.font = FONT;
    g.fillStyle = MIST;
    g.textAlign = 'center';
    g.textBaseline = 'middle';
    g.fillText('M', cx, cy - R - 7);
    g.fillText('L', cx - R * 0.707 - 8, cy - R * 0.707 - 4);
    g.fillText('R', cx + R * 0.707 + 8, cy - R * 0.707 - 4);
    g.fillStyle = `rgba(${ACCENT},0.78)`;
    window4096(
      last,
      (l, r) => {
        const m = (l + r) * 0.7071;
        const s = (r - l) * 0.7071;
        g.fillRect(cx + s * R * 1.2, cy - m * R * 1.2, 1.5, 1.5);
      },
      900,
    );
  }

  function drawVu() {
    const { g, w, h } = size(vu);
    g.clearRect(0, 0, w, h);
    const aw = w / 2;
    for (let c = 0; c < 2; c++) {
      const ox = c * aw;
      const cx = ox + aw / 2;
      const cy = h * 0.92;
      const R = Math.min(aw * 0.44, h * 0.76);
      const a0 = (-52 * Math.PI) / 180;
      const span = (104 * Math.PI) / 180;
      const ang = (f: number) => -Math.PI / 2 + a0 + f * span;
      g.lineWidth = 3;
      g.strokeStyle = `rgba(${INK},0.16)`;
      g.beginPath();
      g.arc(cx, cy, R, ang(0), ang(1));
      g.stroke();
      g.strokeStyle = `rgba(${ACCENT},0.85)`;
      g.beginPath();
      g.arc(cx, cy, R, ang(0), ang(vuFrac(Math.min(vuVal[c], 3))));
      g.stroke();
      g.font = FONT;
      g.textAlign = 'center';
      g.textBaseline = 'middle';
      for (const [v, f] of VU_MARKS) {
        const a = ang(f);
        const big = [-20, -10, -5, -3, 0, 3].includes(v);
        g.strokeStyle = v >= 0 ? 'rgba(248,113,113,0.9)' : `rgba(${INK},0.5)`;
        g.lineWidth = 1;
        g.beginPath();
        g.moveTo(cx + Math.cos(a) * (R + 2), cy + Math.sin(a) * (R + 2));
        g.lineTo(cx + Math.cos(a) * (R + (big ? 9 : 5)), cy + Math.sin(a) * (R + (big ? 9 : 5)));
        g.stroke();
        if (big) {
          g.fillStyle = v >= 0 ? '#FCA5A5' : MIST;
          g.fillText(v > 0 ? `+${v}` : String(v).replace('-', '−'), cx + Math.cos(a) * (R + 19), cy + Math.sin(a) * (R + 19));
        }
      }
      const a = ang(vuFrac(Math.max(-20, Math.min(3.2, vuVal[c]))));
      g.strokeStyle = '#EEF1F6';
      g.lineWidth = 2;
      g.beginPath();
      g.moveTo(cx, cy);
      g.lineTo(cx + Math.cos(a) * (R + 1), cy + Math.sin(a) * (R + 1));
      g.stroke();
      g.fillStyle = '#EEF1F6';
      g.beginPath();
      g.arc(cx, cy, 3.5, 0, Math.PI * 2);
      g.fill();
      g.fillStyle = MIST;
      g.textAlign = 'left';
      g.fillText(c === 0 ? 'L' : 'R', ox + 6, h - 8);
    }
  }

  function drawSpec(dt: number) {
    if (!track) return;
    const { g, w, h } = size(spec);
    g.clearRect(0, 0, w, h);
    window4096(
      last,
      (l, r, k) => {
        re[k] = ((l + r) / 2) * win[k];
        im[k] = 0;
      },
      4096,
    );
    fft(re, im);
    const rate = track.rate;
    const nyq = 2048;
    const top = h - 14;
    const bw = w / BANDS;
    for (let b = 0; b < BANDS; b++) {
      const f0 = 40 * Math.pow(16000 / 40, b / BANDS);
      const f1 = 40 * Math.pow(16000 / 40, (b + 1) / BANDS);
      const i0 = Math.max(1, Math.floor((f0 / rate) * 2 * nyq));
      const i1 = Math.max(i0 + 1, Math.ceil((f1 / rate) * 2 * nyq));
      let m = 0;
      for (let i = i0; i < i1 && i < nyq; i++) m = Math.max(m, Math.hypot(re[i], im[i]));
      const db = 20 * Math.log10(Math.max(1e-9, (m * 2) / 2048 / 0.5));
      const v = Math.min(1, Math.max(0, (db + 66) / 54));
      bars[b] += (v - bars[b]) * (v > bars[b] ? 0.6 : 0.18);
      if (bars[b] >= peaks[b]) {
        peaks[b] = bars[b];
        peakAge[b] = 0;
      } else {
        peakAge[b] += dt;
        if (peakAge[b] > 0.3) peaks[b] = Math.max(0, peaks[b] - dt * 0.7);
      }
      const x = b * bw;
      const bh = bars[b] * top;
      g.fillStyle = `rgba(${INK},0.48)`;
      for (let y = 0; y < bh; y += 4) g.fillRect(x + 1, top - y - 3, Math.max(1, bw - 2), 3);
      g.fillStyle = `rgba(${ACCENT},0.95)`;
      g.fillRect(x + 1, top - peaks[b] * top - 3, Math.max(1, bw - 2), 2);
    }
  }

  function updateNumbers() {
    out.i.textContent = fmt(loudness.integrated());
    out.m.textContent = fmt(loudness.momentary());
    out.s.textContent = fmt(loudness.shortTerm());
    out.lra.textContent = fmt(loudness.range());
    out.vuL.textContent = `${fmt(Math.max(-20, vuVal[0]))} VU`;
    out.vuR.textContent = `${fmt(Math.max(-20, vuVal[1]))} VU`;

    if (!track) return;
    let sumLR = 0;
    let sumLL = 0;
    let sumRR = 0;
    window4096(
      last,
      (l, r) => {
        sumLR += l * r;
        sumLL += l * l;
        sumRR += r * r;
      },
      2400,
    );
    const corr = sumLL > 1e-9 && sumRR > 1e-9 ? sumLR / Math.sqrt(sumLL * sumRR) : 0;
    const bal = 10 * Math.log10(Math.max(1e-9, sumRR) / Math.max(1e-9, sumLL));
    const corrStr = Math.abs(corr).toFixed(2);
    out.corr.textContent = `${corr >= 0 ? '+' : '−'}${isEn ? corrStr : corrStr.replace('.', ',')}`;
    const balStr = Math.abs(bal).toFixed(1);
    out.bal.textContent =
      Math.abs(bal) < 0.05 ? `0.0 ${txt.db}` : `${bal < 0 ? 'L' : 'R'} ${isEn ? balStr : balStr.replace('.', ',')} ${txt.db}`;
  }

  function tick(time: number, dt: number) {
    if (!visible || !track || disposed) return;
    const p = pos();
    const to = Math.floor(p * track.rate) % track.l.length;
    feed(to);
    drawStrip(p);
    drawGonio();
    drawVu();
    drawSpec(dt / 1000);
    if (time - lastNums > 0.1) {
      lastNums = time;
      updateNumbers();
      const s = Math.floor(p);
      timeEl.textContent = `0:${String(s).padStart(2, '0')} / 0:${LOOP}`;
    }
  }

  function buildEnvelope(t: Track) {
    const n = 480;
    const step = Math.floor(t.l.length / n);
    const e = new Float32Array(n * 2);
    for (let i = 0; i < n; i++) {
      let mx = 0;
      for (let k = 0; k < step; k += 8) mx = Math.max(mx, Math.abs(t.l[i * step + k]), Math.abs(t.r[i * step + k]));
      e[i * 2] = -mx;
      e[i * 2 + 1] = mx;
    }
    return e;
  }

  function stop() {
    node?.stop();
    node?.disconnect();
    node = null;
    playing = false;
    playBtn.setAttribute('aria-pressed', 'false');
    playBtn.textContent = txt.play;
    stateEl.textContent = txt.muted;
  }

  async function play() {
    if (!track || disposed) return;
    ctx ??= new AudioContext({ latencyHint: 'interactive' });
    await ctx.resume();
    const from = pos();
    const buf = ctx.createBuffer(2, track.l.length, track.rate);
    buf.copyToChannel(new Float32Array(track.l), 0);
    buf.copyToChannel(new Float32Array(track.r), 1);
    gain ??= (() => {
      const g = ctx!.createGain();
      g.gain.value = 0.78;
      g.connect(ctx!.destination);
      return g;
    })();
    node = ctx.createBufferSource();
    node.buffer = buf;
    node.loop = true;
    node.connect(gain);
    node.start(0, from);
    base = from;
    t0 = ctx.currentTime;
    playing = true;
    playBtn.setAttribute('aria-pressed', 'true');
    playBtn.textContent = txt.pause;
    stateEl.textContent = txt.playing;
  }

  const toggle = () => {
    if (playing) {
      const p = pos();
      stop();
      base = p;
      t0 = performance.now() / 1000;
    } else {
      void play();
    }
  };
  const onReset = () => {
    loudness?.reset();
    peaks.fill(0);
  };
  const onStrip = (e: PointerEvent) => {
    const r = strip.getBoundingClientRect();
    const to = ((e.clientX - r.left) / r.width) * LOOP;
    if (playing) {
      stop();
      base = to;
      void play();
    } else {
      base = to;
      t0 = performance.now() / 1000;
    }
    last = Math.floor(to * (track?.rate ?? 44100)) % (track?.l.length ?? 1);
  };

  playBtn.addEventListener('click', toggle);
  resetBtn.addEventListener('click', onReset);
  strip.addEventListener('pointerdown', onStrip);

  async function load() {
    const t = await renderTrack();
    if (disposed) return;
    track = t;
    loudness = new LoudnessMeter(t.rate);
    envelope = buildEnvelope(t);
    base = reduced ? 7.5 : 0;
    t0 = performance.now() / 1000;
    last = Math.floor(base * t.rate);
    if (reduced) {
      for (let i = 0; i < 12 * t.rate; i++) {
        const idx = (Math.floor(2 * t.rate) + i) % t.l.length;
        loudness.add(t.l[idx], t.r[idx]);
      }
    }
    root.classList.add('is-ready');
    stateEl.textContent = reduced ? txt.reduced : txt.muted;
    tick(performance.now() / 1000, 16);
  }

  const io = new IntersectionObserver(
    (entries) => {
      visible = entries[0].isIntersecting;
      if (!visible && playing) {
        const p = pos();
        stop();
        base = p;
        t0 = performance.now() / 1000;
      }
      if (visible && !track) void load();
    },
    { rootMargin: '15% 0px' },
  );
  io.observe(root);

  const onTick = (time: number, dt: number) => {
    if (reduced && !playing) return;
    tick(time, dt);
  };
  gsap.ticker.add(onTick);
  stateEl.textContent = txt.preparing;

  return () => {
    disposed = true;
    if (playing) stop();
    void ctx?.close().catch(() => {});
    io.disconnect();
    gsap.ticker.remove(onTick);
    playBtn.removeEventListener('click', toggle);
    resetBtn.removeEventListener('click', onReset);
    strip.removeEventListener('pointerdown', onStrip);
  };
}
