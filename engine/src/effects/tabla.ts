import type { Effect } from '../../../shared/model';
import { Biquad, clamp, dbToGain, FFT, gainToDb, poleCoef } from '../dsp';
import { designBand } from '../filters';
import { Smooth, applyGain, type Processor } from './basic';

/** Attack/sustain gain from envelope differences, so it follows stroke shape and not loudness. */
class TransientCore {
  private ff = 0; private fs = 0; private rf = 0; private rs = 0; private g = 0;
  private kFast: number; private kSlow: number; private kRel: number; private kLong: number; private kG: number;
  constructor(sr: number) {
    this.kFast = poleCoef(0.0004, sr); this.kSlow = poleCoef(0.02, sr); this.kRel = poleCoef(0.045, sr);
    this.kLong = poleCoef(0.35, sr); this.kG = poleCoef(0.0004, sr);
  }
  reset(): void { this.ff = this.fs = this.rf = this.rs = this.g = 0; }
  /** Gain in dB for detector input x ≥ 0; attack and sustain are -1..1. */
  tick(x: number, attack: number, sustain: number): number {
    const e = 1e-4; // -80 dB floor keeps background noise from being shaped
    this.ff = x + (this.ff - x) * (x > this.ff ? this.kFast : this.kRel);
    this.fs = x + (this.fs - x) * (x > this.fs ? this.kSlow : this.kRel);
    this.rf = x + (this.rf - x) * (x > this.rf ? this.kFast : this.kRel);
    this.rs = x + (this.rs - x) * (x > this.rs ? this.kFast : this.kLong);
    let t = 0;
    if (attack !== 0) t += attack * Math.min(15, 8.686 * Math.log((this.ff + e) / (this.fs + e)));
    if (sustain !== 0) t += sustain * Math.min(15, 8.686 * Math.log((this.rs + e) / (this.rf + e)));
    this.g = t + (this.g - t) * this.kG;
    return this.g;
  }
}

export class TransientShaper implements Processor {
  latency = 0; reduction = 0;
  private core: TransientCore; private a = 0; private s = 0; private out = new Smooth(1);
  constructor(private sr: number) { this.core = new TransientCore(sr); }
  update(e: Effect): void { this.a = e.params.attack / 100; this.s = e.params.sustain / 100; this.out.target = dbToGain(e.params.output); }
  reset(): void { this.core.reset(); this.out.snap(); }
  process(L: Float32Array, R: Float32Array, n: number): void {
    let last = 0;
    for (let i = 0; i < n; i++) {
      last = this.core.tick(Math.max(Math.abs(L[i]), Math.abs(R[i])), this.a, this.s);
      if (last !== 0) { const g = Math.pow(10, last / 20); L[i] *= g; R[i] *= g; }
    }
    this.reduction = last; applyGain(this.out, L, R, n, this.sr);
  }
}

export class BayanEnhancer implements Processor {
  latency = 0; reduction = 0;
  private bell = new Biquad(); private sub = new Biquad(); private lp = [new Biquad(), new Biquad()]; private hp = new Biquad(); private top = new Biquad();
  private el = 0; private er = 0; private amt = new Smooth(0); private key = ''; private kr: number;
  private bl = new Float64Array(128); private br = new Float64Array(128);
  constructor(private sr: number) { this.kr = poleCoef(0.03, sr); }
  update(e: Effect): void {
    const { freq, boost, harmonics, subcut } = e.params, key = `${freq}/${boost}/${subcut}`;
    this.amt.target = harmonics / 100;
    if (key === this.key) return;
    this.key = key;
    const b = (type: 'peak' | 'highpass' | 'lowpass', f: number, gain = 0, q = 0.707, slope: 12 | 24 = 12) => designBand({ type, freq: f, gain, q, slope }, this.sr);
    this.bell.set(b('peak', freq, boost, 0.8)); this.sub.set(b('highpass', subcut));
    const lp = b('lowpass', freq * 1.7, 0, 0.707, 24); this.lp[0].set(lp); this.lp[1].set(lp, 5);
    this.hp.set(b('highpass', freq * 1.4)); this.top.set(b('lowpass', freq * 8));
  }
  reset(): void { [this.bell, this.sub, ...this.lp, this.hp, this.top].forEach((x) => x.reset()); this.el = this.er = 0; this.amt.snap(); }
  process(L: Float32Array, R: Float32Array, n: number): void {
    if (this.bl.length < n) { this.bl = new Float64Array(n); this.br = new Float64Array(n); }
    const { bl, br, kr } = this;
    this.sub.process(L, R, n);
    for (let i = 0; i < n; i++) { bl[i] = L[i]; br[i] = R[i]; }
    this.lp[0].process(bl, br, n); this.lp[1].process(bl, br, n);
    // Chebyshev T2 and T3 on the normalised band add 2nd and 3rd harmonics at a level-independent ratio.
    let { el, er } = this;
    for (let i = 0; i < n; i++) {
      const a = Math.abs(bl[i]), c = Math.abs(br[i]);
      el = a > el ? a : a + (el - a) * kr; er = c > er ? c : c + (er - c) * kr;
      const u = el > 1e-7 ? bl[i] / el : 0, v = er > 1e-7 ? br[i] / er : 0;
      bl[i] = el * (0.6 * (2 * u * u - 1) + 0.4 * (4 * u * u * u - 3 * u));
      br[i] = er * (0.6 * (2 * v * v - 1) + 0.4 * (4 * v * v * v - 3 * v));
    }
    this.el = el < 1e-20 ? 0 : el; this.er = er < 1e-20 ? 0 : er;
    this.hp.process(bl, br, n); this.top.process(bl, br, n);
    this.bell.process(L, R, n);
    const d = this.amt.step(n, this.sr); let m = this.amt.cur;
    for (let i = 0; i < n; i++) { m += d; L[i] += bl[i] * m; R[i] += br[i] * m; }
    this.amt.cur = d === 0 ? this.amt.target : m;
  }
}

/** Splits at `freq` with a complementary high band (x − LP), so neutral settings are an exact pass-through. */
export class DayanClarity implements Processor {
  latency = 0; reduction = 0;
  private lp = new Biquad(); private core: TransientCore; private f = 0; private att = 0;
  private pres = new Smooth(1); private edge = new Smooth(0); private hl = new Float64Array(128); private hr = new Float64Array(128);
  constructor(private sr: number) { this.core = new TransientCore(sr); }
  update(e: Effect): void {
    const { freq, attack, presence, harmonics } = e.params;
    if (freq !== this.f) { this.f = freq; this.lp.set(designBand({ type: 'lowpass', freq, gain: 0, q: 0.6, slope: 12 }, this.sr)); }
    this.att = attack / 100; this.pres.target = dbToGain(presence); this.edge.target = harmonics / 100;
  }
  reset(): void { this.lp.reset(); this.core.reset(); this.pres.snap(); this.edge.snap(); }
  process(L: Float32Array, R: Float32Array, n: number): void {
    if (this.hl.length < n) { this.hl = new Float64Array(n); this.hr = new Float64Array(n); }
    const { hl, hr } = this;
    for (let i = 0; i < n; i++) { hl[i] = L[i]; hr[i] = R[i]; }
    this.lp.process(hl, hr, n);
    const dp = this.pres.step(n, this.sr), de = this.edge.step(n, this.sr);
    let p = this.pres.cur, h = this.edge.cur, db = 0;
    for (let i = 0; i < n; i++) {
      const a = L[i] - hl[i], b = R[i] - hr[i];
      db = this.core.tick(Math.max(Math.abs(a), Math.abs(b)), this.att, 0);
      p += dp; h += de;
      const g = p * (db === 0 ? 1 : Math.pow(10, db / 20)) - 1;
      let x = a * g, y = b * g;
      if (h > 0) { x += h * 0.5 * (Math.tanh(4 * a) - a); y += h * 0.5 * (Math.tanh(4 * b) - b); }
      L[i] += x; R[i] += y;
    }
    this.pres.cur = dp === 0 ? this.pres.target : p; this.edge.cur = de === 0 ? this.edge.target : h; this.reduction = db;
  }
}

export const DENOISE_FFT = 2048;
const HOP = DENOISE_FFT / 4;
const denoiseWindow = (() => {
  const w = new Float64Array(DENOISE_FFT);
  for (let i = 0; i < DENOISE_FFT; i++) w[i] = Math.sqrt(0.5 - 0.5 * Math.cos((2 * Math.PI * i) / DENOISE_FFT));
  return w;
})();

/** Per-bin noise power (|L|²+|R|², dB). With `quietest` only the lowest-energy tenth of frames is averaged. */
export function learnNoiseProfile(L: Float32Array, R: Float32Array, quietest = false): number[] {
  const N = DENOISE_FFT, fft = new FFT(N), re = new Float64Array(N), im = new Float64Array(N), H = N / 2 + 1;
  const starts: number[] = [];
  for (let s = 0; s + N <= L.length; s += HOP) starts.push(s);
  if (!starts.length) throw new Error(`Select at least ${N} samples of noise`);
  let use = starts;
  if (quietest) {
    const e = starts.map((s) => { let x = 0; for (let i = s; i < s + N; i += 2) x += L[i] * L[i] + R[i] * R[i]; return { s, x }; });
    // Digital silence carries no information about the room.
    const live = e.filter((v) => v.x > 1e-12).sort((a, b) => a.x - b.x);
    if (!live.length) throw new Error('The audio is silent, so there is no noise to learn');
    use = live.slice(0, Math.max(4, Math.floor(live.length / 10))).map((v) => v.s);
  }
  const acc = new Float64Array(H);
  for (const s of use) {
    for (let i = 0; i < N; i++) { re[i] = L[s + i] * denoiseWindow[i]; im[i] = R[s + i] * denoiseWindow[i]; }
    fft.forward(re, im);
    for (let k = 0; k < H; k++) { const j = (N - k) % N; acc[k] += (re[k] ** 2 + im[k] ** 2 + re[j] ** 2 + im[j] ** 2) / 2; }
  }
  return Array.from(acc, (x) => Math.round(1000 * Math.log10(x / use.length + 1e-20)) / 100);
}

/** STFT noise reduction with decision-directed Wiener gains. L and R share one complex FFT. */
export class Denoiser implements Processor {
  readonly latency = DENOISE_FFT; reduction = 0;
  private fft = new FFT(DENOISE_FFT); private re = new Float64Array(DENOISE_FFT); private im = new Float64Array(DENOISE_FFT);
  private inL = new Float64Array(DENOISE_FFT); private inR = new Float64Array(DENOISE_FFT);
  private ovL = new Float64Array(DENOISE_FFT); private ovR = new Float64Array(DENOISE_FFT);
  private w = 0; private prev = new Float64Array(DENOISE_FFT / 2 + 1); private g = new Float64Array(DENOISE_FFT / 2 + 1);
  private noise: Float64Array | null = null; private src: number[] | undefined; private lastE = 0; private hold = 0;
  private p: Effect['params'] = {};
  update(e: Effect): void {
    this.p = e.params;
    if (e.profile !== this.src) {
      this.src = e.profile;
      this.noise = e.profile?.length === DENOISE_FFT / 2 + 1 ? Float64Array.from(e.profile, (d) => Math.pow(10, d / 10)) : null;
    }
  }
  reset(): void { [this.inL, this.inR, this.ovL, this.ovR, this.prev].forEach((a) => a.fill(0)); this.w = 0; this.lastE = 0; this.hold = 0; }
  process(L: Float32Array, R: Float32Array, n: number): void {
    const M = DENOISE_FFT - 1;
    for (let i = 0; i < n; i++) {
      const w = this.w;
      const ol = this.ovL[w], or = this.ovR[w];
      this.ovL[w] = 0; this.ovR[w] = 0;
      this.inL[w] = L[i]; this.inR[w] = R[i]; L[i] = ol; R[i] = or;
      this.w = (w + 1) & M;
      if ((this.w & (HOP - 1)) === 0) this.frame();
    }
  }
  private frame(): void {
    const N = DENOISE_FFT, M = N - 1, H = N / 2 + 1, { re, im, g, prev, noise } = this;
    for (let i = 0; i < N; i++) { const j = (this.w + i) & M; re[i] = this.inL[j] * denoiseWindow[i]; im[i] = this.inR[j] * denoiseWindow[i]; }
    if (noise) {
      this.fft.forward(re, im);
      const over = Math.pow(10, this.p.sensitivity / 10), floor = dbToGain(-this.p.reduction);
      let e = 0, sumG = 0;
      for (let k = 0; k < H; k++) {
        const j = (N - k) & M, P = (re[k] ** 2 + im[k] ** 2 + re[j] ** 2 + im[j] ** 2) / 2;
        e += P;
        const post = P / (noise[k] * over + 1e-20), inst = Math.max(0, post - 1);
        const xi = Math.max(0.94 * prev[k] + 0.06 * inst, 0.35 * inst);
        const x = xi / (1 + xi);
        prev[k] = x * x * post; g[k] = x;
      }
      // An onset raises frame energy sharply. Hold the gains open for the four frames that overlap it.
      if (e > 2.5 * this.lastE && e > 1e-9) this.hold = 4;
      this.lastE = e;
      const keep = this.hold > 0 ? this.p.transients / 100 : 0; if (this.hold > 0) this.hold--;
      let a = g[0], b = g[0];
      for (let k = 0; k < H; k++) {
        const c = k + 1 < H ? g[k + 1] : g[k];
        const s = clamp(0.25 * a + 0.5 * b + 0.25 * c, floor, 1), v = s + (1 - s) * keep;
        a = b; b = c; sumG += v;
        re[k] *= v; im[k] *= v;
        if (k > 0 && k < N / 2) { re[N - k] *= v; im[N - k] *= v; }
      }
      this.reduction = gainToDb(sumG / H);
      this.fft.inverse(re, im);
    } else this.reduction = 0;
    for (let i = 0; i < N; i++) { const j = (this.w + i) & M; this.ovL[j] += 0.5 * re[i] * denoiseWindow[i]; this.ovR[j] += 0.5 * im[i] * denoiseWindow[i]; }
  }
}
