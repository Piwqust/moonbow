// The instruments' GPU side. A frame is a grid of points; each point carries one pixel. A vertex shader
// finds where that pixel belongs on each instrument (the maths of src/video/Scopes.cpp) and flies it
// there, so the picture becomes a waveform, a parade, a vectorscope and a CIE diagram without a copy of
// the frame ever being rebuilt. The grade is the player's own (res/shaders/moonbow-grade.glsl), ported
// line by line: the scopes of a graded picture are the scopes of the grade.

export type Rect = [number, number, number, number]; // x, y, w, h in CSS px of the canvas

export type Grade = {
  lift: [number, number, number]; // already r + y, g + y, b + y
  gamma: [number, number, number];
  gain: [number, number, number];
  offset: [number, number, number];
  contrast: number;
  pivot: number;
  sat: number;
  hue: number; // radians
  temp: number; // -1..1
  tint: number; // -1..1
  curve: number[] | null; // 17 samples or none
};
export const neutralGrade = (): Grade => ({
  lift: [0, 0, 0], gamma: [0, 0, 0], gain: [0, 0, 0], offset: [0, 0, 0],
  contrast: 1, pivot: 0.435, sat: 1, hue: 0, temp: 0, tint: 0, curve: null,
});

export type View = 'none' | 'false' | 'zebra' | 'clip' | 'luma';

export type Layout = {
  pic: Rect;
  wf: Rect;
  pd: Rect;
  vec: [number, number, number]; // centre x, y, side of the square
  cie: [number, number, number];
  zoom: number;
};

export type PointsState = {
  from: number; // 0 picture, 1 waveform, 2 parade, 3 vectorscope, 4 CIE
  to: number;
  t: number; // 0..1 between them
  spread?: number; // how long the wave from left to right takes (share of the move)
  swirl?: number; // px a flying point strays
  glow?: [number, number, number, number]; // waveform, parade, vectorscope, CIE
  scan?: number; // 0..1 across the picture, or < 0 for none
  scanW?: number;
  idle?: Rect; // where a scanned column rises to
  picFade?: number; // how much of the picture the points draw (the page's own <img> draws the rest)
};

const GRADE_GLSL = /* glsl */ `
uniform vec3 uOffset, uLift, uGainV, uGammaV;
uniform float uContrast, uPivot, uSat, uHue, uTemp, uTint;
uniform int uCurveOn;
uniform float uCurve[17];
float curveAt(float x) {
  float pos = clamp(x, 0.0, 1.0) * 16.0;
  int i = min(15, int(pos));
  float t = pos - float(i);
  float a = uCurve[max(i - 1, 0)], b = uCurve[i], c = uCurve[i + 1], d = uCurve[min(i + 2, 16)];
  float t2 = t * t, t3 = t2 * t;
  return 0.5 * (2.0 * b + (c - a) * t + (2.0 * a - 5.0 * b + 4.0 * c - d) * t2 + (3.0 * b - 3.0 * c + d - a) * t3);
}
vec3 grade(vec3 c) {
  c += uOffset;
  c += uLift * (1.0 - c);
  c *= 1.0 + uGainV;
  vec3 e = exp2(-2.0 * uGammaV);
  c = mix(c, pow(max(c, vec3(1e-6)), e), step(vec3(1e-6), c));
  c = (c - uPivot) * uContrast + uPivot;
  c.r *= 1.0 + 0.25 * uTemp;
  c.b *= 1.0 - 0.25 * uTemp;
  c.g *= 1.0 - 0.25 * uTint;
  if (uSat != 1.0 || uHue != 0.0) {
    float kr = 0.2126, kb = 0.0722, kg = 1.0 - kr - kb;
    float y = kr * c.r + kg * c.g + kb * c.b;
    float cb = (c.b - y) / (2.0 * (1.0 - kb)), cr = (c.r - y) / (2.0 * (1.0 - kr));
    float cs = cos(uHue), sn = sin(uHue);
    float cb2 = (cb * cs - cr * sn) * uSat, cr2 = (cb * sn + cr * cs) * uSat;
    c.r = y + 2.0 * (1.0 - kr) * cr2;
    c.b = y + 2.0 * (1.0 - kb) * cb2;
    c.g = (y - kr * c.r - kb * c.b) / kg;
  }
  c = clamp(c, 0.0, 1.0);
  if (uCurveOn == 1) c = vec3(curveAt(c.r), curveAt(c.g), curveAt(c.b));
  return clamp(c, 0.0, 1.0);
}
float lumaOf(vec3 c) { return dot(c, vec3(0.2126, 0.7152, 0.0722)); }
`;

const POINTS_VS = /* glsl */ `#version 300 es
precision highp float;
precision highp int;
in vec2 aUv;
uniform sampler2D uSample;
uniform vec2 uCanvas;
uniform float uDpr;
uniform vec4 uPic, uWf, uPd;
uniform vec3 uVec, uCie;
uniform float uZoom;
uniform int uFrom, uTo;
uniform float uT, uSpread, uSwirl, uCell;
uniform vec2 uGrid;
uniform vec4 uGlow;
uniform float uScan, uScanW;
uniform vec4 uIdle;
uniform float uPicFade;
${GRADE_GLSL}
out vec4 vColor;
out float vOcc;
out float vSoft;

struct Place { vec2 pos; vec3 col; float glow; float occ; float size; float soft; };

float hash(vec2 p) {
  p = fract(p * vec2(123.34, 456.21));
  p += dot(p, p + 45.32);
  return fract(p.x * p.y);
}
vec3 toLinear(vec3 c) {
  return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)), step(vec3(0.04045), c));
}
vec3 scopeTint(vec3 c) {
  float m = max(max(c.r, c.g), c.b);
  vec3 t = c / max(m, 0.3);
  return mix(vec3(0.9), t, 0.6);
}
vec3 hueTint(vec3 c) {
  float m = max(max(c.r, c.g), c.b);
  return mix(c / max(m, 0.2), vec3(1.0), 0.18);
}

Place place(int mode, vec2 uv, vec3 c, float y, int inst) {
  Place p;
  p.pos = vec2(-1e4);
  p.col = c; p.glow = 0.0; p.occ = 0.0; p.size = 1.7; p.soft = 1.0;
  bool first = inst == 0;
  // A point strays inside its own cell and its own 8-bit step, so the traces have no comb or grid.
  float jx = hash(uv + 9.1) - 0.5, jy = hash(uv + 3.3) - 0.5;
  if (mode == 0) {
    p.pos = uPic.xy + uv * uPic.zw;
    p.glow = first ? uPicFade : 0.0; p.occ = 1.0; p.size = uCell; p.soft = 0.0;
  } else if (mode == 1) {
    p.pos = vec2(uWf.x + (uv.x + jx / uGrid.x) * uWf.z, uWf.y + (1.0 - clamp(y + jy / 255.0, 0.0, 1.0)) * uWf.w);
    p.col = scopeTint(c); p.glow = first ? uGlow.x : 0.0; p.size = 2.4;
  } else if (mode == 2) {
    float ch = inst == 0 ? c.r : (inst == 1 ? c.g : c.b);
    p.col = inst == 0 ? vec3(1.0, 0.42, 0.37) : (inst == 1 ? vec3(0.36, 0.84, 0.42) : vec3(0.43, 0.61, 1.0));
    p.pos = vec2(uPd.x + (float(inst) + uv.x + jx / uGrid.x) / 3.0 * uPd.z, uPd.y + (1.0 - clamp(ch + jy / 255.0, 0.0, 1.0)) * uPd.w);
    p.glow = uGlow.y; p.size = 2.4;
  } else if (mode == 3) {
    float cb = (c.b - y) / (2.0 * (1.0 - 0.0722)), cr = (c.r - y) / (2.0 * (1.0 - 0.2126));
    float s = uVec.z * 0.9 * uZoom;
    p.pos = vec2(uVec.x + cb * s, uVec.y - cr * s) + vec2(jx, jy) * 0.8;
    p.col = hueTint(c); p.glow = first ? uGlow.z : 0.0; p.size = 2.6;
  } else {
    vec3 l = toLinear(c);
    vec3 xyz = vec3(dot(l, vec3(0.4124564, 0.3575761, 0.1804375)), dot(l, vec3(0.2126729, 0.7151522, 0.0721750)), dot(l, vec3(0.0193339, 0.1191920, 0.9503041)));
    float sum = xyz.x + xyz.y + xyz.z;
    vec2 xy = sum > 1e-5 ? xyz.xy / sum : vec2(0.3127, 0.3290);
    float size = uCie.z, scale = size / 0.9;
    vec2 q = vec2(xy.x * scale + (size - 0.8 * scale) * 0.5, size - xy.y * scale - (size - 0.9 * scale) * 0.5);
    p.pos = vec2(uCie.x - size * 0.5 + q.x, uCie.y - size * 0.5 + q.y) + vec2(jx, jy) * 0.8;
    p.col = hueTint(c); p.glow = first ? uGlow.w : 0.0; p.size = 2.6;
  }
  return p;
}

void main() {
  bool needParade = uFrom == 2 || uTo == 2;
  if (gl_InstanceID > 0 && !needParade) { gl_Position = vec4(2.0, 2.0, 0.0, 1.0); gl_PointSize = 0.0; vColor = vec4(0.0); vOcc = 0.0; vSoft = 0.0; return; }
  // The frame is 8-bit: dither it by half a step so the traces fill their gaps instead of stacking on a lattice.
  vec3 dither = vec3(hash(aUv + 1.1), hash(aUv + 2.2), hash(aUv + 3.3)) - 0.5;
  vec3 c = grade(clamp(texture(uSample, aUv).rgb + dither / 255.0, 0.0, 1.0));
  float y = lumaOf(c);
  Place a = place(uFrom, aUv, c, y, gl_InstanceID);
  Place b = place(uTo, aUv, c, y, gl_InstanceID);
  float h = hash(aUv);
  float spread = uSpread;
  float delay = (aUv.x * 0.62 + h * 0.2) * spread;
  float t = clamp(uT * (1.0 + 0.82 * spread) - delay, 0.0, 1.0);
  float e = t * t * (3.0 - 2.0 * t);
  vec2 pos = mix(a.pos, b.pos, e);
  vec2 jit = vec2(hash(aUv + 1.7), hash(aUv + 4.1)) - 0.5;
  pos += jit * 2.0 * sin(3.14159265 * e) * uSwirl;
  float glow = mix(a.glow, b.glow, e);
  float occ = mix(a.occ, b.occ, e);
  float size = mix(a.size, b.size, e);
  float soft = mix(a.soft, b.soft, e);
  vec3 col = mix(a.col, b.col, e);

  // At rest on the picture: a slit passes and lifts the column under it toward its waveform.
  if (uScan >= 0.0 && uFrom == 0 && uTo == 0 && gl_InstanceID == 0) {
    float d = abs(aUv.x - uScan);
    float w = smoothstep(uScanW, 0.0, d);
    w = w * w * (3.0 - 2.0 * w);
    vec2 up = vec2(pos.x, uIdle.y + (1.0 - y) * uIdle.w);
    pos = mix(pos, up, w);
    glow = w > 0.004 ? 1.0 : 0.0;
    occ = 0.0; soft = 1.0; size = 2.2; col = scopeTint(c);
    glow *= 0.35 + 0.35 * w;
  }

  vec2 clip = (pos / uCanvas) * 2.0 - 1.0;
  gl_Position = vec4(clip.x, -clip.y, 0.0, 1.0);
  gl_PointSize = max(size * uDpr + (soft < 0.5 ? 1.0 : 0.0), 1.0);
  vColor = vec4(col, glow);
  vOcc = occ;
  vSoft = soft;
}
`;

const POINTS_FS = /* glsl */ `#version 300 es
precision highp float;
in vec4 vColor;
in float vOcc;
in float vSoft;
out vec4 o;
void main() {
  vec2 q = gl_PointCoord * 2.0 - 1.0;
  float soft = mix(1.0, smoothstep(1.0, 0.0, dot(q, q)), vSoft);
  float a = vColor.a * soft;
  o = vec4(vColor.rgb * a, a * vOcc);
}
`;

const QUAD_VS = /* glsl */ `#version 300 es
precision highp float;
uniform vec2 uCanvas;
uniform vec4 uRect;
out vec2 vUv;
void main() {
  vec2 q = vec2(float(gl_VertexID & 1), float((gl_VertexID >> 1) & 1));
  vUv = q;
  vec2 pos = uRect.xy + q * uRect.zw;
  vec2 clip = (pos / uCanvas) * 2.0 - 1.0;
  gl_Position = vec4(clip.x, -clip.y, 0.0, 1.0);
}
`;

// The colorist's views, from res/shaders/moonbow-view.glsl (thresholds as the player's defaults).
const QUAD_FS = /* glsl */ `#version 300 es
precision highp float;
in vec2 vUv;
uniform sampler2D uFull;
uniform float uDpr, uFrame, uSplit;
uniform int uView;
uniform vec4 uRect;
${GRADE_GLSL}
out vec4 o;

vec3 exposureBands(float y) {
  if (y < 0.025) return vec3(0.55, 0.0, 0.80);
  if (y < 0.040) return vec3(0.00, 0.30, 1.00);
  if (y >= 0.38 && y < 0.42) return vec3(0.10, 0.80, 0.25);
  if (y >= 0.52 && y < 0.56) return vec3(1.00, 0.50, 0.72);
  if (y >= 0.99) return vec3(1.00, 0.00, 0.00);
  if (y >= 0.97) return vec3(1.00, 0.92, 0.00);
  return vec3(y * 0.8);
}

void main() {
  vec3 src = texture(uFull, vUv).rgb;
  float px = vUv.x * uRect.z;
  bool before = uSplit > 0.0 && vUv.x < uSplit;
  vec3 c = before ? src : grade(src);
  float y = lumaOf(c);
  vec3 col = c;
  if (uView == 1) col = exposureBands(y);
  else if (uView == 2) {
    vec2 p = gl_FragCoord.xy / uDpr;
    float crawl = uFrame * 0.5;
    if (y >= 0.95 && mod(p.x + p.y + crawl, 12.0) < 6.0) col = vec3(0.04);
  } else if (uView == 3) {
    vec3 over = step(vec3(0.99), c);
    vec3 under = step(c, vec3(0.01));
    if (over.r + over.g + over.b > 0.0) col = over;
    else if (under.r + under.g + under.b > 2.5) col = vec3(0.10, 0.40, 1.00);
    else if (under.r + under.g + under.b > 0.5) col = vec3(0.02, 0.14, 0.45);
    else col = vec3(0.12 + y * 0.45);
  } else if (uView == 4) col = vec3(y);
  if (uSplit > 0.0 && abs(px - uSplit * uRect.z) < 1.0) col = vec3(0.85);
  o = vec4(col, 1.0);
}
`;

function compile(gl: WebGL2RenderingContext, type: number, src: string) {
  const s = gl.createShader(type)!;
  gl.shaderSource(s, src);
  gl.compileShader(s);
  if (!gl.getShaderParameter(s, gl.COMPILE_STATUS)) throw new Error(gl.getShaderInfoLog(s) || 'shader');
  return s;
}
function program(gl: WebGL2RenderingContext, vs: string, fs: string) {
  const p = gl.createProgram()!;
  gl.attachShader(p, compile(gl, gl.VERTEX_SHADER, vs));
  gl.attachShader(p, compile(gl, gl.FRAGMENT_SHADER, fs));
  gl.linkProgram(p);
  if (!gl.getProgramParameter(p, gl.LINK_STATUS)) throw new Error(gl.getProgramInfoLog(p) || 'link');
  return p;
}

export type Engine = ReturnType<typeof createEngine>;

export function createEngine(canvas: HTMLCanvasElement, opts: { maxDpr?: number; maxPixels?: number } = {}) {
  const gl = canvas.getContext('webgl2', { alpha: true, premultipliedAlpha: true, antialias: false, powerPreference: 'high-performance' });
  if (!gl) throw new Error('no webgl2');
  const maxDpr = opts.maxDpr ?? 1.5;
  const maxPixels = opts.maxPixels ?? 3.6e6;
  const pointsProg = program(gl, POINTS_VS, POINTS_FS);
  const quadProg = program(gl, QUAD_VS, QUAD_FS);
  const loc = (p: WebGLProgram, n: string) => gl.getUniformLocation(p, n);
  const U = (n: string) => loc(pointsProg, n);
  const Q = (n: string) => loc(quadProg, n);
  const pu = Object.fromEntries(['uSample', 'uCanvas', 'uDpr', 'uGrid', 'uPic', 'uWf', 'uPd', 'uVec', 'uCie', 'uZoom', 'uFrom', 'uTo', 'uT', 'uSpread', 'uSwirl', 'uCell',
    'uGlow', 'uScan', 'uScanW', 'uIdle', 'uPicFade', 'uOffset', 'uLift', 'uGainV', 'uGammaV', 'uContrast', 'uPivot', 'uSat', 'uHue', 'uTemp', 'uTint', 'uCurveOn', 'uCurve[0]']
    .map((n) => [n, U(n)]));
  const qu = Object.fromEntries(['uFull', 'uCanvas', 'uDpr', 'uFrame', 'uSplit', 'uView', 'uRect', 'uOffset', 'uLift', 'uGainV', 'uGammaV', 'uContrast', 'uPivot', 'uSat', 'uHue', 'uTemp', 'uTint', 'uCurveOn', 'uCurve[0]']
    .map((n) => [n, Q(n)]));

  const vao = gl.createVertexArray()!;
  const buf = gl.createBuffer()!;
  const sampleTex = gl.createTexture()!;
  const fullTex = gl.createTexture()!;
  let cols = 0, rows = 0, count = 0;
  let dpr = 1, cssW = 0, cssH = 0;

  function texParams(tex: WebGLTexture, filter: number) {
    gl!.bindTexture(gl!.TEXTURE_2D, tex);
    gl!.texParameteri(gl!.TEXTURE_2D, gl!.TEXTURE_MIN_FILTER, filter);
    gl!.texParameteri(gl!.TEXTURE_2D, gl!.TEXTURE_MAG_FILTER, filter);
    gl!.texParameteri(gl!.TEXTURE_2D, gl!.TEXTURE_WRAP_S, gl!.CLAMP_TO_EDGE);
    gl!.texParameteri(gl!.TEXTURE_2D, gl!.TEXTURE_WRAP_T, gl!.CLAMP_TO_EDGE);
  }
  texParams(sampleTex, gl.NEAREST);
  texParams(fullTex, gl.LINEAR);

  /** The sample the points read (cols x rows). Rebuilds the point grid when its size changes. */
  function setSample(src: TexImageSource, w: number, h: number) {
    gl!.bindTexture(gl!.TEXTURE_2D, sampleTex);
    gl!.pixelStorei(gl!.UNPACK_FLIP_Y_WEBGL, false);
    gl!.texImage2D(gl!.TEXTURE_2D, 0, gl!.RGBA, gl!.RGBA, gl!.UNSIGNED_BYTE, src);
    if (w !== cols || h !== rows) {
      cols = w; rows = h; count = w * h;
      const uv = new Float32Array(count * 2);
      for (let j = 0, k = 0; j < h; j++) for (let i = 0; i < w; i++, k += 2) { uv[k] = (i + 0.5) / w; uv[k + 1] = (j + 0.5) / h; }
      gl!.bindVertexArray(vao);
      gl!.bindBuffer(gl!.ARRAY_BUFFER, buf);
      gl!.bufferData(gl!.ARRAY_BUFFER, uv, gl!.STATIC_DRAW);
      const a = gl!.getAttribLocation(pointsProg, 'aUv');
      gl!.enableVertexAttribArray(a);
      gl!.vertexAttribPointer(a, 2, gl!.FLOAT, false, 0, 0);
    }
  }
  function updateSample(src: TexImageSource) {
    gl!.bindTexture(gl!.TEXTURE_2D, sampleTex);
    gl!.texImage2D(gl!.TEXTURE_2D, 0, gl!.RGBA, gl!.RGBA, gl!.UNSIGNED_BYTE, src);
  }
  /** The full-size frame for the crisp picture (the bench). */
  function setFull(src: TexImageSource) {
    gl!.bindTexture(gl!.TEXTURE_2D, fullTex);
    gl!.pixelStorei(gl!.UNPACK_FLIP_Y_WEBGL, false);
    gl!.texImage2D(gl!.TEXTURE_2D, 0, gl!.RGBA, gl!.RGBA, gl!.UNSIGNED_BYTE, src);
  }

  function resize(w: number, h: number) {
    cssW = w; cssH = h;
    dpr = Math.min(window.devicePixelRatio || 1, maxDpr, Math.sqrt(maxPixels / Math.max(1, w * h)));
    const bw = Math.max(1, Math.round(w * dpr)), bh = Math.max(1, Math.round(h * dpr));
    if (canvas.width !== bw || canvas.height !== bh) { canvas.width = bw; canvas.height = bh; }
    canvas.style.width = `${w}px`;
    canvas.style.height = `${h}px`;
    gl!.viewport(0, 0, bw, bh);
  }

  function gradeUniforms(table: Record<string, WebGLUniformLocation | null>, g: Grade) {
    gl!.uniform3fv(table.uOffset, g.offset);
    gl!.uniform3fv(table.uLift, g.lift);
    gl!.uniform3fv(table.uGainV, g.gain);
    gl!.uniform3fv(table.uGammaV, g.gamma);
    gl!.uniform1f(table.uContrast, g.contrast);
    gl!.uniform1f(table.uPivot, g.pivot);
    gl!.uniform1f(table.uSat, g.sat);
    gl!.uniform1f(table.uHue, g.hue);
    gl!.uniform1f(table.uTemp, g.temp);
    gl!.uniform1f(table.uTint, g.tint);
    gl!.uniform1i(table.uCurveOn, g.curve ? 1 : 0);
    gl!.uniform1fv(table['uCurve[0]'], g.curve ?? ID_CURVE);
  }

  function clear() {
    gl!.clearColor(0, 0, 0, 0);
    gl!.clear(gl!.COLOR_BUFFER_BIT);
  }

  function drawQuad(rect: Rect, grade: Grade, view: View, split: number, frame: number) {
    gl!.disable(gl!.BLEND);
    gl!.useProgram(quadProg);
    gl!.activeTexture(gl!.TEXTURE0);
    gl!.bindTexture(gl!.TEXTURE_2D, fullTex);
    gl!.uniform1i(qu.uFull, 0);
    gl!.uniform2f(qu.uCanvas, cssW, cssH);
    gl!.uniform1f(qu.uDpr, dpr);
    gl!.uniform1f(qu.uFrame, frame);
    gl!.uniform1f(qu.uSplit, split);
    gl!.uniform1i(qu.uView, ['none', 'false', 'zebra', 'clip', 'luma'].indexOf(view));
    gl!.uniform4fv(qu.uRect, rect);
    gradeUniforms(qu, grade);
    gl!.drawArrays(gl!.TRIANGLE_STRIP, 0, 4);
  }

  function drawPoints(layout: Layout, s: PointsState, grade: Grade) {
    if (!count) return;
    gl!.enable(gl!.BLEND);
    gl!.blendFunc(gl!.ONE, gl!.ONE_MINUS_SRC_ALPHA);
    gl!.useProgram(pointsProg);
    gl!.bindVertexArray(vao);
    gl!.activeTexture(gl!.TEXTURE1);
    gl!.bindTexture(gl!.TEXTURE_2D, sampleTex);
    gl!.uniform1i(pu.uSample, 1);
    gl!.uniform2f(pu.uCanvas, cssW, cssH);
    gl!.uniform1f(pu.uDpr, dpr);
    gl!.uniform4fv(pu.uPic, layout.pic);
    gl!.uniform4fv(pu.uWf, layout.wf);
    gl!.uniform4fv(pu.uPd, layout.pd);
    gl!.uniform3fv(pu.uVec, layout.vec);
    gl!.uniform3fv(pu.uCie, layout.cie);
    gl!.uniform1f(pu.uZoom, layout.zoom);
    gl!.uniform1i(pu.uFrom, s.from);
    gl!.uniform1i(pu.uTo, s.to);
    gl!.uniform1f(pu.uT, s.t);
    gl!.uniform1f(pu.uSpread, s.spread ?? 0.9);
    gl!.uniform1f(pu.uSwirl, s.swirl ?? 34);
    gl!.uniform1f(pu.uCell, layout.pic[2] / cols);
    gl!.uniform2f(pu.uGrid, cols, rows);
    gl!.uniform4fv(pu.uGlow, s.glow ?? [0.13, 0.14, 0.13, 0.13]);
    gl!.uniform1f(pu.uScan, s.scan ?? -1);
    gl!.uniform1f(pu.uScanW, s.scanW ?? 0.05);
    gl!.uniform4fv(pu.uIdle, s.idle ?? layout.pic);
    gl!.uniform1f(pu.uPicFade, s.picFade ?? 1);
    gradeUniforms(pu, grade);
    gl!.drawArraysInstanced(gl!.POINTS, 0, count, 3);
  }

  function dispose() {
    gl!.getExtension('WEBGL_lose_context')?.loseContext();
  }

  return { gl, setSample, updateSample, setFull, resize, clear, drawQuad, drawPoints, dispose, get dpr() { return dpr; }, get grid() { return { cols, rows }; } };
}

const ID_CURVE = Array.from({ length: 17 }, (_, i) => i / 16);
