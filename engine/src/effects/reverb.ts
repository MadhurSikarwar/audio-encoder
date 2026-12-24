import type { Effect } from '../../../shared/model';
import { Biquad } from '../dsp';
import { designBand } from '../filters';
import { Smooth, type Processor } from './basic';

const LINES = [0.0297, 0.0371, 0.0411, 0.0437, 0.0533, 0.0617, 0.0719, 0.0833];
const DIFF = [[0.0047, 0.0036, 0.0127, 0.0093], [0.0051, 0.0033, 0.0121, 0.0099]];

class Allpass {
  private b: Float32Array; private i = 0;
  constructor(n: number) { this.b = new Float32Array(Math.max(1, n)); }
  reset(): void { this.b.fill(0); }
  tick(x: number): number {
    const d = this.b[this.i], v = x - 0.62 * d;
    this.b[this.i] = Math.abs(v) < 1e-20 ? 0 : v;
    if (++this.i === this.b.length) this.i = 0;
    return d + 0.62 * v;
  }
}

/** Eight-line FDN with a Householder feedback matrix and frequency-dependent decay. */
export class Reverb implements Processor {
  latency = 0; reduction = 0;
  private bufs: Float32Array[]; private w = 0; private len = new Int32Array(8); private fb = new Float64Array(8); private lp = new Float64Array(8);
  private pre: [Float32Array, Float32Array]; private pw = 0; private pd = 0; private damp = 0; private hp = new Biquad();
  private ap: Allpass[][]; private mix = new Smooth(0); private width = new Smooth(1); private x = new Float64Array(8); private lc = 0;
  private il = new Float32Array(128); private ir = new Float32Array(128);
  constructor(private sr: number) {
    this.bufs = LINES.map((t) => new Float32Array(Math.ceil(t * 1.5 * sr) + 2));
    this.pre = [new Float32Array(Math.ceil(0.2 * sr) + 2), new Float32Array(Math.ceil(0.2 * sr) + 2)];
    this.ap = DIFF.map((c) => c.map((t) => new Allpass(Math.round(t * sr))));
  }
  update(e: Effect): void {
    const p = e.params;
    this.mix.target = p.mix / 100; this.width.target = p.width / 100; this.pd = Math.round((p.predelay / 1000) * this.sr);
    this.damp = Math.exp((-2 * Math.PI * Math.min(p.damping, this.sr * 0.45)) / this.sr);
    if (p.lowcut !== this.lc) { this.lc = p.lowcut; this.hp.set(designBand({ type: 'highpass', freq: p.lowcut, gain: 0, q: 0.707, slope: 12 }, this.sr)); }
    LINES.forEach((t, i) => { this.len[i] = Math.max(1, Math.round(t * p.size * this.sr)); this.fb[i] = Math.pow(10, (-3 * this.len[i]) / (this.sr * p.decay)); });
  }
  reset(): void {
    this.bufs.forEach((b) => b.fill(0)); this.pre.forEach((b) => b.fill(0)); this.lp.fill(0); this.hp.reset();
    this.ap.flat().forEach((a) => a.reset()); this.mix.snap(); this.width.snap();
  }
  process(L: Float32Array, R: Float32Array, n: number): void {
    if (this.il.length < n) { this.il = new Float32Array(n); this.ir = new Float32Array(n); }
    const { il, ir, bufs, len, fb, lp, x, damp } = this, [pl, pr] = this.pre, P = pl.length;
    for (let i = 0; i < n; i++) {
      pl[this.pw] = L[i]; pr[this.pw] = R[i];
      const r = (this.pw - this.pd + P) % P; il[i] = pl[r]; ir[i] = pr[r];
      this.pw = (this.pw + 1) % P;
    }
    this.hp.process(il, ir, n);
    const dm = this.mix.step(n, this.sr), dw = this.width.step(n, this.sr);
    let m = this.mix.cur, wd = this.width.cur;
    for (let i = 0; i < n; i++) {
      let a = il[i], b = ir[i];
      for (let k = 0; k < 4; k++) { a = this.ap[0][k].tick(a); b = this.ap[1][k].tick(b); }
      let sum = 0;
      for (let k = 0; k < 8; k++) {
        const buf = bufs[k], cap = buf.length;
        let r = this.w % cap - len[k]; if (r < 0) r += cap;
        const v = buf[r]; lp[k] = v + (lp[k] - v) * damp; x[k] = lp[k] * fb[k]; sum += x[k];
      }
      const wl = (x[0] - x[2] + x[4] - x[6]) * 0.5, wr = (x[1] - x[3] + x[5] - x[7]) * 0.5;
      sum *= 0.25;
      for (let k = 0; k < 8; k++) { const v = (k & 1 ? b : a) * 0.5 + x[k] - sum; bufs[k][this.w % bufs[k].length] = Math.abs(v) < 1e-20 ? 0 : v; }
      this.w++;
      m += dm; wd += dw;
      const mid = (wl + wr) * 0.5, side = (wl - wr) * 0.5 * wd;
      L[i] = L[i] * (1 - m * 0.5) + (mid + side) * m * 1.4; R[i] = R[i] * (1 - m * 0.5) + (mid - side) * m * 1.4;
    }
    this.mix.cur = dm === 0 ? this.mix.target : m; this.width.cur = dw === 0 ? this.width.target : wd;
  }
}
