// «Разложение кадра»: the page's pinned scene. One frame, five faces: the picture, the waveform, the RGB
// parade, the vectorscope and the CIE diagram. Scrolling pulls the frame through them; the same pixels fly
// from one instrument to the next. Everything runs on one clock (GSAP's ticker) and stops off screen.
import { gsap } from 'gsap';
import { createEngine, neutralGrade, type Engine, type Layout, type Rect } from './gl';
import { drawGrid, buildCieBackground } from './graticule';
import { loadFrameImage, makeSource, fromFile, refresh, type Source } from './frames';
import { frameStore } from './store';
import { frameNotes } from '../../data/site';

// p along the pinned scroll: where each stage holds, and where the frame moves from one to the next.
const HOLD: Rect4[] = [[0.22, 0.28], [0.38, 0.45], [0.55, 0.62], [0.72, 0.79], [0.88, 0.94]];
const MOVE: Rect4[] = [[0.28, 0.38], [0.45, 0.55], [0.62, 0.72], [0.79, 0.88], [0.94, 1.0]];
type Rect4 = [number, number];
const LAYOUT: Rect4 = [0.1, 0.22]; // the picture leaves the full-bleed poster for its place on the stage
const smooth = (a: number, b: number, v: number) => {
  const t = Math.min(1, Math.max(0, (v - a) / (b - a)));
  return t * t * (3 - 2 * t);
};
const lerp = (a: number, b: number, t: number) => a + (b - a) * t;
const lerpRect = (a: Rect, b: Rect, t: number): Rect => [lerp(a[0], b[0], t), lerp(a[1], b[1], t), lerp(a[2], b[2], t), lerp(a[3], b[3], t)];

type State = { from: number; to: number; t: number; step: number; mix: number };
export function stateAt(p: number): State {
  const mix = smooth(LAYOUT[0], LAYOUT[1], p);
  if (p < MOVE[0][0]) return { from: 0, to: 0, t: 0, step: 0, mix };
  for (let i = 0; i < 5; i++) {
    const [a, b] = MOVE[i];
    if (p >= a && p < b) {
      const t = (p - a) / (b - a);
      const to = (i + 1) % 5;
      return { from: i, to, t, step: t > 0.5 ? to : i, mix };
    }
    if (i < 4 && p >= b && p < MOVE[i + 1][0]) return { from: i + 1, to: i + 1, t: 0, step: i + 1, mix };
  }
  return { from: 0, to: 0, t: 0, step: 0, mix };
}

export function initScene(root: HTMLElement): { setFrame: (id: string) => void; goTo: (step: number) => void; ready: Promise<void> } | null {
  const html = document.documentElement;
  if (!html.classList.contains('motion')) return null;
  const pin = root.querySelector<HTMLElement>('[data-scene-pin]')!;
  const imgEl = root.querySelector<HTMLImageElement>('[data-scene-img]')!;
  const videoHost = root.querySelector<HTMLElement>('[data-scene-video]')!;
  const glCanvas = root.querySelector<HTMLCanvasElement>('[data-scene-gl]')!;
  const gridCanvas = root.querySelector<HTMLCanvasElement>('[data-scene-grid]')!;
  const stageEl = root.querySelector<HTMLElement>('[data-scene-stage]')!;
  const heroEl = root.querySelector<HTMLElement>('[data-scene-hero]')!;
  const copyEl = root.querySelector<HTMLElement>('[data-scene-copy]')!;
  const readout = root.querySelector<HTMLElement>('[data-scene-readout]')!;
  const noteEl = root.querySelector<HTMLElement>('[data-scene-note]')!;
  const stepEls = [...root.querySelectorAll<HTMLElement>('[data-step]')];
  const frameBtns = [...root.querySelectorAll<HTMLButtonElement>('[data-frame]')];
  const fileInput = root.querySelector<HTMLInputElement>('[data-frame-file]');
  const chaptersEl = root.querySelector<HTMLElement>('[data-scene-chapters]');
  const toolsEl = root.querySelector<HTMLElement>('[data-scene-tools]')!;

  let eng: Engine;
  try {
    eng = createEngine(glCanvas, { maxDpr: 1.5, maxPixels: 3.4e6 });
  } catch {
    html.classList.remove('motion');
    return null;
  }
  const grid = gridCanvas.getContext('2d')!;
  const mobile = () => matchMedia('(max-width: 760px)').matches;
  const total = () => (mobile() ? 56000 : 130000);
  const cieBg = buildCieBackground(512);
  const grade = neutralGrade();

  let vw = 0, vh = 0, dpr = 1;
  let stage: Rect = [0, 0, 0, 0];
  let src: Source | null = null;
  const cache = new Map<string, Source>();
  let dirty = true;
  let pTarget = 0, pShown = 0;
  let lastStep = -1, lastFrame = '';
  let layout: Layout | null = null;
  let cover: Rect = [0, 0, 1, 1], fit: Rect = [0, 0, 1, 1];
  let clock = 0;
  let statsAt = 0;

  // ---- geometry -------------------------------------------------------------------------------
  function measure() {
    const r = pin.getBoundingClientRect();
    vw = Math.round(r.width);
    vh = Math.round(r.height);
    const s = stageEl.getBoundingClientRect();
    stage = [s.left - r.left, s.top - r.top, s.width, s.height];
    eng.resize(vw, vh);
    dpr = Math.min(window.devicePixelRatio || 1, 2);
    gridCanvas.width = Math.round(vw * dpr);
    gridCanvas.height = Math.round(vh * dpr);
    gridCanvas.style.width = `${vw}px`;
    gridCanvas.style.height = `${vh}px`;
    place();
    dirty = true;
  }
  function place() {
    if (!src) return;
    const a = src.aspect;
    // Full bleed, the subject (moon and figure) kept in view on a narrow screen.
    const ch = Math.max(vh, vw / a), cw = ch * a;
    const fx = src.id === 'moonbow' ? 0.74 : 0.5;
    cover = [(vw - cw) * fx, (vh - ch) * 0.5, cw, ch];
    const fw = Math.min(stage[2], stage[3] * a), fh = fw / a;
    fit = [stage[0] + (stage[2] - fw) / 2, stage[1] + (stage[3] - fh) / 2, fw, fh];
    const m = mobile();
    const inl = m ? 34 : 58, top = m ? 22 : 30;
    const wf: Rect = [stage[0] + inl, stage[1] + top, stage[2] - inl - 4, stage[3] - top - 6];
    const side = Math.min(stage[2], stage[3] - top) - 6;
    const cx = stage[0] + stage[2] / 2, cy = stage[1] + top + (stage[3] - top) / 2;
    layout = { pic: cover, wf, pd: wf, vec: [cx, cy, side], cie: [cx, cy, side], zoom: src.zoom };
    imgEl.style.width = `${cover[2]}px`;
    imgEl.style.height = `${cover[3]}px`;
  }

  // ---- frames ---------------------------------------------------------------------------------
  async function getSource(id: string): Promise<Source> {
    const hit = cache.get(id);
    if (hit) return hit;
    const label = id === 'moonbow' ? 'Лунная радуга' : 'Маяк';
    const img = await loadFrameImage(id, id === 'moonbow' ? imgEl : null);
    const s = makeSource(id, label, img, img.currentSrc || img.src, total());
    cache.set(id, s);
    return s;
  }
  function useSource(s: Source) {
    src = s;
    frameStore.set(s);
    eng.setSample(s.sample, s.cols, s.rows);
    imgEl.hidden = !!s.video;
    videoHost.replaceChildren();
    videoHost.hidden = !s.video;
    if (s.video) {
      s.video.className = 'scene__video';
      videoHost.appendChild(s.video);
    } else if (imgEl.getAttribute('src') !== s.url && imgEl.currentSrc !== s.url) {
      imgEl.src = s.url;
    }
    imgEl.alt = s.id === 'own' ? 'Ваш кадр' : imgEl.alt;
    frameBtns.forEach((b) => b.setAttribute('aria-pressed', String(b.dataset.frame === s.id)));
    noteEl.textContent = frameNotes[s.id] ?? '';
    lastStep = -1;
    place();
    dirty = true;
  }
  async function setFrame(id: string) {
    try {
      useSource(await getSource(id));
    } catch {
      /* keep the frame that is showing */
    }
  }
  async function takeFile(file: File | undefined) {
    if (!file || !(file.type.startsWith('image/') || file.type.startsWith('video/'))) return;
    try {
      const s = await fromFile(file, total());
      cache.set('own', s);
      useSource(s);
      goTo(1);
    } catch {
      noteEl.textContent = 'Этот файл браузер открыть не смог. Попробуйте JPEG, PNG или MP4.';
    }
  }
  frameBtns.forEach((b) => b.addEventListener('click', () => setFrame(b.dataset.frame!)));
  fileInput?.addEventListener('change', () => takeFile(fileInput.files?.[0]));
  root.addEventListener('dragover', (e) => { e.preventDefault(); root.classList.add('is-drop'); });
  root.addEventListener('dragleave', (e) => { if (e.target === root) root.classList.remove('is-drop'); });
  root.addEventListener('drop', (e) => { e.preventDefault(); root.classList.remove('is-drop'); takeFile(e.dataTransfer?.files?.[0]); });

  // ---- text -----------------------------------------------------------------------------------
  const pct = (v: number) => `${(v * 100).toFixed(v < 0.1 ? 1 : 0).replace('.', ',')} %`;
  const n10 = (v: number) => String(Math.round(v * 1023));
  function setReadout(step: number) {
    if (!src) return;
    const s = src.stats;
    const t = [
      `${src.w}×${src.h} · ${src.cols * src.rows} точек · Rec.709`,
      `яркость: мин ${n10(s.yMin)} · средняя ${n10(s.yAvg)} · макс ${n10(s.yMax)} из 1023 · обрезаны света ${pct(s.clipped)} · тени ${pct(s.crushed)}`,
      `средний цвет: R ${n10(s.avg[0])} · G ${n10(s.avg[1])} · B ${n10(s.avg[2])} из 1023`,
      `вектороскоп ${src.zoom}× · угол — оттенок, радиус — насыщенность · линия — тон кожи`,
      `охваты: Rec.709, P3, Rec.2020 · D65 — белая точка`,
    ];
    readout.textContent = t[step] ?? '';
  }
  function setStep(step: number) {
    if (step === lastStep) return;
    lastStep = step;
    stepEls.forEach((el, i) => {
      const on = i === step;
      el.classList.toggle('is-active', on);
      el.toggleAttribute('data-active', on);
      el.querySelector('button')?.setAttribute('aria-current', on ? 'step' : 'false');
    });
    setReadout(step);
  }

  // ---- the clock ------------------------------------------------------------------------------
  function goTo(step: number) {
    const r = root.getBoundingClientRect();
    const span = r.height - vh;
    const p = (HOLD[step][0] + HOLD[step][1]) / 2;
    window.scrollTo({ top: window.scrollY + r.top + p * span, behavior: 'smooth' });
  }
  stepEls.forEach((el, i) => el.querySelector('button')?.addEventListener('click', () => goTo(i)));

  let visible = true;
  new IntersectionObserver((e) => { visible = e[0].isIntersecting; if (visible) dirty = true; }, { rootMargin: '10% 0px' }).observe(root);
  new ResizeObserver(() => { measure(); }).observe(pin);

  function tick(_: number, dt: number) {
    if (!visible || !src || !layout) return;
    clock += dt / 1000;
    const r = root.getBoundingClientRect();
    const span = Math.max(1, r.height - vh);
    pTarget = Math.min(1, Math.max(0, -r.top / span));
    const d = pTarget - pShown;
    if (Math.abs(d) > 0.00015) {
      pShown += d * (1 - Math.exp(-dt / 1000 * 11));
      dirty = true;
    } else pShown = pTarget;
    const st = stateAt(pShown);
    const resting = st.from === 0 && st.to === 0;
    // The slit: every 9 s it crosses the frame in 4.5 s, lifting the pixels under it toward their waveform.
    let scan = -1;
    if (resting && !src.video) {
      const phase = (clock % 9) / 4.5;
      if (phase < 1) scan = -0.08 + phase * 1.16;
    }
    if (src.video && visible) {
      refresh(src, false);
      eng.updateSample(src.sample);
      if (clock - statsAt > 0.3) { statsAt = clock; refresh(src, true); layout.zoom = src.zoom; setReadout(lastStep); }
      dirty = true;
    }
    if (!dirty && scan < 0) {
      return;
    }
    dirty = false;

    // Chrome: the headline leaves, the list arrives.
    const hero = smooth(0.02, 0.12, pShown);
    heroEl.style.opacity = String(1 - hero);
    heroEl.style.transform = `translate3d(0, ${(-hero * 36).toFixed(1)}px, 0)`;
    heroEl.style.visibility = hero >= 1 ? 'hidden' : 'visible';
    const copy = smooth(0.12, 0.22, pShown);
    copyEl.style.opacity = String(copy);
    copyEl.style.visibility = copy <= 0 ? 'hidden' : 'visible';
    if (chaptersEl) chaptersEl.style.opacity = String(1 - smooth(0.0, 0.07, pShown));
    readout.style.opacity = String(smooth(0.2, 0.26, pShown));
    toolsEl.style.opacity = String(copy);
    toolsEl.style.visibility = copy <= 0 ? 'hidden' : 'visible';
    setStep(st.step);

    // The picture: the page's own <img> while it is at rest, the points once it moves.
    const pic = lerpRect(cover, fit, st.mix);
    layout.pic = pic;
    const el = src.video ? videoHost : imgEl;
    const k = pic[2] / cover[2];
    el.style.transform = `translate3d(${pic[0].toFixed(2)}px, ${pic[1].toFixed(2)}px, 0) scale(${k.toFixed(5)})`;
    let picFade = 0;
    if (st.from === 0 && st.to !== 0) picFade = smooth(0, 0.05, st.t);
    else if (st.to === 0 && st.from !== 0) picFade = 1 - smooth(0.95, 1, st.t);
    else if (st.from !== 0 && st.to !== 0) picFade = 1;
    el.style.opacity = String(Math.min(1, Math.max(0, 1 - picFade * 1.001)));

    eng.clear();
    const idle: Rect = [0, vh * 0.1, vw, vh * 0.5];
    eng.drawPoints(layout, { from: st.from, to: st.to, t: st.t, spread: 0.9, swirl: mobile() ? 18 : 34, scan, scanW: 0.045, idle, picFade }, grade);

    // The scales under the traces.
    grid.setTransform(dpr, 0, 0, dpr, 0, 0);
    grid.clearRect(0, 0, vw, vh);
    const g = smooth(0.12, 0.88, st.t);
    const o = { zoom: src.zoom, compact: mobile() };
    drawGrid(grid, st.from, layout, st.from === st.to ? 1 : 1 - g, o, cieBg);
    if (st.to !== st.from) drawGrid(grid, st.to, layout, g, o, cieBg);
  }

  gsap.ticker.add(tick);

  const initial = async () => {
    await document.fonts?.ready;
    await setFrame('moonbow');
    measure();
    root.classList.add('is-ready');
    // The other frame in the background, so the switch is instant.
    const later = (window as unknown as { requestIdleCallback?: (f: () => void) => void }).requestIdleCallback ?? ((f: () => void) => setTimeout(f, 1200));
    later(() => { getSource('lighthouse').catch(() => undefined); });
  };
  return { setFrame, goTo, ready: initial() };
}
