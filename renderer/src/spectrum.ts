import { FFT } from '../../engine/src/dsp';
import { live, onReport } from './audio';

const N = 4096, WIN = Float64Array.from({ length: N }, (_, i) => 0.5 - 0.5 * Math.cos((2 * Math.PI * i) / N));

/** Running spectrum of one tap point, in dBFS, with slow decay and a slower peak trace. */
export class LiveSpectrum {
  readonly level = new Float32Array(N / 2).fill(-120); readonly peak = new Float32Array(N / 2).fill(-120);
  private fft = new FFT(N); private buf = new Float32Array(N); private re = new Float64Array(N); private im = new Float64Array(N); private fresh = false;
  readonly close: () => void;
  constructor(from: 'tap' | 'tapMaster') {
    this.close = onReport((r) => { const x = r[from]; if (!x) return; this.buf.copyWithin(0, x.length); this.buf.set(x, N - x.length); this.fresh = true; });
  }
  tick(): void {
    const { re, im, level, peak, buf } = this;
    if (this.fresh) { for (let i = 0; i < N; i++) { re[i] = buf[i] * WIN[i]; im[i] = 0; } this.fft.forward(re, im); }
    for (let k = 0; k < N / 2; k++) { const v = this.fresh ? 10 * Math.log10((re[k] ** 2 + im[k] ** 2) * (4 / N) ** 2 + 1e-12) : -120; level[k] = Math.max(v, level[k] - 1.3); peak[k] = Math.max(level[k], peak[k] - 0.18); }
    this.fresh = false;
  }
  /** Traces a curve over a log-frequency axis; wide pixels keep the loudest bin. */
  trace(g: CanvasRenderingContext2D, a: Float32Array, w: number, lo: number, hi: number, y: (db: number) => number): void {
    g.beginPath(); const k = hi / lo, sr = live.rate;
    for (let px = 0; px <= w; px++) {
      const a0 = (lo * k ** (px / w) * N) / sr, a1 = (lo * k ** ((px + 1) / w) * N) / sr; let v = -120;
      if (a1 - a0 < 1) { const i = Math.floor(a0), t = a0 - i; v = (a[i] ?? -120) * (1 - t) + (a[i + 1] ?? -120) * t; } else for (let i = Math.floor(a0); i < a1 && i < a.length; i++) v = Math.max(v, a[i]);
      g.lineTo(px, y(v));
    }
  }
}

/** Sizes a canvas to its box at device resolution and returns a context in CSS pixels. */
export function fitCanvas(c: HTMLCanvasElement): { g: CanvasRenderingContext2D; w: number; h: number } {
  const w = c.clientWidth, h = c.clientHeight, d = devicePixelRatio, W = Math.round(w * d), H = Math.round(h * d);
  if (c.width !== W || c.height !== H) { c.width = W; c.height = H; }
  const g = c.getContext('2d')!; g.setTransform(d, 0, 0, d, 0, 0); return { g, w, h };
}
