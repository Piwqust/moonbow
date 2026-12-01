// The demo track of the sound bench: a 20-second stereo loop made in the browser (no audio file to
// download, works from file://). Deterministic: the noise comes from a seeded generator, so the meters
// read the same numbers for every visitor, and tools/demo-track.mjs writes the very same samples to a WAV
// for the screenshot of Moonbow's own meters.

export const RATE = 44100;
export const LOOP = 20; // 8 bars at 96 BPM
const TAIL = 2.5;
const BEAT = 60 / 96;
const BAR = BEAT * 4;

// Two bars each: Am9, Fmaj7, Cmaj7, G6.
const CHORDS = [
  { root: 55.0, tones: [220.0, 261.63, 329.63, 493.88] },
  { root: 43.65, tones: [174.61, 261.63, 329.63, 440.0] },
  { root: 65.41, tones: [196.0, 261.63, 329.63, 493.88] },
  { root: 49.0, tones: [196.0, 246.94, 293.66, 329.63] },
];
const ARP = [0, 2, 1, 3, 2, 0, 3, 1];

function seeded(seed: number) {
  return () => {
    seed = (seed + 0x6d2b79f5) | 0;
    let t = Math.imul(seed ^ (seed >>> 15), 1 | seed);
    t = (t + Math.imul(t ^ (t >>> 7), 61 | t)) ^ t;
    return ((t ^ (t >>> 14)) >>> 0) / 4294967296;
  };
}

export type Track = { l: Float32Array; r: Float32Array; rate: number };

export async function renderTrack(): Promise<Track> {
  const length = Math.round((LOOP + TAIL) * RATE);
  const ctx = new OfflineAudioContext(2, length, RATE);
  const out = ctx.createGain();
  out.gain.value = 0.9;
  out.connect(ctx.destination);

  const pan = (value: number, to: AudioNode = out) => {
    const p = ctx.createStereoPanner();
    p.pan.value = value;
    p.connect(to);
    return p;
  };
  const env = (to: AudioNode, at: number, peak: number, attack: number, decay: number) => {
    const g = ctx.createGain();
    g.gain.setValueAtTime(0.0001, at);
    g.gain.exponentialRampToValueAtTime(peak, at + attack);
    g.gain.exponentialRampToValueAtTime(0.0001, at + attack + decay);
    g.connect(to);
    return g;
  };
  const osc = (type: OscillatorType, freq: number, at: number, stop: number, to: AudioNode, detune = 0) => {
    const o = ctx.createOscillator();
    o.type = type;
    o.frequency.value = freq;
    o.detune.value = detune;
    o.connect(to);
    o.start(at);
    o.stop(stop);
    return o;
  };

  const noise = ctx.createBuffer(2, RATE, RATE);
  for (let ch = 0; ch < 2; ch++) {
    const rand = seeded(11 + ch);
    const d = noise.getChannelData(ch);
    for (let i = 0; i < d.length; i++) d[i] = rand() * 2 - 1;
  }
  const hit = (at: number, type: BiquadFilterType, freq: number, peak: number, decay: number, to: AudioNode) => {
    const src = ctx.createBufferSource();
    src.buffer = noise;
    const f = ctx.createBiquadFilter();
    f.type = type;
    f.frequency.value = freq;
    src.connect(f);
    f.connect(env(to, at, peak, 0.002, decay));
    src.start(at, (at * 7.31) % 0.5);
    src.stop(at + decay + 0.05);
  };

  // Pad: every chord tone twice, detuned and panned apart (the width the goniometer shows).
  const padLeft = ctx.createBiquadFilter();
  const padRight = ctx.createBiquadFilter();
  for (const [f, side] of [[padLeft, -0.75], [padRight, 0.75]] as const) {
    f.type = 'lowpass';
    f.frequency.value = 850;
    f.Q.value = 0.4;
    f.frequency.setValueAtTime(700, 0);
    f.frequency.linearRampToValueAtTime(1500, LOOP / 2);
    f.frequency.linearRampToValueAtTime(700, LOOP);
    f.connect(pan(side));
  }

  // Ping-pong delay for the plucks.
  const dl = ctx.createDelay(2);
  const dr = ctx.createDelay(2);
  dl.delayTime.value = BEAT * 0.75;
  dr.delayTime.value = BEAT * 0.75;
  const fbl = ctx.createGain();
  const fbr = ctx.createGain();
  fbl.gain.value = 0.42;
  fbr.gain.value = 0.42;
  dl.connect(pan(-0.95));
  dr.connect(pan(0.95));
  dl.connect(fbl);
  fbl.connect(dr);
  dr.connect(fbr);
  fbr.connect(dl);
  const send = ctx.createGain();
  send.gain.value = 0.7;
  send.connect(dl);

  for (let bar = 0; bar < 8; bar++) {
    const chord = CHORDS[Math.floor(bar / 2)];
    const t0 = bar * BAR;
    if (bar % 2 === 0) {
      const hold = BAR * 2;
      for (const hz of chord.tones) {
        for (const [filter, cents] of [[padLeft, -7], [padRight, 7]] as const) {
          const g = ctx.createGain();
          g.gain.setValueAtTime(0.0001, t0);
          g.gain.exponentialRampToValueAtTime(0.05, t0 + 0.7);
          g.gain.setValueAtTime(0.05, t0 + hold - 0.2);
          g.gain.exponentialRampToValueAtTime(0.0001, t0 + hold + 0.9);
          g.connect(filter);
          osc('sawtooth', hz, t0, t0 + hold + 1, g, cents);
        }
      }
    }
    // Sub bass: on one, and a push before three.
    for (const [beat, len] of [[0, 0.9], [1.5, 0.5], [2.5, 0.7]]) {
      const at = t0 + beat * BEAT;
      osc('sine', chord.root, at, at + len + 0.1, env(out, at, 0.34, 0.012, len));
      osc('sine', chord.root * 2, at, at + len + 0.1, env(out, at, 0.06, 0.012, len * 0.6));
    }
    // The first two bars have no drums: the loudness range has something to measure.
    for (const beat of bar < 2 ? [] : [0, 2]) {
      const at = t0 + beat * BEAT;
      const k = osc('sine', 120, at, at + 0.35, env(out, at, 0.46, 0.004, 0.26));
      k.frequency.setValueAtTime(130, at);
      k.frequency.exponentialRampToValueAtTime(44, at + 0.12);
    }
    for (const beat of bar < 2 ? [] : [1, 3]) {
      const at = t0 + beat * BEAT;
      hit(at, 'bandpass', 1750, 0.22, 0.16, pan(-0.18));
      hit(at + 0.006, 'bandpass', 2150, 0.16, 0.12, pan(0.22));
    }
    for (let e = 0; e < 8; e++) {
      const at = t0 + e * (BEAT / 2) + (e % 2 ? 0.018 : 0); // a little swing
      hit(at, 'highpass', 7600, e % 2 ? 0.075 : 0.038, e % 2 ? 0.06 : 0.035, pan(e % 4 < 2 ? -0.42 : 0.42));
    }
    for (let e = 0; e < 8; e++) {
      const at = t0 + e * (BEAT / 2);
      const hz = chord.tones[ARP[(e + bar) % ARP.length]] * 2;
      const g = env(out, at, bar < 2 ? 0.06 : 0.13, 0.004, 0.32);
      osc('triangle', hz, at, at + 0.4, g);
      g.connect(send);
    }
  }

  const buffer = await ctx.startRendering();
  const n = Math.round(LOOP * RATE);
  const l = new Float32Array(n);
  const r = new Float32Array(n);
  const bl = buffer.getChannelData(0);
  const br = buffer.getChannelData(1);
  l.set(bl.subarray(0, n));
  r.set(br.subarray(0, n));
  // Fold the tail onto the start, so the loop has no seam.
  for (let i = n; i < buffer.length; i++) {
    l[i - n] += bl[i];
    r[i - n] += br[i];
  }
  // A soft clip takes the edge off the kick, then the peak goes to -1.5 dBFS.
  let peak = 0;
  for (let i = 0; i < n; i++) peak = Math.max(peak, Math.abs(l[i]), Math.abs(r[i]));
  const drive = 2.4;
  const k = Math.pow(10, -1.5 / 20) / Math.tanh(drive);
  for (let i = 0; i < n; i++) {
    l[i] = Math.tanh((l[i] / peak) * drive) * k;
    r[i] = Math.tanh((r[i] / peak) * drive) * k;
  }
  return { l, r, rate: RATE };
}
