import { newTrack, type Clip, type SourceRef, type Track } from '../../shared/model';
import type { EngineProject, SourceReader } from '../src/graph';
import { bounce, type BounceOptions } from '../src/offline';

export const SR = 48000;

/** Deterministic noise so failures reproduce. */
export const rng = (seed = 1) => () => { seed = (seed * 1664525 + 1013904223) >>> 0; return seed / 2 ** 32; };
export const noise = (n: number, amp = 0.3, seed = 1) => { const r = rng(seed); return Float32Array.from({ length: n }, () => (r() * 2 - 1) * amp); };
export const sine = (n: number, f: number, amp = 0.5, sr = SR) => Float32Array.from({ length: n }, (_, i) => amp * Math.sin((2 * Math.PI * f * i) / sr));
export const impulse = (n: number, at: number, amp = 1) => { const x = new Float32Array(n); x[at] = amp; return x; };

export class MemReader implements SourceReader {
  data = new Map<string, [Float32Array, Float32Array]>();
  add(path: string, L: Float32Array, R = L): SourceRef { this.data.set(path, [L, R]); return { path, frames: L.length, channels: 2 }; }
  ready() { return true; }
  read(s: SourceRef, start: number, n: number, L: Float32Array, R: Float32Array, at: number) {
    const [l, r] = this.data.get(s.path)!;
    for (let i = 0; i < n; i++) { L[at + i] = l[start + i] ?? 0; R[at + i] = r[start + i] ?? 0; }
  }
}
export const clip = (source: SourceRef, start = 0, over: Partial<Clip> = {}): Clip => ({
  id: 'c' + Math.random(), name: 'c', mediaId: 'm', start, offset: 0, length: source.frames, gainDb: 0, fadeIn: 0, fadeOut: 0, fadeCurve: 'linear',
  speed: 1, preservePitch: true, semitones: 0, spectralEdits: [], source, dry: source, ...over,
});
export const track = (clips: Clip[], over: Partial<Track> = {}): Track => ({ ...newTrack('t', 0), clips, ...over });
export const project = (tracks: Track[], master: EngineProject['master'] = { volumeDb: 0, effects: [] }): EngineProject => ({ sampleRate: SR, tracks, master });

export function run(reader: SourceReader, p: EngineProject, end: number, o: Partial<BounceOptions> = {}) {
  const start = o.start ?? 0, L = new Float32Array(end - start), R = new Float32Array(end - start); let k = 0;
  const report = bounce(reader, { project: p, start, end, target: 'master', ...o, write(b) { for (let i = 0; i < b.length; i += 2, k++) { L[k] = b[i]; R[k] = b[i + 1]; } } });
  return { L, R, report, written: k };
}
export const rmsDb = (x: Float32Array, a = 0, b = x.length) => { let s = 0; for (let i = a; i < b; i++) s += x[i] * x[i]; return 10 * Math.log10(s / (b - a) + 1e-30); };
/** Level of one frequency by Goertzel projection over an integer number of periods where possible. */
export const toneDb = (x: Float32Array, f: number, a = 0, b = x.length) => {
  let c = 0, s = 0, w = 0;
  for (let i = a; i < b; i++) { const h = 0.5 - 0.5 * Math.cos((2 * Math.PI * (i - a)) / (b - a)); c += h * x[i] * Math.cos((2 * Math.PI * f * i) / SR); s += h * x[i] * Math.sin((2 * Math.PI * f * i) / SR); w += h; }
  return 20 * Math.log10((2 * Math.hypot(c, s)) / w + 1e-15);
};
export const maxDiff = (a: Float32Array, b: Float32Array, from = 0, to = Math.min(a.length, b.length)) => { let m = 0; for (let i = from; i < to; i++) m = Math.max(m, Math.abs(a[i] - b[i])); return m; };
