import type { SourceRef } from '../../shared/model';
import { bytes } from './api';

export interface Peaks { channels: number; levels: { factor: number; count: number; data: Int16Array }[] }
const SCALE = 1 / 16384;
const cache = new Map<string, Peaks | null>(), raw = new Map<string, Float32Array | null>();
const watchers = new Set<() => void>();
export const onPeaks = (fn: () => void): (() => void) => { watchers.add(fn); return () => watchers.delete(fn); };
const changed = () => watchers.forEach((f) => f());

export function peaksFor(src: SourceRef): Peaks | null {
  const hit = cache.get(src.path); if (hit !== undefined) return hit;
  cache.set(src.path, null);
  bytes('/peaks', src).then(async (r) => {
    const b = await r.arrayBuffer(), h = new Int32Array(b, 0, 2), meta = new Int32Array(b, 8, h[1] * 2), channels = h[0]; let off = 8 + h[1] * 8;
    const levels = Array.from({ length: h[1] }, (_, i) => { const count = meta[i * 2 + 1], data = new Int16Array(b, off, count * channels * 2); off += count * channels * 4; return { factor: meta[i * 2], count, data }; });
    cache.set(src.path, { channels, levels }); changed();
  }).catch(() => { setTimeout(() => cache.delete(src.path), 3000); });
  return null;
}

const RAW = 65536;
function rawChunk(src: SourceRef, i: number): Float32Array | null {
  const key = `${src.path}#${i}`, hit = raw.get(key); if (hit !== undefined) return hit;
  raw.set(key, null); if (raw.size > 160) raw.delete(raw.keys().next().value!);
  const n = Math.min(RAW, src.frames - i * RAW); if (n <= 0) return null;
  const q = new URLSearchParams({ path: src.path, start: String(i * RAW * src.channels * 4), bytes: String(n * src.channels * 4) });
  fetch(`/pcm?${q}`).then(async (r) => { if (r.ok) { raw.set(key, new Float32Array(await r.arrayBuffer())); changed(); } }).catch(() => raw.delete(key));
  return null;
}
export const sampleAt = (src: SourceRef, ch: number, f: number): number | null => {
  if (f < 0 || f >= src.frames) return 0;
  const c = rawChunk(src, Math.floor(f / RAW)); return c ? c[(f % RAW) * src.channels + ch] : null;
};

/** Min and max of [a, b) for one channel, from the coarsest level that still resolves the span. */
export function rangeOf(src: SourceRef, p: Peaks, ch: number, a: number, b: number, out: [number, number]): boolean {
  const span = b - a;
  if (span < p.levels[0].factor) {
    let lo = Infinity, hi = -Infinity;
    for (let f = Math.floor(a); f < b; f++) { const v = sampleAt(src, ch, f); if (v === null) return false; if (v < lo) lo = v; if (v > hi) hi = v; }
    out[0] = lo; out[1] = hi; return true;
  }
  let l = p.levels[0]; for (const x of p.levels) if (x.factor <= span) l = x;
  const i0 = Math.max(0, Math.floor(a / l.factor)), i1 = Math.min(l.count, Math.max(i0 + 1, Math.ceil(b / l.factor))); let lo = 0, hi = 0;
  for (let i = i0; i < i1; i++) { const o = (i * p.channels + ch) * 2; if (l.data[o] < lo) lo = l.data[o]; if (l.data[o + 1] > hi) hi = l.data[o + 1]; }
  out[0] = lo * SCALE; out[1] = hi * SCALE; return true;
}
