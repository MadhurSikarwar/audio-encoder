import { closeSync, openSync, readSync, unlinkSync, writeSync } from 'node:fs';
import { parentPort, workerData } from 'node:worker_threads';
import { learnNoiseProfile } from '../engine/src/effects/tabla';
import type { SourceReader } from '../engine/src/graph';
import { bounce, Cancelled, NormalizePass, scopeProject } from '../engine/src/offline';
import type { RenderRequest, RenderResult } from '../shared/ipc';
import type { SourceRef } from '../shared/model';

const CHUNK = 65536;

/** Synchronous reader keeping a few chunks per source. */
class FileReader implements SourceReader {
  private files = new Map<string, { fd: number; chunks: Map<number, Float32Array> }>();
  ready(): boolean { return true; }
  read(src: SourceRef, start: number, n: number, L: Float32Array, R: Float32Array, at: number): void {
    const ch = src.channels;
    for (let i = 0; i < n;) {
      const f = start + i;
      if (f < 0 || f >= src.frames) { L[at + i] = 0; R[at + i] = 0; i++; continue; }
      const c = this.chunk(src, Math.floor(f / CHUNK)), o = f % CHUNK, m = Math.min(n - i, CHUNK - o, src.frames - f);
      for (let k = 0; k < m; k++) { L[at + i + k] = c[(o + k) * ch]; R[at + i + k] = c[(o + k) * ch + ch - 1]; }
      i += m;
    }
  }
  private chunk(src: SourceRef, i: number): Float32Array {
    let s = this.files.get(src.path);
    if (!s) this.files.set(src.path, (s = { fd: openSync(src.path, 'r'), chunks: new Map() }));
    let c = s.chunks.get(i);
    if (!c) {
      c = new Float32Array(CHUNK * src.channels);
      readSync(s.fd, new Uint8Array(c.buffer), 0, c.byteLength, i * c.byteLength);
      if (s.chunks.size >= 4) s.chunks.delete(s.chunks.keys().next().value!);
      s.chunks.set(i, c);
    }
    return c;
  }
  close(): void { for (const f of this.files.values()) closeSync(f.fd); }
}

const { req, out, flag } = workerData as { req: RenderRequest; out: string; flag: SharedArrayBuffer };
const stop = new Int32Array(flag), reader = new FileReader(), made: string[] = [];
const cancelled = () => Atomics.load(stop, 0) !== 0;
const progress = (p: number) => parentPort!.postMessage({ progress: p });
const writer = (path: string) => {
  const fd = openSync(path, 'w'); made.push(path);
  const buf = new Float32Array(1 << 18); let fill = 0;
  const flush = () => { if (fill) writeSync(fd, new Uint8Array(buf.buffer, 0, fill * 4)); fill = 0; };
  return { write(b: Float32Array) { if (fill + b.length > buf.length) flush(); if (b.length > buf.length) writeSync(fd, new Uint8Array(b.buffer, b.byteOffset, b.byteLength)); else { buf.set(b, fill); fill += b.length; } }, close() { flush(); closeSync(fd); } };
};

function run(): RenderResult {
  const { project, start, end, target } = req, frames = end - start, sr = project.sampleRate;
  if (frames <= 0) throw new Error('There is nothing to render in this range');
  if (req.mode === 'noise') {
    if (frames > sr * 120) throw new Error('Select two minutes or less');
    const p = scopeProject(project, target), t = p.tracks[0], cut = t.effects.findIndex((e) => e.id === req.effectId);
    const pre = { ...p, tracks: [{ ...t, volumeDb: 0, pan: 0, automation: { volume: [], pan: [] }, effects: t.effects.slice(0, Math.max(0, cut)) }] };
    const L = new Float32Array(frames), R = new Float32Array(frames); let k = 0;
    bounce(reader, { project: pre, start, end, target: 'master', cancelled, progress, write(b) { for (let i = 0; i < b.length; i += 2, k++) { L[k] = b[i]; R[k] = b[i + 1]; } } });
    return { profile: learnNoiseProfile(L, R, req.quietest) };
  }
  if (req.mode === 'measure') return { loudness: bounce(reader, { project, start, end, target, cancelled, progress, write() {} }) };

  const norm = req.normalize, first = norm ? out.replace(/\.f32$/, '.pre.f32') : out, w = writer(first);
  let loudness = bounce(reader, { project, start, end, target, original: req.original, cancelled, progress: (p) => progress(norm ? p * 0.85 : p), write: w.write });
  w.close();
  let gainDb = 0;
  if (norm) {
    if (!Number.isFinite(loudness.integrated)) throw new Error('The mix is silent, so its loudness cannot be normalised');
    gainDb = norm.targetLufs - loudness.integrated;
    const pass = new NormalizePass(sr, gainDb, norm.ceilingDb), o = writer(out), fd = openSync(first, 'r'), buf = new Float32Array(1 << 17); let left = frames * 2;
    for (;;) {
      if (cancelled()) throw new Cancelled();
      const n = readSync(fd, new Uint8Array(buf.buffer), 0, buf.byteLength, null) / 4; if (!n) break;
      const y = pass.process(buf.subarray(0, n)); o.write(y); left -= y.length; progress(1 - (left / (frames * 2)) * 0.15);
    }
    if (left > 0) o.write(pass.process(new Float32Array(pass.latency * 2)).slice(0, left));
    closeSync(fd); o.close(); unlinkSync(first); loudness = pass.meter.report();
  }
  return { source: { path: out, frames, channels: 2 }, loudness, gainDb };
}

try { const result = run(); reader.close(); parentPort!.postMessage({ result }); }
catch (e) {
  reader.close();
  for (const p of made) try { unlinkSync(p); } catch { /* still open or already gone */ }
  parentPort!.postMessage({ error: e instanceof Cancelled ? 'Cancelled' : (e as Error).message });
}
