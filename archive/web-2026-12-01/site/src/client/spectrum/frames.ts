// Frames the instruments can read: the two on the page, and whatever the visitor drops. A source keeps the
// full picture, a small sample the points read, and the numbers of that sample. Nothing leaves the page.
import { statsOf, pickZoom, type Stats } from './math';

export type Source = {
  id: string;
  label: string;
  w: number;
  h: number;
  aspect: number;
  full: HTMLImageElement | HTMLVideoElement | HTMLCanvasElement;
  url: string; // what the page's own <img> shows (empty for a video)
  video: HTMLVideoElement | null;
  sample: HTMLCanvasElement;
  cols: number;
  rows: number;
  stats: Stats;
  zoom: number;
};

/** Grid size of the sample: about `total` points at the frame's own aspect. */
export function gridFor(aspect: number, total: number) {
  const cols = Math.max(8, Math.round(Math.sqrt(total * aspect)));
  return { cols, rows: Math.max(8, Math.round(cols / aspect)) };
}

function readable(source: CanvasImageSource, w: number, h: number): boolean {
  try {
    const c = document.createElement('canvas');
    c.width = c.height = 1;
    const g = c.getContext('2d', { willReadFrequently: true })!;
    g.drawImage(source, 0, 0, w, h, 0, 0, 1, 1);
    g.getImageData(0, 0, 1, 1);
    return true;
  } catch {
    return false;
  }
}

/** The base of the site's assets: next to the script, so it also works when the page is opened from disk. */
function base(): string {
  const s = document.querySelector<HTMLScriptElement>('script[src*="site.js"]');
  return s ? s.src.replace(/assets\/site\.js.*$/, '') : '/';
}

declare global {
  interface Window { __mbFrames?: Record<string, string> }
}

let framesScript: Promise<void> | null = null;
function loadFramesScript(): Promise<void> {
  framesScript ??= new Promise((resolve) => {
    const el = document.createElement('script');
    el.src = `${base()}assets/frames.js`;
    el.onload = () => resolve();
    el.onerror = () => resolve();
    document.head.appendChild(el);
  });
  return framesScript;
}

/** A frame of the site (public/frames/<id>.jpg). From disk the picture comes as a data URI, or the canvas would be tainted. */
export async function loadFrameImage(id: string, existing?: HTMLImageElement | null): Promise<HTMLImageElement> {
  const attempt = async (src: string, reuse?: HTMLImageElement | null) => {
    const img = reuse && reuse.currentSrc === src ? reuse : new Image();
    if (img !== reuse) img.src = src;
    await img.decode();
    return img;
  };
  const url = `${base()}frames/${id}.jpg`;
  let img: HTMLImageElement;
  try {
    img = await attempt(existing?.currentSrc || url, existing);
  } catch {
    img = await attempt(url);
  }
  if (readable(img, img.naturalWidth, img.naturalHeight)) return img;
  await loadFramesScript();
  const data = window.__mbFrames?.[id];
  if (!data) throw new Error('frame is not readable');
  return attempt(data);
}

export function makeSource(id: string, label: string, full: Source['full'], url: string, total: number): Source {
  const video = full instanceof HTMLVideoElement ? full : null;
  const isImg = full instanceof HTMLImageElement;
  const w = video ? video.videoWidth : isImg ? full.naturalWidth : (full as HTMLCanvasElement).width;
  const h = video ? video.videoHeight : isImg ? full.naturalHeight : (full as HTMLCanvasElement).height;
  const aspect = w / h;
  const { cols, rows } = gridFor(aspect, total);
  const sample = document.createElement('canvas');
  sample.width = cols;
  sample.height = rows;
  const src: Source = { id, label, w, h, aspect, full, url, video, sample, cols, rows, stats: { yMin: 0, yAvg: 0, yMax: 0, clipped: 0, crushed: 0, avg: [0, 0, 0] }, zoom: 1 };
  refresh(src, true);
  return src;
}

/** Redraws the sample from the frame (a video moves); numbers only when asked, they cost a read-back. */
export function refresh(src: Source, withStats: boolean) {
  const g = src.sample.getContext('2d', { willReadFrequently: true })!;
  g.imageSmoothingEnabled = true;
  g.imageSmoothingQuality = 'high';
  g.drawImage(src.full, 0, 0, src.cols, src.rows);
  if (withStats) {
    const data = g.getImageData(0, 0, src.cols, src.rows).data;
    src.stats = statsOf(data);
    src.zoom = pickZoom(data);
  }
}

export const isVideo = (f: File) => f.type.startsWith('video/');

/** A picture or a video the visitor chose. Read here, never uploaded. */
export async function fromFile(file: File, total: number): Promise<Source> {
  const url = URL.createObjectURL(file);
  if (isVideo(file)) {
    const v = document.createElement('video');
    v.muted = true;
    v.loop = true;
    v.playsInline = true;
    v.src = url;
    await new Promise<void>((ok, bad) => {
      v.onloadeddata = () => ok();
      v.onerror = () => bad(new Error('video'));
    });
    await v.play().catch(() => undefined);
    return makeSource('own', 'Ваш кадр', v, '', total);
  }
  const img = new Image();
  img.src = url;
  await img.decode();
  return makeSource('own', 'Ваш кадр', img, url, total);
}
