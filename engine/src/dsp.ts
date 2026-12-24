/** Small DSP building blocks. No allocation in per-sample paths. */

export const dbToGain = (db: number): number => (db <= -120 ? 0 : Math.pow(10, db / 20));
export const gainToDb = (g: number): number => (g > 1e-12 ? 20 * Math.log10(g) : -240);
export const clamp = (x: number, lo: number, hi: number): number => (x < lo ? lo : x > hi ? hi : x);
/** One-pole coefficient reaching 63% in `seconds`. */
export const poleCoef = (seconds: number, sr: number): number => (seconds <= 0 ? 0 : Math.exp(-1 / (seconds * sr)));

/** Biquad section, transposed direct form II, stereo state in double precision. */
export class Biquad {
  b0 = 1; b1 = 0; b2 = 0; a1 = 0; a2 = 0;
  private l1 = 0; private l2 = 0; private r1 = 0; private r2 = 0;

  set(c: ArrayLike<number>, o = 0): void {
    this.b0 = c[o]; this.b1 = c[o + 1]; this.b2 = c[o + 2]; this.a1 = c[o + 3]; this.a2 = c[o + 4];
  }
  reset(): void { this.l1 = this.l2 = this.r1 = this.r2 = 0; }

  process(L: Float32Array | Float64Array, R: Float32Array | Float64Array, n: number): void {
    const { b0, b1, b2, a1, a2 } = this;
    let { l1, l2, r1, r2 } = this;
    for (let i = 0; i < n; i++) {
      const x = L[i], y = b0 * x + l1;
      l1 = b1 * x - a1 * y + l2; l2 = b2 * x - a2 * y; L[i] = y;
      const u = R[i], v = b0 * u + r1;
      r1 = b1 * u - a1 * v + r2; r2 = b2 * u - a2 * v; R[i] = v;
    }
    // Flush states that have decayed to nothing so silence never runs on denormals.
    this.l1 = Math.abs(l1) < 1e-25 ? 0 : l1; this.l2 = Math.abs(l2) < 1e-25 ? 0 : l2;
    this.r1 = Math.abs(r1) < 1e-25 ? 0 : r1; this.r2 = Math.abs(r2) < 1e-25 ? 0 : r2;
  }
  tickL(x: number): number {
    const y = this.b0 * x + this.l1;
    this.l1 = this.b1 * x - this.a1 * y + this.l2; this.l2 = this.b2 * x - this.a2 * y;
    return y;
  }
  tickR(x: number): number {
    const y = this.b0 * x + this.r1;
    this.r1 = this.b1 * x - this.a1 * y + this.r2; this.r2 = this.b2 * x - this.a2 * y;
    return y;
  }
}

export class DelayLine {
  private bufL: Float32Array; private bufR: Float32Array; private w = 0;
  constructor(public length: number) {
    this.bufL = new Float32Array(Math.max(1, length)); this.bufR = new Float32Array(Math.max(1, length));
  }
  reset(): void { this.bufL.fill(0); this.bufR.fill(0); this.w = 0; }
  /** Writes in and reads the signal `length` samples ago into out (in-place is allowed). */
  process(L: Float32Array, R: Float32Array, oL: Float32Array, oR: Float32Array, n: number): void {
    const d = this.length;
    if (d === 0) {
      if (oL !== L) for (let i = 0; i < n; i++) { oL[i] = L[i]; oR[i] = R[i]; }
      return;
    }
    let w = this.w; const bl = this.bufL, br = this.bufR;
    for (let i = 0; i < n; i++) {
      const l = bl[w], r = br[w];
      bl[w] = L[i]; br[w] = R[i]; oL[i] = l; oR[i] = r;
      if (++w === d) w = 0;
    }
    this.w = w;
  }
}

/** In-place radix-2 complex FFT with precomputed twiddles. */
export class FFT {
  private cos: Float64Array; private sin: Float64Array; private rev: Uint32Array;
  constructor(public readonly size: number) {
    if ((size & (size - 1)) !== 0) throw new Error('FFT size must be a power of two');
    const half = size / 2;
    this.cos = new Float64Array(half); this.sin = new Float64Array(half); this.rev = new Uint32Array(size);
    for (let i = 0; i < half; i++) { this.cos[i] = Math.cos((2 * Math.PI * i) / size); this.sin[i] = Math.sin((2 * Math.PI * i) / size); }
    const bits = Math.log2(size);
    for (let i = 0; i < size; i++) {
      let r = 0;
      for (let b = 0; b < bits; b++) if (i & (1 << b)) r |= 1 << (bits - 1 - b);
      this.rev[i] = r >>> 0;
    }
  }
  forward(re: Float64Array, im: Float64Array): void { this.run(re, im, -1); }
  inverse(re: Float64Array, im: Float64Array): void {
    this.run(re, im, 1);
    const k = 1 / this.size;
    for (let i = 0; i < this.size; i++) { re[i] *= k; im[i] *= k; }
  }
  private run(re: Float64Array, im: Float64Array, dir: number): void {
    const n = this.size, { cos, sin, rev } = this;
    for (let i = 0; i < n; i++) {
      const j = rev[i];
      if (j > i) { let t = re[i]; re[i] = re[j]; re[j] = t; t = im[i]; im[i] = im[j]; im[j] = t; }
    }
    for (let len = 2; len <= n; len <<= 1) {
      const half = len >> 1, step = n / len;
      for (let i = 0; i < n; i += len) {
        for (let j = 0, k = 0; j < half; j++, k += step) {
          const wr = cos[k], wi = dir * sin[k], a = i + j, b = a + half;
          const tr = re[b] * wr - im[b] * wi, ti = re[b] * wi + im[b] * wr;
          re[b] = re[a] - tr; im[b] = im[a] - ti; re[a] += tr; im[a] += ti;
        }
      }
    }
  }
}

const bessel0 = (x: number): number => { let s = 1, t = 1; for (let k = 1; k < 25; k++) { t *= (x / (2 * k)) ** 2; s += t; } return s; };

/** 4x Kaiser-windowed sinc interpolator used for inter-sample peak estimation (BS.1770 style). */
export class TruePeakDetector {
  static readonly TAPS = 16;
  /** Group delay of the interpolator in samples. */
  static readonly DELAY = 8;
  private static fir: Float64Array[] | null = null;
  private hist = new Float64Array(TruePeakDetector.TAPS * 2);
  private w = 0;
  private phases: Float64Array[];
  constructor() {
    const T = TruePeakDetector.TAPS;
    if (!TruePeakDetector.fir) {
      TruePeakDetector.fir = [1, 2, 3].map((p) => {
        const h = new Float64Array(T); let sum = 0;
        for (let k = 0; k < T; k++) {
          const x = k - T / 2 + p / 4;
          const w = bessel0(4 * Math.sqrt(Math.max(0, 1 - (x / (T / 2)) ** 2)));
          h[k] = (Math.abs(x) < 1e-9 ? 1 : Math.sin(Math.PI * x) / (Math.PI * x)) * w; sum += h[k];
        }
        for (let k = 0; k < T; k++) h[k] /= sum;
        return h;
      });
    }
    this.phases = TruePeakDetector.fir;
  }
  reset(): void { this.hist.fill(0); this.w = 0; }
  /** Max absolute level at the sample `DELAY` ago and its three interpolated successors. */
  tick(x: number): number {
    const T = TruePeakDetector.TAPS, h = this.hist;
    h[this.w] = x; h[this.w + T] = x;
    this.w = (this.w + 1) % T;
    const base = this.w; // oldest sample
    let m = Math.abs(h[base + T - 1 - TruePeakDetector.DELAY]);
    for (let p = 0; p < 3; p++) {
      const f = this.phases[p]; let s = 0;
      for (let k = 0; k < T; k++) s += f[k] * h[base + T - 1 - k];
      if (s < 0) s = -s;
      if (s > m) m = s;
    }
    return m;
  }
}
