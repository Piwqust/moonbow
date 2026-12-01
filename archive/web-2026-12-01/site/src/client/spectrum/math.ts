// The player's own numbers (src/video/Scopes.cpp), so the instruments on the page agree with the ones in
// Moonbow: BT.709 luma and colour difference, the colour bars' targets, the vectorscope's reach, the CIE 1931
// spectral locus and the primaries of the three gamuts.

export const KR = 0.2126;
export const KB = 0.0722;
export const KG = 1 - KR - KB;
export const SKIN_LINE_DEG = 123; // the I axis, from +Cb
export const VECTOR_REACH = 0.9; // 0.5 of chroma reaches this share of the half side at zoom 1

export const luma = (r: number, g: number, b: number) => KR * r + KG * g + KB * b;
export function ycc(r: number, g: number, b: number) {
  const y = luma(r, g, b);
  return { y, cb: (b - y) / (2 * (1 - KB)), cr: (r - y) / (2 * (1 - KR)) };
}
export function fromYcc(y: number, cb: number, cr: number): [number, number, number] {
  const r = y + 2 * (1 - KR) * cr;
  const b = y + 2 * (1 - KB) * cb;
  return [r, (y - KR * r - KB * b) / KG, b];
}

// The six targets of colour bars, at a level (0.75 or 1).
export const BARS: { name: string; r: number; g: number; b: number }[] = [
  { name: 'R', r: 1, g: 0, b: 0 },
  { name: 'Mg', r: 1, g: 0, b: 1 },
  { name: 'B', r: 0, g: 0, b: 1 },
  { name: 'Cy', r: 0, g: 1, b: 1 },
  { name: 'G', r: 0, g: 1, b: 0 },
  { name: 'Yl', r: 1, g: 1, b: 0 },
];
export const barTarget = (i: number, level: number) => {
  const c = BARS[i];
  const { cb, cr } = ycc(c.r * level, c.g * level, c.b * level);
  return { name: c.name, cb, cr };
};

// --- CIE 1931 -------------------------------------------------------------------------------------
export const LOCUS: [number, number][] = [
  [0.1741, 0.005], [0.1738, 0.0049], [0.1733, 0.0048], [0.1726, 0.0048], [0.1714, 0.0051], [0.1689, 0.0069],
  [0.1644, 0.0109], [0.1566, 0.0177], [0.144, 0.0297], [0.1241, 0.0578], [0.0913, 0.1327], [0.0454, 0.295],
  [0.0235, 0.4127], [0.0082, 0.5384], [0.0039, 0.6548], [0.0139, 0.7502], [0.0389, 0.812], [0.0743, 0.8338],
  [0.1142, 0.8262], [0.1547, 0.8059], [0.2296, 0.7543], [0.3016, 0.6923], [0.3731, 0.6245], [0.4441, 0.5547],
  [0.5125, 0.4866], [0.5752, 0.4242], [0.627, 0.3725], [0.6658, 0.334], [0.6915, 0.3083], [0.7079, 0.292],
  [0.719, 0.2809], [0.726, 0.274], [0.73, 0.27], [0.732, 0.268], [0.7334, 0.2666], [0.7344, 0.2656], [0.7347, 0.2653],
];
export const LOCUS_NM = [380, 390, 400, 410, 420, 430, 440, 450, 460, 470, 480, 490, 495, 500, 505, 510, 515, 520, 525,
  530, 540, 550, 560, 570, 580, 590, 600, 610, 620, 630, 640, 650, 660, 670, 680, 690, 700];
export const D65: [number, number] = [0.3127, 0.329];
export const GAMUTS = [
  { id: '709', label: '709', color: 'rgba(255,255,255,0.95)', rgb: [[0.64, 0.33], [0.3, 0.6], [0.15, 0.06]] },
  { id: 'P3', label: 'P3', color: 'rgba(240,190,80,0.9)', rgb: [[0.68, 0.32], [0.265, 0.69], [0.15, 0.06]] },
  { id: '2020', label: '2020', color: 'rgba(90,210,200,0.9)', rgb: [[0.708, 0.292], [0.17, 0.797], [0.131, 0.046]] },
] as const;
export const CIE_X = 0.8;
export const CIE_Y = 0.9;

/** Where a chromaticity lands in a square of side `size` (Scopes.cpp CiePos). */
export function ciePos(x: number, y: number, size: number): [number, number] {
  const scale = size / Math.max(CIE_X, CIE_Y);
  return [x * scale + (size - CIE_X * scale) / 2, size - y * scale - (size - CIE_Y * scale) / 2];
}

/** A wavelength as a colour, for drawing the locus (a plain approximation, for the outline only). */
export function wavelengthColor(nm: number, alpha = 1): string {
  let r = 0, g = 0, b = 0;
  if (nm < 440) { r = (440 - nm) / 60; b = 1; }
  else if (nm < 490) { g = (nm - 440) / 50; b = 1; }
  else if (nm < 510) { g = 1; b = (510 - nm) / 20; }
  else if (nm < 580) { r = (nm - 510) / 70; g = 1; }
  else if (nm < 645) { r = 1; g = (645 - nm) / 65; }
  else { r = 1; }
  const f = nm < 420 ? 0.4 + 0.6 * ((nm - 380) / 40) : nm > 700 ? 0.5 : 1;
  const c = (v: number) => Math.round(255 * Math.pow(Math.max(0, v) * f, 0.8));
  return `rgba(${c(r)},${c(g)},${c(b)},${alpha})`;
}

// --- numbers of a frame ---------------------------------------------------------------------------
export type Stats = { yMin: number; yAvg: number; yMax: number; clipped: number; crushed: number; avg: [number, number, number] };

/** Stats of an RGBA sample (0..255): luma min, mean, max (0..1), the share clipped and crushed. */
export function statsOf(data: Uint8ClampedArray): Stats {
  let min = 1, max = 0, sum = 0, clip = 0, crush = 0, r = 0, g = 0, b = 0;
  const n = data.length / 4;
  for (let i = 0; i < data.length; i += 4) {
    const R = data[i] / 255, G = data[i + 1] / 255, B = data[i + 2] / 255;
    const y = luma(R, G, B);
    if (y < min) min = y;
    if (y > max) max = y;
    sum += y; r += R; g += G; b += B;
    if (R >= 0.99 || G >= 0.99 || B >= 0.99) clip++;
    if (R <= 0.01 || G <= 0.01 || B <= 0.01) crush++;
  }
  return { yMin: min, yAvg: sum / n, yMax: max, clipped: clip / n, crushed: crush / n, avg: [r / n, g / n, b / n] };
}

/** The vectorscope zoom (1, 2 or 4) that keeps 99 % of the frame's chroma inside 80 % of the scope. */
export function pickZoom(data: Uint8ClampedArray): number {
  const radii: number[] = [];
  for (let i = 0; i < data.length; i += 16) {
    const { cb, cr } = ycc(data[i] / 255, data[i + 1] / 255, data[i + 2] / 255);
    radii.push(Math.hypot(cb, cr));
  }
  radii.sort((a, b) => a - b);
  const r99 = radii[Math.floor(radii.length * 0.99)] || 0;
  const reach = (0.5 * 0.8) / VECTOR_REACH; // chroma that fills 80 % of the half side at zoom 1
  return r99 * 4 <= reach ? 4 : r99 * 2 <= reach ? 2 : 1;
}
