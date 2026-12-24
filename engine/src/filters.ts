import type { EqBand } from '../../shared/model';

/** Filter design. Every section is [b0, b1, b2, a1, a2] normalised by a0. */

const push = (o: number[], b0: number, b1: number, b2: number, a0: number, a1: number, a2: number) =>
  o.push(b0 / a0, b1 / a0, b2 / a0, a1 / a0, a2 / a0);

const BUTTERWORTH_Q: Record<number, number[]> = {
  24: [0.541196100146197, 1.306562964876377],
  48: [0.509795579104159, 0.601344886935045, 0.899976223136416, 2.562915447741505],
};

/** Fourth-order Butterworth band-pass or band-stop, from a second-order prototype. */
function butterBand(stop: boolean, f0: number, q: number, sr: number): number[] {
  // Pre-warp the band edges so the -3 dB points land where requested.
  const half = Math.asinh(1 / (2 * q)) / Math.LN2;
  const f1 = f0 * 2 ** -half, f2 = Math.min(f0 * 2 ** half, sr * 0.499);
  const w1 = Math.tan((Math.PI * f1) / sr), w2 = Math.tan((Math.PI * f2) / sr);
  const bw = w2 - w1, w0sq = w1 * w2;
  const out: number[] = [];
  // Prototype pole p = e^{j3pi/4}; the conjugate pole yields conjugate roots.
  const pr = -Math.SQRT1_2, pi = Math.SQRT1_2;
  // stop: s^2 - (bw/p) s + w0^2; pass: s^2 - (bw p) s + w0^2. |p| = 1 so 1/p = conj(p).
  const br = bw * pr, bi = bw * (stop ? -pi : pi);
  // roots = (B ± sqrt(B^2 - 4 w0^2)) / 2
  const dr = br * br - bi * bi - 4 * w0sq, di = 2 * br * bi;
  const mag = Math.hypot(dr, di);
  const sr1 = Math.sqrt((mag + dr) / 2), si1 = (di < 0 ? -1 : 1) * Math.sqrt((mag - dr) / 2);
  for (const sign of [1, -1]) {
    const re = (br + sign * sr1) / 2, im = (bi + sign * si1) / 2;
    // Section with poles re ± j im: s^2 + A s + B
    const A = -2 * re, B = re * re + im * im;
    const a0 = 1 + A + B, a1 = 2 * (B - 1), a2 = 1 - A + B;
    if (stop) push(out, 1 + w0sq, 2 * (w0sq - 1), 1 + w0sq, a0, a1, a2);
    else push(out, bw, 0, -bw, a0, a1, a2);
  }
  return out;
}

export function designBand(b: Pick<EqBand, 'type' | 'freq' | 'gain' | 'q' | 'slope'>, sr: number): number[] {
  const f = Math.min(Math.max(b.freq, 5), sr * 0.49);
  const w = (2 * Math.PI * f) / sr, cs = Math.cos(w), sn = Math.sin(w);
  const q = Math.max(0.05, b.q), A = Math.pow(10, b.gain / 40), out: number[] = [];
  const pass = (hp: boolean, qq: number) => {
    const al = sn / (2 * qq), k = hp ? 1 + cs : 1 - cs;
    push(out, k / 2, hp ? -k : k, k / 2, 1 + al, -2 * cs, 1 - al);
  };
  switch (b.type) {
    case 'peak': {
      const al = sn / (2 * q);
      push(out, 1 + al * A, -2 * cs, 1 - al * A, 1 + al / A, -2 * cs, 1 - al / A);
      break;
    }
    case 'lowshelf': case 'highshelf': {
      const al = sn / (2 * q), s = 2 * Math.sqrt(A) * al, h = b.type === 'highshelf' ? -1 : 1;
      push(out,
        A * (A + 1 - h * (A - 1) * cs + s), h * 2 * A * (A - 1 - h * (A + 1) * cs), A * (A + 1 - h * (A - 1) * cs - s),
        A + 1 + h * (A - 1) * cs + s, h * -2 * (A - 1 + h * (A + 1) * cs), A + 1 + h * (A - 1) * cs - s);
      break;
    }
    case 'lowpass': case 'highpass': {
      const hp = b.type === 'highpass';
      if (b.slope === 12) pass(hp, q);
      else for (const qq of BUTTERWORTH_Q[b.slope] ?? BUTTERWORTH_Q[24]) pass(hp, qq);
      break;
    }
    case 'bandpass': return butterBand(false, f, q, sr);
    case 'bandstop': return butterBand(true, f, q, sr);
    case 'notch': {
      const al = sn / (2 * q);
      push(out, 1, -2 * cs, 1, 1 + al, -2 * cs, 1 - al);
      break;
    }
  }
  return out;
}

/** Magnitude in dB of a cascade at frequency f. */
export function cascadeDb(c: ArrayLike<number>, f: number, sr: number): number {
  const w = (2 * Math.PI * f) / sr, c1 = Math.cos(w), s1 = Math.sin(w), c2 = Math.cos(2 * w), s2 = Math.sin(2 * w);
  let db = 0;
  for (let o = 0; o < c.length; o += 5) {
    const nr = c[o] + c[o + 1] * c1 + c[o + 2] * c2, ni = c[o + 1] * s1 + c[o + 2] * s2;
    const dr = 1 + c[o + 3] * c1 + c[o + 4] * c2, di = c[o + 3] * s1 + c[o + 4] * s2;
    db += 10 * Math.log10(Math.max(1e-24, nr * nr + ni * ni) / (dr * dr + di * di));
  }
  return db;
}
