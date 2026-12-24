import type { Effect } from '../../../shared/model';
import { Biquad, clamp, dbToGain, DelayLine, gainToDb, poleCoef, TruePeakDetector } from '../dsp';
import { designBand } from '../filters';

export interface Processor {
  /** Samples of delay introduced; reported for latency compensation. */
  readonly latency: number;
  /** Current gain reduction in dB (≤ 0) for metering. */
  reduction: number;
  update(e: Effect): void;
  process(L: Float32Array, R: Float32Array, n: number): void;
  reset(): void;
}

/** Block-rate parameter smoother, ramped per sample by callers through `step`. */
export class Smooth {
  cur = NaN;
  constructor(public target = 0) {}
  snap(): void { this.cur = this.target; }
  /** Moves toward the target and returns the per-sample increment for n samples. */
  step(n: number, sr: number, seconds = 0.012): number {
    if (Number.isNaN(this.cur)) this.cur = this.target;
    const next = Math.abs(this.target - this.cur) < 1e-6 ? this.target : this.target + (this.cur - this.target) * Math.exp(-n / (seconds * sr));
    return (next - this.cur) / n;
  }
}

interface BandState { key: string; freq: number; gain: number; q: number; sections: Biquad[] }

export class ParametricEq implements Processor {
  latency = 0; reduction = 0;
  private fx!: Effect; private states = new Map<string, BandState>(); private out = new Smooth(1);
  constructor(private sr: number) {}
  update(e: Effect): void {
    this.fx = e; this.out.target = dbToGain(e.params.output ?? 0);
    const ids = new Set(e.bands?.map((b) => b.id));
    for (const id of this.states.keys()) if (!ids.has(id)) this.states.delete(id);
  }
  reset(): void { this.states.clear(); this.out.snap(); }
  process(L: Float32Array, R: Float32Array, n: number): void {
    const k = Math.exp(-n / (0.015 * this.sr));
    for (const b of this.fx.bands ?? []) {
      const key = `${b.type}/${b.slope}`;
      let s = this.states.get(b.id);
      const gain = b.on ? b.gain : 0;
      const bell = b.type === 'peak' || b.type === 'lowshelf' || b.type === 'highshelf';
      if (!b.on && (!bell || !s || Math.abs(s.gain) < 0.01)) { if (s) this.states.delete(b.id); continue; }
      let dirty = false;
      if (!s || s.key !== key) {
        s = { key, freq: b.freq, gain: s ? s.gain : gain, q: b.q, sections: [] };
        this.states.set(b.id, s); dirty = true;
      }
      if (s.freq !== b.freq || s.gain !== gain || s.q !== b.q) {
        s.freq = Math.abs(s.freq / b.freq - 1) < 1e-4 ? b.freq : b.freq * Math.pow(s.freq / b.freq, k);
        s.gain = Math.abs(s.gain - gain) < 1e-3 ? gain : gain + (s.gain - gain) * k;
        s.q = Math.abs(s.q / b.q - 1) < 1e-3 ? b.q : b.q * Math.pow(s.q / b.q, k);
        dirty = true;
      }
      if (dirty) {
        const c = designBand({ ...b, freq: s.freq, gain: s.gain, q: s.q }, this.sr);
        while (s.sections.length < c.length / 5) s.sections.push(new Biquad());
        s.sections.length = c.length / 5;
        s.sections.forEach((x, i) => x.set(c, i * 5));
      }
      for (const x of s.sections) x.process(L, R, n);
    }
    applyGain(this.out, L, R, n, this.sr);
  }
}

export function applyGain(g: Smooth, L: Float32Array, R: Float32Array, n: number, sr: number): void {
  const d = g.step(n, sr);
  if (d === 0 && g.cur === 1) return;
  let v = g.cur;
  for (let i = 0; i < n; i++) { v += d; L[i] *= v; R[i] *= v; }
  g.cur = d === 0 ? g.target : v;
}

export class Gate implements Processor {
  latency = 0; reduction = 0;
  private open = false; private hold = 0; private env = 0; private g = 1; private first = true;
  private p: Effect['params'] = {};
  constructor(private sr: number) {}
  update(e: Effect): void { this.p = e.params; }
  reset(): void { this.open = false; this.hold = 0; this.env = 0; this.first = true; }
  process(L: Float32Array, R: Float32Array, n: number): void {
    const { threshold, range, attack, hold, release } = this.p;
    const on = dbToGain(threshold), off = dbToGain(threshold - 4), floor = dbToGain(range);
    const ka = poleCoef(attack / 1000 / 2.3, this.sr), kr = poleCoef(release / 1000 / 2.3, this.sr), kd = poleCoef(0.004, this.sr);
    const holdN = Math.round((hold / 1000) * this.sr);
    if (this.first) { this.g = floor; this.first = false; }
    let { env, g } = this;
    for (let i = 0; i < n; i++) {
      const x = Math.max(Math.abs(L[i]), Math.abs(R[i]));
      env = x > env ? x : x + (env - x) * kd;
      if (env >= on) { this.open = true; this.hold = holdN; }
      else if (this.open && env < off && --this.hold <= 0) this.open = false;
      const t = this.open ? 1 : floor;
      g = t + (g - t) * (t > g ? ka : kr);
      L[i] *= g; R[i] *= g;
    }
    this.env = env < 1e-20 ? 0 : env; this.g = g; this.reduction = gainToDb(g);
  }
}

export class Compressor implements Processor {
  latency = 0; reduction = 0;
  private gr = 0; private p: Effect['params'] = {}; private makeup = new Smooth(1); private mix = new Smooth(1);
  constructor(private sr: number) {}
  update(e: Effect): void { this.p = e.params; this.makeup.target = dbToGain(e.params.makeup); this.mix.target = e.params.mix / 100; }
  reset(): void { this.gr = 0; this.makeup.snap(); this.mix.snap(); }
  process(L: Float32Array, R: Float32Array, n: number): void {
    const { threshold, ratio, knee, attack, release } = this.p;
    const slope = 1 / Math.max(1, ratio) - 1, ka = poleCoef(attack / 1000, this.sr), kr = poleCoef(release / 1000, this.sr);
    const dm = this.makeup.step(n, this.sr), dx = this.mix.step(n, this.sr);
    let gr = this.gr, m = this.makeup.cur, x = this.mix.cur, worst = 0;
    for (let i = 0; i < n; i++) {
      const lvl = gainToDb(Math.max(Math.abs(L[i]), Math.abs(R[i])));
      const over = lvl - threshold;
      let t = 0;
      if (2 * over > knee) t = slope * over;
      else if (knee > 0 && 2 * over > -knee) t = (slope * (over + knee / 2) ** 2) / (2 * knee);
      gr = t + (gr - t) * (t < gr ? ka : kr);
      if (gr < worst) worst = gr;
      m += dm; x += dx;
      const g = 1 - x + x * m * Math.pow(10, gr / 20);
      L[i] *= g; R[i] *= g;
    }
    this.gr = gr > -1e-9 ? 0 : gr; this.makeup.cur = m; this.mix.cur = x; this.reduction = worst;
  }
}

/** Look-ahead limiter. Gain is a sliding minimum smoothed by an equal-length average, so it never overshoots. */
export class Limiter implements Processor {
  readonly latency: number; reduction = 0;
  private N: number; private W: number;
  private tl = new TruePeakDetector(); private tr = new TruePeakDetector();
  private delay: DelayLine; private avg: Float64Array; private ai = 0; private sum: number;
  private qv: Float64Array; private qt: Float64Array; private qh = 0; private qn = 0; private t = 0;
  private env = 1; private p: Effect['params'] = {}; private drive = new Smooth(1);
  private dl = new Float32Array(1); private dr = new Float32Array(1);
  constructor(private sr: number, lookahead = 0.004) {
    const la = Math.round(lookahead * sr);
    this.N = la + 1; this.W = la + 2; this.latency = la + TruePeakDetector.DELAY;
    this.delay = new DelayLine(this.latency);
    this.avg = new Float64Array(this.N).fill(1); this.sum = this.N;
    this.qv = new Float64Array(this.W + 1); this.qt = new Float64Array(this.W + 1);
  }
  update(e: Effect): void { this.p = e.params; this.drive.target = dbToGain(e.params.gain); }
  reset(): void {
    this.tl.reset(); this.tr.reset(); this.delay.reset(); this.avg.fill(1); this.sum = this.N; this.ai = 0;
    this.qh = this.qn = this.t = 0; this.env = 1; this.drive.snap();
  }
  process(L: Float32Array, R: Float32Array, n: number): void {
    if (this.dl.length < n) { this.dl = new Float32Array(n); this.dr = new Float32Array(n); }
    applyGain(this.drive, L, R, n, this.sr);
    const { dl, dr, qv, qt, avg, N, W } = this, cap = qv.length;
    this.delay.process(L, R, dl, dr, n);
    const ceil = dbToGain(this.p.ceiling), kr = poleCoef(this.p.release / 1000, this.sr);
    let worst = 1;
    for (let i = 0; i < n; i++) {
      const pk = Math.max(this.tl.tick(L[i]), this.tr.tick(R[i]));
      const need = pk > ceil ? ceil / pk : 1;
      // Monotonic queue: front holds the minimum over the last W samples.
      while (this.qn > 0 && qv[(this.qh + this.qn - 1) % cap] >= need) this.qn--;
      const tail = (this.qh + this.qn) % cap; qv[tail] = need; qt[tail] = this.t; this.qn++;
      if (qt[this.qh] <= this.t - W) { this.qh = (this.qh + 1) % cap; this.qn--; }
      this.t++;
      const min = qv[this.qh];
      this.env = min < this.env ? min : Math.min(min, 1 + (this.env - 1) * kr);
      this.sum += this.env - avg[this.ai]; avg[this.ai] = this.env;
      if (++this.ai === N) { this.ai = 0; let s = 0; for (let k = 0; k < N; k++) s += avg[k]; this.sum = s; }
      const g = Math.min(1, this.sum / N);
      if (g < worst) worst = g;
      L[i] = clamp(dl[i] * g, -ceil, ceil); R[i] = clamp(dr[i] * g, -ceil, ceil);
    }
    this.reduction = gainToDb(worst);
  }
}

export class GainFx implements Processor {
  latency = 0; reduction = 0;
  private g = new Smooth(1); private swap = false;
  constructor(private sr: number) {}
  update(e: Effect): void { this.g.target = dbToGain(e.params.gain) * (e.params.invert ? -1 : 1); this.swap = !!e.params.swap; }
  reset(): void { this.g.snap(); }
  process(L: Float32Array, R: Float32Array, n: number): void {
    applyGain(this.g, L, R, n, this.sr);
    if (this.swap) for (let i = 0; i < n; i++) { const t = L[i]; L[i] = R[i]; R[i] = t; }
  }
}

export class Width implements Processor {
  latency = 0; reduction = 0;
  private w = new Smooth(1); private hp = new Biquad(); private f = 0; private side = new Float64Array(128); private nil = new Float64Array(128);
  constructor(private sr: number) {}
  update(e: Effect): void {
    this.w.target = e.params.width / 100;
    if (this.f !== e.params.monobelow) {
      this.f = e.params.monobelow;
      if (this.f > 0) this.hp.set(designBand({ type: 'highpass', freq: this.f, gain: 0, q: 0.707, slope: 12 }, this.sr));
    }
  }
  reset(): void { this.w.snap(); this.hp.reset(); }
  process(L: Float32Array, R: Float32Array, n: number): void {
    if (this.side.length < n) { this.side = new Float64Array(n); this.nil = new Float64Array(n); }
    const { side } = this;
    for (let i = 0; i < n; i++) { side[i] = (L[i] - R[i]) * 0.5; L[i] = (L[i] + R[i]) * 0.5; }
    if (this.f > 0) { this.nil.fill(0); this.hp.process(side, this.nil, n); }
    const d = this.w.step(n, this.sr); let w = this.w.cur;
    for (let i = 0; i < n; i++) { w += d; const m = L[i], s = side[i] * w; L[i] = m + s; R[i] = m - s; }
    this.w.cur = d === 0 ? this.w.target : w;
  }
}

export class HumRemover implements Processor {
  latency = 0; reduction = 0;
  private s: Biquad[] = []; private key = '';
  constructor(private sr: number) {}
  update(e: Effect): void {
    const { freq, harmonics, depth, width } = e.params, key = `${freq}/${harmonics}/${depth}/${width}`;
    if (key === this.key) return;
    this.key = key;
    const count = Math.min(Math.round(harmonics), Math.floor((this.sr * 0.45) / freq));
    while (this.s.length < count) this.s.push(new Biquad());
    this.s.length = count;
    this.s.forEach((b, i) => {
      const f = freq * (i + 1);
      // RBJ bell bandwidth is measured at half depth; scale so `width` is the -3 dB notch width.
      b.set(designBand({ type: 'peak', freq: f, gain: depth, q: (f / width) * Math.pow(10, -depth / 40), slope: 12 }, this.sr));
    });
  }
  reset(): void { this.s.forEach((b) => b.reset()); }
  process(L: Float32Array, R: Float32Array, n: number): void { for (const b of this.s) b.process(L, R, n); }
}
