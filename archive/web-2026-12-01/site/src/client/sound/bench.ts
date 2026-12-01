// The sound bench: the instruments of Moonbow's audio meters window, reading a 20-second stereo loop made
// in the browser. VU with the player's calibration, EBU R128 loudness (M, S, I, LRA), a goniometer with
// correlation and balance, and a spectrum with falling peaks. Silent until Play; the meters run on the
// samples either way.
import { gsap } from 'gsap';
import { renderTrack, LOOP, type Track } from './synth';
import { LoudnessMeter, NONE } from './loudness';

const INK = '238,241,246';
const MIST = '#969ba6';
const FONT = '11px "Geist Mono", ui-monospace, Consolas, monospace';
const VU_REF = -10; // 0 VU = -10 dBFS, a calibration the player offers
const BANDS = 56;

// Positions of the VU scale along the arc (0..1), as on a real VU meter.
const VU_MARKS: [number, number][] = [[-20, 0], [-10, 0.28], [-7, 0.41], [-5, 0.52], [-3, 0.64], [-2, 0.72], [-1, 0.8], [0, 0.87], [1, 0.93], [2, 0.97], [3, 1]];
const vuFrac = (v: number) => {
  if (v <= VU_MARKS[0][0]) return 0;
  for (let i = 1; i < VU_MARKS.length; i++) if (v <= VU_MARKS[i][0]) {
    const [a, fa] = VU_MARKS[i - 1], [b, fb] = VU_MARKS[i];
    return fa + ((v - a) / (b - a)) * (fb - fa);
  }
  return 1;
};

function fft(re: Float64Array, im: Float64Array) {
  const n = re.length;
  for (let i = 1, j = 0; i < n; i++) {
    let bit = n >> 1;
    for (; j & bit; bit >>= 1) j ^= bit;
    j ^= bit;
    if (i < j) { [re[i], re[j]] = [re[j], re[i]]; [im[i], im[j]] = [im[j], im[i]]; }
  }
  for (let len = 2; len <= n; len <<= 1) {
    const ang = (-2 * Math.PI) / len, wr = Math.cos(ang), wi = Math.sin(ang);
    for (let i = 0; i < n; i += len) {
      let cr = 1, ci = 0;
      for (let k = 0; k < len / 2; k++) {
        const a = i + k, b = i + k + len / 2;
        const tr = re[b] * cr - im[b] * ci, ti = re[b] * ci + im[b] * cr;
        re[b] = re[a] - tr; im[b] = im[a] - ti; re[a] += tr; im[a] += ti;
        const t = cr * wr - ci * wi; ci = cr * wi + ci * wr; cr = t;
      }
    }
  }
}

export function initSound(root: HTMLElement) {
  const html = document.documentElement;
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
  const hist = q<HTMLCanvasElement>('[data-sound-hist]');
  const out = {
    i: q('[data-lufs-i]'), m: q('[data-lufs-m]'), s: q('[data-lufs-s]'), lra: q('[data-lufs-lra]'),
    corr: q('[data-corr]'), bal: q('[data-bal]'), corrBar: q('[data-corr-bar]'), balBar: q('[data-bal-bar]'),
    vuL: q('[data-vu-l]'), vuR: q('[data-vu-r]'),
  };

  let track: Track | null = null;
  let loudness: LoudnessMeter;
  let ctx: AudioContext | null = null;
  let node: AudioBufferSourceNode | null = null;
  let gain: GainNode | null = null;
  let playing = false;
  let visible = false;
  let base = 0; // loop position at `t0`
  let t0 = 0;
  let last = 0; // sample index analysed up to
  const vuAvg = [0, 0];
  const vuVal = [-30, -30];
  let sumLR = 0, sumLL = 0, sumRR = 0;
  const peaks = new Float32Array(BANDS), bars = new Float32Array(BANDS), peakAge = new Float32Array(BANDS);
  const mHist: number[] = [];
  const dprOf = () => Math.min(window.devicePixelRatio || 1, 2);
  const win = new Float64Array(4096).map((_, i) => 0.5 - 0.5 * Math.cos((2 * Math.PI * i) / 4095));
  const re = new Float64Array(4096), im = new Float64Array(4096);
  let envelope: Float32Array | null = null;
  let lastNums = 0;

  const pos = () => {
    const now = playing && ctx ? ctx.currentTime : performance.now() / 1000;
    return ((base + (now - t0)) % LOOP + LOOP) % LOOP;
  };

  function size(c: HTMLCanvasElement) {
    const d = dprOf();
    const w = c.clientWidth, h = c.clientHeight;
    if (c.width !== Math.round(w * d) || c.height !== Math.round(h * d)) { c.width = Math.round(w * d); c.height = Math.round(h * d); }
    const g = c.getContext('2d')!;
    g.setTransform(d, 0, 0, d, 0, 0);
    return { g, w, h };
  }
  const fmt = (v: number, digits = 1) => (v <= NONE + 1 ? '−∞' : v.toFixed(digits).replace('.', ',').replace('-', '−'));

  // ---- the analysis ---------------------------------------------------------------------------
  function feed(to: number) {
    if (!track) return;
    const n = track.l.length;
    const kv = 1 - Math.exp(-1 / (track.rate * 0.065)); // VU: about 300 ms to settle
    let i = last;
    let guard = 0;
    while (i !== to && guard++ < n) {
      const l = track.l[i], r = track.r[i];
      loudness.add(l, r);
      vuAvg[0] += (Math.abs(l) - vuAvg[0]) * kv;
      vuAvg[1] += (Math.abs(r) - vuAvg[1]) * kv;
      i = i + 1 === n ? 0 : i + 1;
    }
    last = to;
    for (let c = 0; c < 2; c++) {
      const db = 20 * Math.log10(Math.max(1e-6, vuAvg[c] * (Math.PI / 2))) - VU_REF;
      vuVal[c] = db;
    }
  }
  function window4096(end: number, fn: (l: number, r: number, k: number) => void, count: number) {
    if (!track) return;
    const n = track.l.length;
    for (let k = 0; k < count; k++) {
      const idx = ((end - count + k) % n + n) % n;
      fn(track.l[idx], track.r[idx], k);
    }
  }

  // ---- drawing --------------------------------------------------------------------------------
  function drawStrip(p: number) {
    const { g, w, h } = size(strip);
    g.clearRect(0, 0, w, h);
    if (!envelope) return;
    const cols = Math.floor(w / 3);
    g.fillStyle = `rgba(${INK},0.32)`;
    for (let x = 0; x < cols; x++) {
      const v = envelope[Math.floor((x / cols) * (envelope.length / 2)) * 2 + 1] || 0;
      const bh = Math.max(1, v * (h - 6));
      g.fillRect(x * 3, (h - bh) / 2, 2, bh);
    }
    const px = (p / LOOP) * w;
    g.fillStyle = `rgba(${INK},0.95)`;
    g.fillRect(Math.round(px), 0, 2, h);
    g.fillStyle = `rgba(${INK},0.08)`;
    g.fillRect(0, 0, px, h);
  }
  function drawGonio() {
    const { g, w, h } = size(gonio);
    g.fillStyle = 'rgba(21,23,29,0.3)';
    g.fillRect(0, 0, w, h);
    const cx = w / 2, cy = h / 2, R = Math.min(w, h) / 2 - 14;
    g.strokeStyle = `rgba(${INK},0.12)`;
    g.lineWidth = 1;
    g.beginPath(); g.arc(cx, cy, R, 0, Math.PI * 2);
    g.moveTo(cx, cy - R); g.lineTo(cx, cy + R);
    g.moveTo(cx - R * 0.707, cy - R * 0.707); g.lineTo(cx + R * 0.707, cy + R * 0.707);
    g.moveTo(cx + R * 0.707, cy - R * 0.707); g.lineTo(cx - R * 0.707, cy + R * 0.707);
    g.stroke();
    g.font = FONT; g.fillStyle = MIST; g.textAlign = 'center'; g.textBaseline = 'middle';
    g.fillText('M', cx, cy - R - 7); g.fillText('L', cx - R * 0.707 - 8, cy - R * 0.707 - 4); g.fillText('R', cx + R * 0.707 + 8, cy - R * 0.707 - 4);
    g.fillStyle = `rgba(${INK},0.8)`;
    window4096(last, (l, r) => {
      const m = (l + r) * 0.7071, s = (r - l) * 0.7071;
      g.fillRect(cx + s * R * 1.25, cy - m * R * 1.25, 1.6, 1.6);
    }, 1024);
  }
  function drawVu() {
    const { g, w, h } = size(vu);
    g.clearRect(0, 0, w, h);
    const aw = w / 2;
    for (let c = 0; c < 2; c++) {
      const ox = c * aw, cx = ox + aw / 2, cy = h * 0.92, R = Math.min(aw * 0.46, h * 0.78);
      const a0 = (-52 * Math.PI) / 180, span = (104 * Math.PI) / 180;
      const ang = (f: number) => -Math.PI / 2 + a0 + f * span;
      g.lineWidth = 3; g.strokeStyle = `rgba(${INK},0.16)`;
      g.beginPath(); g.arc(cx, cy, R, ang(0), ang(1)); g.stroke();
      g.strokeStyle = `rgba(${INK},0.55)`;
      g.beginPath(); g.arc(cx, cy, R, ang(0), ang(vuFrac(Math.min(vuVal[c], 3)))); g.stroke();
      g.font = FONT; g.textAlign = 'center'; g.textBaseline = 'middle';
      for (const [v, f] of VU_MARKS) {
        const a = ang(f), big = [-20, -10, -5, -3, 0, 3].includes(v);
        g.strokeStyle = `rgba(${INK},${v >= 0 ? 0.9 : 0.5})`; g.lineWidth = 1;
        g.beginPath(); g.moveTo(cx + Math.cos(a) * (R + 2), cy + Math.sin(a) * (R + 2)); g.lineTo(cx + Math.cos(a) * (R + (big ? 10 : 6)), cy + Math.sin(a) * (R + (big ? 10 : 6))); g.stroke();
        if (big) { g.fillStyle = v >= 0 ? `rgba(${INK},0.95)` : MIST; g.fillText(v > 0 ? `+${v}` : String(v).replace('-', '−'), cx + Math.cos(a) * (R + 22), cy + Math.sin(a) * (R + 22)); }
      }
      const a = ang(vuFrac(Math.max(-20, Math.min(3.2, vuVal[c]))));
      g.strokeStyle = '#fff'; g.lineWidth = 2;
      g.beginPath(); g.moveTo(cx, cy); g.lineTo(cx + Math.cos(a) * (R + 1), cy + Math.sin(a) * (R + 1)); g.stroke();
      g.fillStyle = '#fff'; g.beginPath(); g.arc(cx, cy, 4, 0, Math.PI * 2); g.fill();
      g.fillStyle = MIST; g.textAlign = 'left'; g.fillText(c === 0 ? 'L' : 'R', ox + 6, h - 8);
    }
  }
  function drawSpec(dt: number) {
    if (!track) return;
    const { g, w, h } = size(spec);
    g.clearRect(0, 0, w, h);
    window4096(last, (l, r, k) => { re[k] = ((l + r) / 2) * win[k]; im[k] = 0; }, 4096);
    fft(re, im);
    const rate = track.rate, nyq = 2048;
    const top = h - 16;
    const bw = w / BANDS;
    for (let b = 0; b < BANDS; b++) {
      const f0 = 40 * Math.pow(16000 / 40, b / BANDS), f1 = 40 * Math.pow(16000 / 40, (b + 1) / BANDS);
      const i0 = Math.max(1, Math.floor((f0 / rate) * 2 * nyq)), i1 = Math.max(i0 + 1, Math.ceil((f1 / rate) * 2 * nyq));
      let m = 0;
      for (let i = i0; i < i1 && i < nyq; i++) m = Math.max(m, Math.hypot(re[i], im[i]));
      const db = 20 * Math.log10(Math.max(1e-9, (m * 2) / 2048 / 0.5));
      const v = Math.min(1, Math.max(0, (db + 66) / 54));
      bars[b] += (v - bars[b]) * (v > bars[b] ? 0.6 : 0.18);
      if (bars[b] >= peaks[b]) { peaks[b] = bars[b]; peakAge[b] = 0; }
      else { peakAge[b] += dt; if (peakAge[b] > 0.3) peaks[b] = Math.max(0, peaks[b] - dt * 0.7); }
      const x = b * bw, bh = bars[b] * top;
      g.fillStyle = `rgba(${INK},0.5)`;
      for (let y = 0; y < bh; y += 4) g.fillRect(x + 1, top - y - 3, bw - 2, 3);
      g.fillStyle = `rgba(${INK},0.95)`;
      g.fillRect(x + 1, top - peaks[b] * top - 3, bw - 2, 2);
    }
    g.font = FONT; g.fillStyle = MIST; g.textBaseline = 'alphabetic';
    for (const [f, label] of [[100, '100'], [1000, '1к'], [10000, '10к']] as const) {
      const x = (Math.log(f / 40) / Math.log(16000 / 40)) * w;
      g.textAlign = 'center'; g.fillText(label, x, h - 2);
    }
  }
  function drawHist() {
    const { g, w, h } = size(hist);
    g.clearRect(0, 0, w, h);
    g.strokeStyle = `rgba(${INK},0.1)`; g.lineWidth = 1; g.font = FONT; g.fillStyle = MIST; g.textAlign = 'left'; g.textBaseline = 'middle';
    for (const v of [-10, -20, -30, -40]) {
      const y = ((v + 5) / -40) * (h - 8) + 4;
      g.beginPath(); g.moveTo(24, y); g.lineTo(w, y); g.stroke();
      g.fillText(String(v).replace('-', '−'), 0, y);
    }
    if (mHist.length > 1) {
      g.strokeStyle = `rgba(${INK},0.85)`; g.lineWidth = 1.5; g.beginPath();
      mHist.forEach((v, i) => {
        const x = 28 + (i / 120) * (w - 28), y = ((Math.max(-45, Math.min(-5, v)) + 5) / -40) * (h - 8) + 4;
        if (i === 0) g.moveTo(x, y); else g.lineTo(x, y);
      });
      g.stroke();
    }
  }

  function numbers() {
    out.i.textContent = fmt(loudness.integrated());
    out.m.textContent = fmt(loudness.momentary());
    out.s.textContent = fmt(loudness.shortTerm());
    out.lra.textContent = fmt(loudness.range());
    out.vuL.textContent = `${fmt(Math.max(-20, vuVal[0]))} VU`;
    out.vuR.textContent = `${fmt(Math.max(-20, vuVal[1]))} VU`;
  }
  function stereoNumbers() {
    if (!track) return;
    sumLR = sumLL = sumRR = 0;
    let bl = 0, br = 0;
    window4096(last, (l, r) => { sumLR += l * r; sumLL += l * l; sumRR += r * r; bl += l * l; br += r * r; }, 2400);
    const corr = sumLL > 1e-9 && sumRR > 1e-9 ? sumLR / Math.sqrt(sumLL * sumRR) : 0;
    const bal = 10 * Math.log10(Math.max(1e-9, br) / Math.max(1e-9, bl));
    out.corr.textContent = `${corr >= 0 ? '+' : '−'}${Math.abs(corr).toFixed(2).replace('.', ',')}`;
    out.bal.textContent = Math.abs(bal) < 0.05 ? '0,0 дБ' : `${bal < 0 ? 'L' : 'R'} ${Math.abs(bal).toFixed(1).replace('.', ',')} дБ`;
    out.corrBar.style.setProperty('--v', String((corr + 1) / 2));
    out.balBar.style.setProperty('--v', String(Math.max(0, Math.min(1, 0.5 + bal / 12))));
  }

  // ---- the clock ------------------------------------------------------------------------------
  let lastTick = 0;
  function tick(time: number, dt: number) {
    if (!visible || !track) return;
    const p = pos();
    const to = Math.floor(p * track.rate) % track.l.length;
    feed(to);
    drawStrip(p);
    drawGonio();
    drawVu();
    drawSpec(dt / 1000);
    const nowS = time;
    if (nowS - lastTick > 0.1) {
      lastTick = nowS;
      numbers();
      stereoNumbers();
      const m = loudness.momentary();
      if (m > NONE) { mHist.push(m); if (mHist.length > 120) mHist.shift(); }
      drawHist();
      const s = Math.floor(p);
      timeEl.textContent = `0:${String(s).padStart(2, '0')} / 0:${LOOP}`;
    }
  }

  // ---- play -----------------------------------------------------------------------------------
  function buildEnvelope(t: Track) {
    const n = 600, step = Math.floor(t.l.length / n);
    const e = new Float32Array(n * 2);
    for (let i = 0; i < n; i++) {
      let mx = 0;
      for (let k = 0; k < step; k += 8) mx = Math.max(mx, Math.abs(t.l[i * step + k]), Math.abs(t.r[i * step + k]));
      e[i * 2] = -mx; e[i * 2 + 1] = mx;
    }
    return e;
  }
  function stop() {
    node?.stop();
    node?.disconnect();
    node = null;
    playing = false;
    playBtn.setAttribute('aria-pressed', 'false');
    playBtn.classList.remove('is-on');
    stateEl.textContent = 'Без звука. Приборы читают трек и так.';
  }
  async function play() {
    if (!track) return;
    ctx ??= new AudioContext({ latencyHint: 'interactive' });
    await ctx.resume();
    const from = pos();
    const buf = ctx.createBuffer(2, track.l.length, track.rate);
    buf.copyToChannel(track.l, 0);
    buf.copyToChannel(track.r, 1);
    gain ??= (() => { const g = ctx!.createGain(); g.gain.value = 0.8; g.connect(ctx!.destination); return g; })();
    node = ctx.createBufferSource();
    node.buffer = buf;
    node.loop = true;
    node.connect(gain);
    node.start(0, from);
    base = from; t0 = ctx.currentTime;
    playing = true;
    playBtn.setAttribute('aria-pressed', 'true');
    playBtn.classList.add('is-on');
    stateEl.textContent = 'Играет. Громкость у вас на устройстве.';
  }
  function toggle() {
    if (playing) { const p = pos(); stop(); base = p; t0 = performance.now() / 1000; } else void play();
  }
  playBtn.addEventListener('click', toggle);
  resetBtn.addEventListener('click', () => { loudness.reset(); mHist.length = 0; peaks.fill(0); });
  strip.addEventListener('pointerdown', (e) => {
    const r = strip.getBoundingClientRect();
    const to = ((e.clientX - r.left) / r.width) * LOOP;
    if (playing) { stop(); base = to; void play(); } else { base = to; t0 = performance.now() / 1000; }
    last = Math.floor(to * (track?.rate ?? 44100)) % (track?.l.length ?? 1);
  });

  new IntersectionObserver((e) => {
    visible = e[0].isIntersecting;
    if (!visible && playing) { const p = pos(); stop(); base = p; t0 = performance.now() / 1000; }
    if (visible && !track) void load();
  }, { rootMargin: '15% 0px' }).observe(root);

  async function load() {
    track = await renderTrack();
    loudness = new LoudnessMeter(track.rate);
    envelope = buildEnvelope(track);
    base = reduced ? 7.5 : 0;
    t0 = performance.now() / 1000;
    last = Math.floor(base * track.rate);
    if (reduced) {
      // One reading instead of motion: fast-forward the meters to 12 s and draw them once.
      for (let i = 0; i < 12 * track.rate; i++) loudness.add(track.l[(Math.floor(2 * track.rate) + i) % track.l.length], track.r[(Math.floor(2 * track.rate) + i) % track.l.length]);
    }
    root.classList.add('is-ready');
    stateEl.textContent = reduced ? 'Один замер. Play запускает трек.' : 'Без звука. Приборы читают трек и так.';
    tick(performance.now() / 1000, 16);
  }
  gsap.ticker.add((time, dt) => {
    if (reduced && !playing) return;
    tick(time, dt);
  });
  stateEl.textContent = 'Трек готовится…';
}
