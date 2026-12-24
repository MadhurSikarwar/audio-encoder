import { Biquad, gainToDb, TruePeakDetector } from './dsp';

const toLufs = (e: number): number => (e > 0 ? -0.691 + 10 * Math.log10(e) : -Infinity);

/** ITU-R BS.1770-4 / EBU R128 meter: momentary, short-term, gated integrated, range and true peak. */
export class LoudnessMeter {
  private s1 = new Biquad(); private s2 = new Biquad(); private hop: number; private acc = 0; private cnt = 0;
  private ring = new Float64Array(30); private hops = 0; private blocks: number[] = []; private shorts: number[] = [];
  private tl = new TruePeakDetector(); private tr = new TruePeakDetector(); private bl = new Float64Array(128); private br = new Float64Array(128);
  momentary = -Infinity; shortTerm = -Infinity; truePeak = 0; samplePeak = 0; clipped = 0;

  constructor(sr: number) {
    this.hop = Math.round(sr * 0.1);
    let K = Math.tan((Math.PI * 1681.974450955533) / sr), Q = 0.7071752369554196;
    const Vh = Math.pow(10, 3.999843853973347 / 20), Vb = Math.pow(Vh, 0.4996667741545416);
    let a = 1 + K / Q + K * K;
    this.s1.set([(Vh + (Vb * K) / Q + K * K) / a, (2 * (K * K - Vh)) / a, (Vh - (Vb * K) / Q + K * K) / a, (2 * (K * K - 1)) / a, (1 - K / Q + K * K) / a]);
    K = Math.tan((Math.PI * 38.13547087602444) / sr); Q = 0.5003270373238773; a = 1 + K / Q + K * K;
    this.s2.set([1, -2, 1, (2 * (K * K - 1)) / a, (1 - K / Q + K * K) / a]);
  }
  reset(): void {
    this.s1.reset(); this.s2.reset(); this.acc = this.cnt = this.hops = 0; this.ring.fill(0); this.blocks = []; this.shorts = [];
    this.tl.reset(); this.tr.reset(); this.momentary = this.shortTerm = -Infinity; this.truePeak = this.samplePeak = this.clipped = 0;
  }
  process(L: Float32Array, R: Float32Array, n: number): void {
    if (this.bl.length < n) { this.bl = new Float64Array(n); this.br = new Float64Array(n); }
    const { bl, br } = this;
    for (let i = 0; i < n; i++) {
      const l = L[i], r = R[i]; bl[i] = l; br[i] = r;
      const s = Math.max(Math.abs(l), Math.abs(r));
      if (s > this.samplePeak) this.samplePeak = s;
      if (s > 1) this.clipped++;
      const t = Math.max(this.tl.tick(l), this.tr.tick(r));
      if (t > this.truePeak) this.truePeak = t;
    }
    this.s1.process(bl, br, n); this.s2.process(bl, br, n);
    for (let i = 0; i < n; i++) {
      this.acc += bl[i] * bl[i] + br[i] * br[i];
      if (++this.cnt === this.hop) this.endHop();
    }
  }
  private endHop(): void {
    this.ring[this.hops++ % 30] = this.acc / this.hop; this.acc = this.cnt = 0;
    const mean = (k: number) => { let s = 0; for (let i = 1; i <= k; i++) s += this.ring[(this.hops - i + 30) % 30]; return s / k; };
    if (this.hops >= 4) { const e = mean(4); this.momentary = toLufs(e); this.blocks.push(e); }
    if (this.hops >= 30) { const e = mean(30); this.shortTerm = toLufs(e); this.shorts.push(e); }
  }
  integrated(): number {
    const g1 = this.blocks.filter((e) => toLufs(e) > -70);
    if (!g1.length) return -Infinity;
    const rel = toLufs(g1.reduce((a, b) => a + b, 0) / g1.length) - 10;
    const g2 = g1.filter((e) => toLufs(e) > rel);
    return toLufs(g2.reduce((a, b) => a + b, 0) / g2.length);
  }
  range(): number {
    const g1 = this.shorts.filter((e) => toLufs(e) > -70);
    if (g1.length < 2) return 0;
    const rel = toLufs(g1.reduce((a, b) => a + b, 0) / g1.length) - 20;
    const v = g1.map(toLufs).filter((x) => x > rel).sort((a, b) => a - b);
    return v[Math.round((v.length - 1) * 0.95)] - v[Math.round((v.length - 1) * 0.1)];
  }
  report(): LoudnessReport {
    return { integrated: this.integrated(), range: this.range(), truePeakDb: gainToDb(this.truePeak), samplePeakDb: gainToDb(this.samplePeak), clipped: this.clipped };
  }
}
export interface LoudnessReport { integrated: number; range: number; truePeakDb: number; samplePeakDb: number; clipped: number }
