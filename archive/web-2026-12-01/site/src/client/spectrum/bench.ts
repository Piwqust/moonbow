// The colorist's bench: the frame, graded with the player's own maths (moonbow-grade.glsl), next to the
// waveform and the vectorscope of the graded picture. Wheels, three sliders, the player's three starter
// looks and its colorist views. A divider shows the frame before and after.
import { gsap } from 'gsap';
import { createEngine, neutralGrade, type Engine, type Grade, type Layout, type Rect, type View } from './gl';
import { drawGrid } from './graticule';
import { fromYcc, ycc } from './math';
import { frameStore } from './store';
import { loadFrameImage, makeSource } from './frames';

type Wheel = { r: number; g: number; b: number; y: number };
type Params = {
  lift: Wheel; gamma: Wheel; gain: Wheel;
  contrast: number; sat: number; temp: number; tint: number;
  curve: number[]; // 17 samples
};
const ID_CURVE = Array.from({ length: 17 }, (_, i) => i / 16);
const W0 = (): Wheel => ({ r: 0, g: 0, b: 0, y: 0 });
const neutral = (): Params => ({ lift: W0(), gamma: W0(), gain: W0(), contrast: 1, sat: 1, temp: 0, tint: 0, curve: ID_CURVE.slice() });

/** The player's SampleCurve (src/video/Grade.cpp): Fritsch-Carlson through the points, 17 samples. */
function sampleCurve(text: string): number[] {
  const pts = text.split(';').map((p) => p.split(',').map(Number) as [number, number]).sort((a, b) => a[0] - b[0]);
  const n = pts.length;
  const d: number[] = [], m: number[] = new Array(n);
  for (let i = 0; i + 1 < n; i++) d[i] = (pts[i + 1][1] - pts[i][1]) / (pts[i + 1][0] - pts[i][0]);
  m[0] = d[0]; m[n - 1] = d[n - 2];
  for (let i = 1; i + 1 < n; i++) m[i] = d[i - 1] * d[i] <= 0 ? 0 : (d[i - 1] + d[i]) / 2;
  for (let i = 0; i + 1 < n; i++) {
    if (d[i] === 0) { m[i] = m[i + 1] = 0; continue; }
    const a = m[i] / d[i], b = m[i + 1] / d[i], s = a * a + b * b;
    if (s > 9) { const t = 3 / Math.sqrt(s); m[i] = t * a * d[i]; m[i + 1] = t * b * d[i]; }
  }
  return Array.from({ length: 17 }, (_, k) => {
    const x = k / 16;
    let y: number;
    if (x <= pts[0][0]) y = pts[0][1];
    else if (x >= pts[n - 1][0]) y = pts[n - 1][1];
    else {
      let i = 0;
      while (i + 2 < n && x > pts[i + 1][0]) i++;
      const h = pts[i + 1][0] - pts[i][0], t = (x - pts[i][0]) / h, t2 = t * t, t3 = t2 * t;
      y = (2 * t3 - 3 * t2 + 1) * pts[i][1] + (t3 - 2 * t2 + t) * h * m[i] + (-2 * t3 + 3 * t2) * pts[i + 1][1] + (t3 - t2) * h * m[i + 1];
    }
    return Math.min(1, Math.max(0, y));
  });
}

// The player's starter looks (src/app/player/GradeView.cpp): wheels as "r,g,b,y".
const wheel = (r: number, g: number, b: number, y: number): Wheel => ({ r, g, b, y });
const LOOKS: Record<string, Partial<Params> & { curveText?: string }> = {
  none: {},
  clean: { contrast: 1.12, sat: 1.06, curveText: '0,0;0.25,0.22;0.75,0.78;1,1' },
  warm: { lift: wheel(0, 0.008, 0.015, 0), gamma: wheel(0.01, 0, -0.01, 0), gain: wheel(0.025, 0.01, -0.02, 0), contrast: 1.08, sat: 0.94, temp: 14, curveText: '0,0.02;0.25,0.23;0.75,0.77;1,0.97' },
  cool: { lift: wheel(-0.01, 0.005, 0.02, 0.02), gain: wheel(-0.01, 0.005, 0.015, 0), contrast: 0.95, sat: 0.88, temp: -12, tint: -4, curveText: '0,0.04;0.3,0.3;0.75,0.74;1,0.94' },
};

const RIM = { lift: 0.15, gamma: 0.15, gain: 0.3 } as const;
const MASTER = { lift: 0.25, gamma: 0.25, gain: 0.5 } as const;
const HUE = (cb: number, cr: number) => {
  const a = Math.atan2(cr, cb);
  return `hsl(${((a * 180) / Math.PI + 360) % 360} 90% 62%)`;
};

export function initBench(root: HTMLElement) {
  const html = document.documentElement;
  const glCanvas = root.querySelector<HTMLCanvasElement>('[data-bench-gl]')!;
  const gridCanvas = root.querySelector<HTMLCanvasElement>('[data-bench-grid]')!;
  const screen = root.querySelector<HTMLElement>('[data-bench-screen]')!;
  const handle = root.querySelector<HTMLElement>('[data-bench-handle]')!;
  const wheelEls = [...root.querySelectorAll<HTMLElement>('[data-wheel]')];
  const sliders = [...root.querySelectorAll<HTMLInputElement>('[data-slider]')];
  const lookBtns = [...root.querySelectorAll<HTMLButtonElement>('[data-look]')];
  const viewBtns = [...root.querySelectorAll<HTMLButtonElement>('[data-view]')];
  const labelBefore = root.querySelector<HTMLElement>('[data-before]')!;
  const labelAfter = root.querySelector<HTMLElement>('[data-after]')!;

  let eng: Engine;
  try {
    eng = createEngine(glCanvas, { maxDpr: 1.5, maxPixels: 2.6e6 });
  } catch {
    root.classList.add('is-static');
    return;
  }
  const grid = gridCanvas.getContext('2d')!;
  const reduced = !html.classList.contains('motion');
  const P = neutral();
  let view: View = 'none';
  let split = 0.5;
  let layout: Layout | null = null;
  let aspect = 16 / 9;
  let w = 0, h = 0, picH = 0, dpr = 1;
  let dirty = true;
  let visible = false;
  let ready = false;
  let clock = 0;
  let zoom = 1;

  function toGrade(): Grade {
    const g = neutralGrade();
    const vec = (wh: Wheel): [number, number, number] => [wh.r + wh.y, wh.g + wh.y, wh.b + wh.y];
    g.lift = vec(P.lift); g.gamma = vec(P.gamma); g.gain = vec(P.gain);
    g.contrast = P.contrast; g.sat = P.sat; g.temp = P.temp / 100; g.tint = P.tint / 100;
    const identity = P.curve.every((v, i) => Math.abs(v - i / 16) < 1e-4);
    g.curve = identity ? null : P.curve;
    return g;
  }

  // ---- geometry ----------------------------------------------------------------------------
  function measure() {
    const r = screen.getBoundingClientRect();
    w = Math.round(r.width);
    picH = Math.round(w / aspect);
    const compact = w < 560;
    const scopeH = compact ? 150 : Math.min(240, Math.round(w * 0.27));
    h = picH + 22 + scopeH + 30;
    screen.style.height = `${h}px`;
    eng.resize(w, h);
    dpr = Math.min(window.devicePixelRatio || 1, 2);
    gridCanvas.width = Math.round(w * dpr);
    gridCanvas.height = Math.round(h * dpr);
    gridCanvas.style.width = `${w}px`;
    gridCanvas.style.height = `${h}px`;
    const top = picH + 44;
    const wfW = Math.round(w * (compact ? 0.56 : 0.6));
    const wf: Rect = [compact ? 30 : 44, top, wfW - (compact ? 36 : 54), scopeH - 14];
    const vs = scopeH - 14;
    const vec: [number, number, number] = [w - vs / 2 - 2, top + vs / 2, vs];
    layout = { pic: [0, 0, w, picH], wf, pd: wf, vec, cie: vec, zoom };
    positionHandle();
    dirty = true;
  }
  function positionHandle() {
    handle.style.left = `${split * 100}%`;
    handle.style.height = `${picH}px`;
    handle.setAttribute('aria-valuenow', String(Math.round(split * 100)));
    labelBefore.style.opacity = split > 0.12 ? '1' : '0';
    labelAfter.style.opacity = split < 0.88 ? '1' : '0';
    labelAfter.style.left = `${Math.max(split * 100, 0)}%`;
  }

  // ---- the frame ---------------------------------------------------------------------------
  frameStore.subscribe((s) => {
    aspect = s.aspect;
    zoom = s.zoom;
    eng.setSample(s.sample, s.cols, s.rows);
    eng.setFull(s.full);
    ready = true;
    measure();
  });
  void loadFrameImage; void makeSource;

  // ---- controls ----------------------------------------------------------------------------
  function drawWheel(el: HTMLElement) {
    const key = el.dataset.wheel as 'lift' | 'gamma' | 'gain';
    const cv = el.querySelector('canvas')!;
    const size = cv.clientWidth || 120;
    const d = Math.min(window.devicePixelRatio || 1, 2);
    if (cv.width !== Math.round(size * d)) { cv.width = cv.height = Math.round(size * d); }
    const g = cv.getContext('2d')!;
    g.setTransform(d, 0, 0, d, 0, 0);
    g.clearRect(0, 0, size, size);
    const c = size / 2, R = c - 2;
    g.fillStyle = '#08090c';
    g.beginPath(); g.arc(c, c, R, 0, Math.PI * 2); g.fill();
    g.lineWidth = 4;
    for (let i = 0; i < 96; i++) {
      const a0 = (i / 96) * Math.PI * 2, a1 = ((i + 1.2) / 96) * Math.PI * 2;
      g.strokeStyle = HUE(Math.cos(a0 + 0.03), -Math.sin(a0 + 0.03));
      g.beginPath(); g.arc(c, c, R - 3, -a1, -a0); g.stroke();
    }
    g.strokeStyle = 'rgba(238,241,246,0.12)'; g.lineWidth = 1;
    g.beginPath(); g.arc(c, c, R * 0.5, 0, Math.PI * 2); g.stroke();
    g.beginPath(); g.moveTo(c - R + 10, c); g.lineTo(c + R - 10, c); g.moveTo(c, c - R + 10); g.lineTo(c, c + R - 10); g.stroke();
    const wv = P[key];
    const { cb, cr } = ycc(wv.r, wv.g, wv.b);
    const rim = RIM[key], reach = R - 8;
    let px = c + (cb / rim) * reach, py = c - (cr / rim) * reach;
    const len = Math.hypot(px - c, py - c);
    if (len > reach) { px = c + ((px - c) / len) * reach; py = c + ((py - c) / len) * reach; }
    const moved = Math.hypot(px - c, py - c) > 0.5;
    if (moved) { g.strokeStyle = 'rgba(255,255,255,0.5)'; g.lineWidth = 1.5; g.beginPath(); g.moveTo(c, c); g.lineTo(px, py); g.stroke(); }
    g.fillStyle = moved ? HUE(cb, cr) : '#cfd2d9';
    g.beginPath(); g.arc(px, py, 6, 0, Math.PI * 2); g.fill();
    g.strokeStyle = 'rgba(255,255,255,0.9)'; g.lineWidth = 1.5; g.stroke();
    const master = el.querySelector<HTMLInputElement>('input')!;
    master.value = String(wv.y);
  }
  function drawWheels() { wheelEls.forEach(drawWheel); }

  wheelEls.forEach((el) => {
    const key = el.dataset.wheel as 'lift' | 'gamma' | 'gain';
    const cv = el.querySelector('canvas')!;
    const master = el.querySelector<HTMLInputElement>('input')!;
    const move = (e: PointerEvent) => {
      const r = cv.getBoundingClientRect();
      const c = r.width / 2, reach = c - 2 - 8;
      let dx = e.clientX - r.left - c, dy = e.clientY - r.top - c;
      const len = Math.hypot(dx, dy);
      if (len > reach) { dx *= reach / len; dy *= reach / len; }
      if (Math.hypot(dx, dy) < 3) dx = dy = 0;
      const [rr, gg, bb] = fromYcc(0, (dx / reach) * RIM[key], (-dy / reach) * RIM[key]);
      Object.assign(P[key], { r: rr, g: gg, b: bb });
      drawWheel(el); dirty = true; clearLook();
    };
    cv.addEventListener('pointerdown', (e) => { cv.setPointerCapture(e.pointerId); move(e); cv.onpointermove = move; });
    cv.addEventListener('pointerup', () => { cv.onpointermove = null; });
    cv.addEventListener('dblclick', () => { Object.assign(P[key], { r: 0, g: 0, b: 0 }); drawWheel(el); dirty = true; clearLook(); });
    master.min = String(-MASTER[key] * 2); master.max = String(MASTER[key] * 2); master.step = '0.005';
    master.addEventListener('input', () => { P[key].y = Number(master.value); dirty = true; clearLook(); });
    master.addEventListener('dblclick', () => { master.value = '0'; P[key].y = 0; dirty = true; });
    cv.tabIndex = 0;
    cv.setAttribute('role', 'img');
    cv.setAttribute('aria-label', `Колесо: ${el.dataset.label}. Тяните точку мышью, двойной щелчок сбрасывает`);
  });
  const field = { contrast: 'contrast', sat: 'sat', temp: 'temp' } as const;
  sliders.forEach((s) => {
    const k = field[s.dataset.slider as keyof typeof field];
    const out = s.parentElement!.querySelector<HTMLElement>('[data-out]');
    const show = () => { if (out) out.textContent = k === 'temp' ? String(Math.round(P.temp)) : P[k].toFixed(2).replace('.', ','); };
    s.addEventListener('input', () => { P[k] = Number(s.value); show(); dirty = true; clearLook(); });
    s.addEventListener('dblclick', () => { P[k] = k === 'temp' ? 0 : 1; s.value = String(P[k]); show(); dirty = true; });
    s.dataset.show = '1';
    (s as unknown as { _show: () => void })._show = show;
  });
  function syncSliders() {
    sliders.forEach((s) => {
      const k = field[s.dataset.slider as keyof typeof field];
      s.value = String(P[k]);
      (s as unknown as { _show: () => void })._show();
    });
  }

  let activeLook = 'warm';
  function clearLook() {
    activeLook = '';
    lookBtns.forEach((b) => b.setAttribute('aria-pressed', 'false'));
  }
  function applyLook(id: string, animate: boolean) {
    const L = LOOKS[id];
    const target = neutral();
    if (L.lift) target.lift = { ...L.lift };
    if (L.gamma) target.gamma = { ...L.gamma };
    if (L.gain) target.gain = { ...L.gain };
    if (L.contrast !== undefined) target.contrast = L.contrast;
    if (L.sat !== undefined) target.sat = L.sat;
    if (L.temp !== undefined) target.temp = L.temp;
    if (L.tint !== undefined) target.tint = L.tint;
    if (L.curveText) target.curve = sampleCurve(L.curveText);
    const from: Params = JSON.parse(JSON.stringify(P));
    const set = (k: number) => {
      for (const key of ['lift', 'gamma', 'gain'] as const) for (const c of ['r', 'g', 'b', 'y'] as const) P[key][c] = from[key][c] + (target[key][c] - from[key][c]) * k;
      for (const c of ['contrast', 'sat', 'temp', 'tint'] as const) P[c] = from[c] + (target[c] - from[c]) * k;
      P.curve = from.curve.map((v, i) => v + (target.curve[i] - v) * k);
      drawWheels(); syncSliders(); dirty = true;
    };
    activeLook = id;
    lookBtns.forEach((b) => b.setAttribute('aria-pressed', String(b.dataset.look === id)));
    if (!animate || reduced) { set(1); return; }
    const o = { k: 0 };
    gsap.to(o, { k: 1, duration: 0.55, ease: 'expo.out', onUpdate: () => set(o.k) });
  }
  lookBtns.forEach((b) => b.addEventListener('click', () => applyLook(b.dataset.look!, true)));
  viewBtns.forEach((b) => b.addEventListener('click', () => {
    view = b.dataset.view as View;
    viewBtns.forEach((x) => x.setAttribute('aria-pressed', String(x === b)));
    dirty = true;
  }));

  // The divider.
  const setSplit = (v: number) => { split = Math.min(1, Math.max(0, v)); positionHandle(); dirty = true; };
  const dragSplit = (e: PointerEvent) => setSplit((e.clientX - screen.getBoundingClientRect().left) / w);
  handle.addEventListener('pointerdown', (e) => { handle.setPointerCapture(e.pointerId); handle.onpointermove = dragSplit; });
  handle.addEventListener('pointerup', () => { handle.onpointermove = null; });
  handle.addEventListener('keydown', (e) => {
    if (e.key === 'ArrowLeft') { setSplit(split - 0.04); e.preventDefault(); }
    if (e.key === 'ArrowRight') { setSplit(split + 0.04); e.preventDefault(); }
  });
  screen.addEventListener('pointerdown', (e) => { if (e.target === glCanvas && e.offsetY < picH) { setSplit(e.offsetX / w); handle.focus({ preventScroll: true }); } });

  // ---- drawing -----------------------------------------------------------------------------
  new ResizeObserver(() => { if (ready) measure(); }).observe(screen);
  new IntersectionObserver((e) => {
    visible = e[0].isIntersecting;
    if (visible) { dirty = true; if (!introDone) intro(); }
  }, { rootMargin: '5% 0px' }).observe(root);
  let introDone = false;
  function intro() {
    introDone = true;
    if (reduced) return;
    // The divider sweeps across once, so the visitor sees what it does.
    split = 0.02; positionHandle();
    gsap.to({ v: 0.02 }, { v: 0.5, duration: 1.6, delay: 0.2, ease: 'expo.inOut', onUpdate() { setSplit((this.targets()[0] as { v: number }).v); } });
  }
  function render() {
    if (!layout || !ready) return;
    const g = toGrade();
    eng.clear();
    eng.drawQuad([0, 0, w, picH], g, view, split, Math.floor(clock * 60));
    const L = layout;
    eng.drawPoints(L, { from: 1, to: 1, t: 0, glow: [0.16, 0.16, 0.14, 0.14] }, g);
    eng.drawPoints(L, { from: 3, to: 3, t: 0, glow: [0.16, 0.16, 0.14, 0.14] }, g);
    grid.setTransform(dpr, 0, 0, dpr, 0, 0);
    grid.clearRect(0, 0, w, h);
    drawGrid(grid, 1, L, 1, { zoom, compact: w < 560 }, null);
    drawGrid(grid, 3, L, 1, { zoom, compact: true }, null);
  }
  gsap.ticker.add((_, dt) => {
    if (!visible) return;
    clock += dt / 1000;
    if (view === 'zebra') dirty = true;
    if (!dirty) return;
    dirty = false;
    render();
  });

  drawWheels();
  applyLook('warm', false);
  void activeLook;
}
