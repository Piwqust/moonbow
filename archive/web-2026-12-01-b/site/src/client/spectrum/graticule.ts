// The scales under the traces, drawn on a canvas below the GPU's: lines, labels, the colour bars' targets,
// the skin line, the horseshoe. Same maths as Scopes.cpp, so a point lands on its scale where Moonbow's does.
import { BARS, GAMUTS, LOCUS, LOCUS_NM, D65, SKIN_LINE_DEG, VECTOR_REACH, barTarget, ciePos, wavelengthColor } from './math';
import type { Layout } from './gl';

const INK = '238,241,246';
const MIST = '#969ba6';
const FONT = '11px "Geist Mono", ui-monospace, Consolas, monospace';

export type GridOptions = { zoom: number; compact: boolean };

function panel(ctx: CanvasRenderingContext2D, x: number, y: number, w: number, h: number) {
  ctx.fillStyle = 'rgba(0,0,0,0.42)';
  ctx.fillRect(x, y, w, h);
  ctx.strokeStyle = `rgba(${INK},0.14)`;
  ctx.lineWidth = 1;
  ctx.strokeRect(x + 0.5, y + 0.5, w - 1, h - 1);
}
function label(ctx: CanvasRenderingContext2D, text: string, x: number, y: number, align: CanvasTextAlign = 'left', color = MIST) {
  ctx.font = FONT;
  ctx.textAlign = align;
  ctx.textBaseline = 'middle';
  ctx.fillStyle = color;
  ctx.fillText(text, x, y);
}
function scale(ctx: CanvasRenderingContext2D, x: number, y: number, w: number, h: number, every: number) {
  const levels = [0, 128, 256, 384, 512, 640, 768, 896, 1023];
  ctx.lineWidth = 1;
  levels.forEach((v, i) => {
    const yy = Math.round(y + (1 - v / 1023) * h) + 0.5;
    ctx.strokeStyle = `rgba(${INK},${i % 2 === 0 ? 0.13 : 0.07})`;
    ctx.beginPath();
    ctx.moveTo(x, yy);
    ctx.lineTo(x + w, yy);
    ctx.stroke();
    if (i % every === 0) label(ctx, String(v), x - 8, yy, 'right');
  });
}

/** One instrument's scale, at `alpha`. mode: 1 waveform, 2 parade, 3 vectorscope, 4 CIE 1931. */
export function drawGrid(ctx: CanvasRenderingContext2D, mode: number, L: Layout, alpha: number, o: GridOptions, cie: HTMLCanvasElement | null) {
  if (alpha <= 0.003 || mode === 0) return;
  ctx.save();
  ctx.globalAlpha = alpha;
  const every = o.compact ? 4 : 2;
  if (mode === 1 || mode === 2) {
    const [x, y, w, h] = mode === 1 ? L.wf : L.pd;
    panel(ctx, x, y, w, h);
    scale(ctx, x, y, w, h, every);
    if (mode === 2) {
      ctx.strokeStyle = `rgba(${INK},0.14)`;
      for (let i = 1; i < 3; i++) {
        const xx = Math.round(x + (w * i) / 3) + 0.5;
        ctx.beginPath();
        ctx.moveTo(xx, y);
        ctx.lineTo(xx, y + h);
        ctx.stroke();
      }
      ['R', 'G', 'B'].forEach((n, i) => label(ctx, n, x + (w * i) / 3 + 10, y + 14, 'left', ['#ff6b5e', '#5bd66a', '#6e9cff'][i]));
    }
    const isEn = typeof document !== 'undefined' && document.documentElement.lang === 'en';
    const wfTitle = isEn ? 'WAVEFORM · LUMA · BT.709' : 'ВЕЙВФОРМ · ЯРКОСТЬ · BT.709';
    const pdTitle = isEn ? 'PARADE · R G B' : 'ПАРАД · R G B';
    label(ctx, mode === 1 ? wfTitle : pdTitle, x, y - 14, 'left');
  } else if (mode === 3) {
    const [cx, cy, s] = L.vec;
    const x = cx - s / 2, y = cy - s / 2;
    panel(ctx, x, y, s, s);
    ctx.save();
    ctx.beginPath();
    ctx.rect(x, y, s, s);
    ctx.clip();
    const unit = s * VECTOR_REACH * L.zoom;
    ctx.lineWidth = 1;
    const step = 0.125 / L.zoom;
    for (let c0 = step; c0 * unit < s * 0.75; c0 += step) {
      ctx.strokeStyle = `rgba(${INK},${Math.abs(c0 - 0.5) < 1e-6 ? 0.2 : 0.09})`;
      ctx.beginPath();
      ctx.arc(cx, cy, c0 * unit, 0, Math.PI * 2);
      ctx.stroke();
    }
    ctx.strokeStyle = `rgba(${INK},0.09)`;
    ctx.beginPath();
    ctx.moveTo(x, cy + 0.5); ctx.lineTo(x + s, cy + 0.5);
    ctx.moveTo(cx + 0.5, y); ctx.lineTo(cx + 0.5, y + s);
    ctx.stroke();
    for (let d = 0; d < 360; d += 10) {
      const a = (d * Math.PI) / 180;
      const r0 = 0.5 * unit, r1 = r0 + (d % 30 === 0 ? 8 : 4);
      ctx.beginPath();
      ctx.moveTo(cx + Math.cos(a) * r0, cy - Math.sin(a) * r0);
      ctx.lineTo(cx + Math.cos(a) * r1, cy - Math.sin(a) * r1);
      ctx.stroke();
    }
    const sk = (SKIN_LINE_DEG * Math.PI) / 180;
    ctx.strokeStyle = 'rgba(240,190,140,0.55)';
    ctx.setLineDash([4, 4]);
    ctx.beginPath();
    ctx.moveTo(cx, cy);
    ctx.lineTo(cx + Math.cos(sk) * s, cy - Math.sin(sk) * s);
    ctx.stroke();
    ctx.setLineDash([]);
    ctx.restore();
    for (let i = 0; i < BARS.length; i++) {
      const t = barTarget(i, 0.75);
      const tx = cx + t.cb * unit, ty = cy - t.cr * unit;
      if (tx < x + 8 || tx > x + s - 8 || ty < y + 8 || ty > y + s - 8) continue;
      ctx.strokeStyle = `rgba(${INK},0.5)`;
      ctx.strokeRect(Math.round(tx - 6) + 0.5, Math.round(ty - 6) + 0.5, 12, 12);
      label(ctx, t.name, tx + 10, ty - 10, 'left');
    }
    const isEn = typeof document !== 'undefined' && document.documentElement.lang === 'en';
    const lx = cx + Math.cos(sk) * (s * 0.46), ly = cy - Math.sin(sk) * (s * 0.46);
    if (lx > x + 4 && lx < x + s - 30 && ly > y + 10) label(ctx, isEn ? 'skin' : 'кожа', lx + 6, ly, 'left', 'rgba(240,190,140,0.85)');
    const vecTitle = o.compact ? `${isEn ? 'VEC' : 'ВЕКТОР'} · ${L.zoom}×` : `${isEn ? 'VECTORSCOPE' : 'ВЕКТОРОСКОП'} · BT.709 · ${L.zoom}×`;
    label(ctx, vecTitle, x + s, y - 14, 'right');
  } else if (mode === 4) {
    const [cx, cy, s] = L.cie;
    const x = cx - s / 2, y = cy - s / 2;
    panel(ctx, x, y, s, s);
    if (cie) ctx.drawImage(cie, x, y, s, s);
    ctx.lineWidth = 1.5;
    for (let i = 0; i < LOCUS.length - 1; i++) {
      const [ax, ay] = ciePos(LOCUS[i][0], LOCUS[i][1], s);
      const [bx, by] = ciePos(LOCUS[i + 1][0], LOCUS[i + 1][1], s);
      ctx.strokeStyle = wavelengthColor(LOCUS_NM[i], 0.95);
      ctx.beginPath();
      ctx.moveTo(x + ax, y + ay);
      ctx.lineTo(x + bx, y + by);
      ctx.stroke();
    }
    const [fx, fy] = ciePos(LOCUS[LOCUS.length - 1][0], LOCUS[LOCUS.length - 1][1], s);
    const [gx, gy] = ciePos(LOCUS[0][0], LOCUS[0][1], s);
    ctx.strokeStyle = 'rgba(214,120,214,0.6)';
    ctx.beginPath();
    ctx.moveTo(x + fx, y + fy);
    ctx.lineTo(x + gx, y + gy);
    ctx.stroke();
    ctx.lineWidth = 1;
    for (const g of GAMUTS) {
      ctx.strokeStyle = g.color;
      ctx.beginPath();
      g.rgb.forEach(([px, py], i) => {
        const [qx, qy] = ciePos(px, py, s);
        if (i === 0) ctx.moveTo(x + qx, y + qy);
        else ctx.lineTo(x + qx, y + qy);
      });
      ctx.closePath();
      ctx.stroke();
      const [lx, ly] = ciePos(g.rgb[1][0], g.rgb[1][1], s);
      label(ctx, g.label, x + lx - 8, y + ly - 2, 'right', g.color);
    }
    const [dx, dy] = ciePos(D65[0], D65[1], s);
    ctx.strokeStyle = `rgba(${INK},0.8)`;
    ctx.beginPath();
    ctx.moveTo(x + dx - 5, y + dy); ctx.lineTo(x + dx + 5, y + dy);
    ctx.moveTo(x + dx, y + dy - 5); ctx.lineTo(x + dx, y + dy + 5);
    ctx.stroke();
    for (const nm of [460, 480, 500, 520, 540, 560, 580, 600, 620]) {
      const i = LOCUS_NM.indexOf(nm);
      if (i < 0) continue;
      const [qx, qy] = ciePos(LOCUS[i][0], LOCUS[i][1], s);
      const left = LOCUS[i][0] < 0.3;
      label(ctx, String(nm), x + qx + (left ? -7 : 8), y + qy + (nm >= 580 ? -6 : nm <= 480 ? 8 : 0), left ? 'right' : 'left');
    }
    label(ctx, 'CIE 1931 · xy', x, y - 14, 'left');
  }
  ctx.restore();
}

/** The horseshoe filled with its own colours, dim, for under the trace (Scopes.cpp CieBackground). */
export function buildCieBackground(size = 512): HTMLCanvasElement {
  const c = document.createElement('canvas');
  c.width = c.height = size;
  const ctx = c.getContext('2d', { willReadFrequently: true })!;
  ctx.fillStyle = '#fff';
  ctx.beginPath();
  LOCUS.forEach(([px, py], i) => {
    const [qx, qy] = ciePos(px, py, size);
    if (i === 0) ctx.moveTo(qx, qy);
    else ctx.lineTo(qx, qy);
  });
  ctx.closePath();
  ctx.fill();
  const img = ctx.getImageData(0, 0, size, size);
  const d = img.data;
  const scaleXY = size / 0.9;
  const ox = (size - 0.8 * scaleXY) / 2, oy = (size - 0.9 * scaleXY) / 2;
  const enc = (v: number) => (v <= 0.0031308 ? 12.92 * v : 1.055 * Math.pow(v, 1 / 2.4) - 0.055);
  for (let j = 0; j < size; j++) {
    for (let i = 0; i < size; i++) {
      const k = (j * size + i) * 4;
      if (d[k + 3] < 8) continue;
      const xx = (i + 0.5 - ox) / scaleXY;
      const yy = (size - (j + 0.5) - oy) / scaleXY;
      if (yy <= 0.001) { d[k + 3] = 0; continue; }
      const X = xx / yy, Z = (1 - xx - yy) / yy;
      let r = 3.2404542 * X - 1.5371385 - 0.4985314 * Z;
      let g = -0.969266 * X + 1.8760108 + 0.041556 * Z;
      let b = 0.0556434 * X - 0.2040259 + 1.057225 * Z;
      const m = Math.max(r, g, b, 1e-6);
      r = Math.max(0, r / m); g = Math.max(0, g / m); b = Math.max(0, b / m);
      d[k] = Math.round(255 * enc(r) * 0.42);
      d[k + 1] = Math.round(255 * enc(g) * 0.42);
      d[k + 2] = Math.round(255 * enc(b) * 0.42);
      d[k + 3] = 255;
    }
  }
  ctx.putImageData(img, 0, 0);
  return c;
}
