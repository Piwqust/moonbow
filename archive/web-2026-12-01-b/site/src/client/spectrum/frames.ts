import { statsOf, pickZoom, type Stats } from './math';

export type Source = {
  id: string;
  label: string;
  w: number;
  h: number;
  aspect: number;
  full: HTMLImageElement | HTMLCanvasElement;
  url: string;
  sample: HTMLCanvasElement;
  cols: number;
  rows: number;
  stats: Stats;
  zoom: number;
};

export function gridFor(aspect: number, total: number) {
  const cols = Math.max(8, Math.round(Math.sqrt(total * aspect)));
  return { cols, rows: Math.max(8, Math.round(cols / aspect)) };
}

export async function loadFrameImage(id: string): Promise<HTMLImageElement> {
  const img = new Image();
  img.decoding = 'async';
  img.src = `/frames/${id}.jpg`;
  await img.decode();
  return img;
}

export function makeSource(
  id: string,
  label: string,
  full: HTMLImageElement | HTMLCanvasElement,
  url: string,
  total: number,
): Source {
  const isImg = full instanceof HTMLImageElement;
  const w = isImg ? full.naturalWidth : full.width;
  const h = isImg ? full.naturalHeight : full.height;
  const aspect = w > 0 && h > 0 ? w / h : 16 / 9;
  const { cols, rows } = gridFor(aspect, total);
  const sample = document.createElement('canvas');
  sample.width = cols;
  sample.height = rows;
  const src: Source = {
    id,
    label,
    w,
    h,
    aspect,
    full,
    url,
    sample,
    cols,
    rows,
    stats: { yMin: 0, yAvg: 0, yMax: 0, clipped: 0, crushed: 0, avg: [0, 0, 0] },
    zoom: 1,
  };
  const g = sample.getContext('2d', { willReadFrequently: true })!;
  g.imageSmoothingEnabled = true;
  g.imageSmoothingQuality = 'high';
  g.drawImage(full, 0, 0, cols, rows);
  const data = g.getImageData(0, 0, cols, rows).data;
  src.stats = statsOf(data);
  src.zoom = pickZoom(data);
  return src;
}

export async function fromImageFile(file: File, total: number): Promise<Source> {
  const url = URL.createObjectURL(file);
  const img = new Image();
  img.src = url;
  await img.decode();
  return makeSource('own', file.name, img, url, total);
}
