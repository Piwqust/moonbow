// EBU R128 / ITU-R BS.1770-4 loudness of a stereo signal, ported line by line from src/audio/Loudness.h:
// K-weighting, momentary (400 ms), short-term (3 s), gated integrated loudness and the loudness range
// (EBU Tech 3342). The player checks its own against EBU Tech 3341/3342's test signals; tools/demo-track.mjs
// writes the site's demo track to a WAV so ffmpeg's ebur128 can check this one.

export const NONE = -200;
const RING = 30; // 100 ms blocks: 3 s
const BINS = 800; // 0.1 LU bins from -70 to +10 LUFS

type Biquad = { b0: number; b1: number; b2: number; a1: number; a2: number };
const lufs = (energy: number) => (energy > 1e-12 ? -0.691 + 10 * Math.log10(energy) : NONE);
const bin = (l: number) => Math.min(BINS - 1, Math.max(0, Math.floor((l + 70) * 10)));

export class LoudnessMeter {
  private shelf: Biquad = { b0: 1, b1: 0, b2: 0, a1: 0, a2: 0 };
  private high: Biquad = { b0: 1, b1: 0, b2: 0, a1: 0, a2: 0 };
  private z = [[0, 0, 0, 0], [0, 0, 0, 0]]; // per channel: shelf s1, s2, high s1, s2
  private blockLen = 4800;
  private sum = 0;
  private count = 0;
  private blocks = 0;
  private ring = new Float64Array(RING);
  private intCount = new Uint32Array(BINS);
  private stCount = new Uint32Array(BINS);
  private intEnergy = new Float64Array(BINS);
  private stEnergy = new Float64Array(BINS);

  constructor(rate: number) {
    const pi = Math.PI;
    let k = Math.tan((pi * 1681.974450955533) / rate);
    let q = 0.7071752369554196;
    const vh = Math.pow(10, 3.999843853973347 / 20);
    const vb = Math.pow(vh, 0.4996667741545416);
    let a0 = 1 + k / q + k * k;
    this.shelf = {
      b0: (vh + (vb * k) / q + k * k) / a0, b1: (2 * (k * k - vh)) / a0, b2: (vh - (vb * k) / q + k * k) / a0,
      a1: (2 * (k * k - 1)) / a0, a2: (1 - k / q + k * k) / a0,
    };
    k = Math.tan((pi * 38.13547087602444) / rate);
    q = 0.5003270373238773;
    a0 = 1 + k / q + k * k;
    this.high = { b0: 1, b1: -2, b2: 1, a1: (2 * (k * k - 1)) / a0, a2: (1 - k / q + k * k) / a0 };
    this.blockLen = Math.max(1, Math.round(rate / 10));
  }

  reset() {
    this.z = [[0, 0, 0, 0], [0, 0, 0, 0]];
    this.sum = 0; this.count = 0; this.blocks = 0;
    this.ring.fill(0);
    this.intCount.fill(0); this.intEnergy.fill(0); this.stCount.fill(0); this.stEnergy.fill(0);
  }

  private run(f: Biquad, z: number[], o: number, x: number) {
    const y = f.b0 * x + z[o];
    z[o] = f.b1 * x - f.a1 * y + z[o + 1];
    z[o + 1] = f.b2 * x - f.a2 * y;
    return y;
  }
  private weigh(ch: number, x: number) {
    const v = Number.isFinite(x) ? x : 0;
    const z = this.z[ch];
    return this.run(this.high, z, 2, this.run(this.shelf, z, 0, v));
  }

  add(l: number, r: number) {
    const kl = this.weigh(0, l), kr = this.weigh(1, r);
    this.sum += kl * kl + kr * kr;
    if (++this.count === this.blockLen) this.closeBlock();
  }

  private mean(n: number) {
    let e = 0;
    for (let i = 0; i < n; i++) e += this.ring[(this.blocks - 1 - i) % RING];
    return e / n;
  }
  private closeBlock() {
    this.ring[this.blocks % RING] = this.sum / this.blockLen;
    this.blocks++;
    this.sum = 0; this.count = 0;
    if (this.blocks >= 4) this.tally(this.mean(4), this.intCount, this.intEnergy);
    if (this.blocks >= RING) this.tally(this.mean(RING), this.stCount, this.stEnergy);
  }
  private tally(energy: number, counts: Uint32Array, energies: Float64Array) {
    const l = lufs(energy);
    if (l <= -70) return;
    counts[bin(l)]++;
    energies[bin(l)] += energy;
  }
  private gated(counts: Uint32Array, energies: Float64Array, relative: number): { value: number; range: number } {
    let e = 0, n = 0;
    for (let i = 0; i < BINS; i++) { e += energies[i]; n += counts[i]; }
    if (!n) return { value: NONE, range: NONE };
    const from = Math.min(BINS, Math.max(0, Math.ceil((lufs(e / n) - relative + 70) * 10)));
    e = 0; n = 0;
    for (let i = from; i < BINS; i++) { e += energies[i]; n += counts[i]; }
    if (!n) return { value: NONE, range: NONE };
    const at = (share: number) => {
      let seen = 0;
      for (let i = from; i < BINS; i++) if ((seen += counts[i]) > share * (n - 1)) return -70 + (i + 0.5) / 10;
      return 10;
    };
    return { value: lufs(e / n), range: at(0.95) - at(0.1) };
  }

  momentary() { return this.blocks >= 4 ? lufs(this.mean(4)) : NONE; }
  shortTerm() { return this.blocks >= RING ? lufs(this.mean(RING)) : NONE; }
  integrated() { return this.gated(this.intCount, this.intEnergy, 10).value; }
  range() { return this.gated(this.stCount, this.stEnergy, 20).range; }
}
