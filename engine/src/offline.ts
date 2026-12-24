import { newEffect } from '../../shared/effects';
import { dbToGain } from './dsp';
import { Limiter } from './effects/basic';
import { BLOCK, MixEngine, type EngineProject, type SourceReader } from './graph';
import { LoudnessMeter, type LoudnessReport } from './loudness';

export interface BounceOptions {
  project: EngineProject;
  start: number;
  end: number;
  /** 'master', or a track id to bounce that track post-fader without the master chain. */
  target: string;
  original?: boolean;
  /** Receives interleaved stereo; the buffer is reused between calls. */
  write(block: Float32Array): void;
  progress?(fraction: number): void;
  cancelled?(): boolean;
}

export class Cancelled extends Error { constructor() { super('Cancelled'); } }

/** Project as heard for one target. A single track is bounced even if muted. */
export function scopeProject(p: EngineProject, target: string): EngineProject {
  if (target === 'master') return p;
  const t = p.tracks.find((x) => x.id === target);
  if (!t) throw new Error('Track no longer exists');
  return { sampleRate: p.sampleRate, tracks: [{ ...t, mute: false, solo: false }], master: { volumeDb: 0, effects: [] } };
}

/** Runs the mix graph faster than real time, removing its latency so output frame 0 is timeline frame `start`. */
export function bounce(reader: SourceReader, o: BounceOptions): LoudnessReport {
  const project = scopeProject(o.project, o.target), eng = new MixEngine(project.sampleRate, reader);
  eng.setProject(project); eng.original = !!o.original;
  // Pre-roll lets gates, compressors and reverbs reach their state before a mid-timeline region.
  const lat = eng.latency, preroll = Math.min(o.start, Math.ceil((project.sampleRate * 2) / BLOCK) * BLOCK);
  const total = o.end - o.start, skip = preroll + lat;
  const L = new Float32Array(BLOCK), R = new Float32Array(BLOCK), CH = 32;
  const out = new Float32Array(BLOCK * 2 * CH); let fill = 0, done = 0, blocks = 0;
  const meter = new LoudnessMeter(project.sampleRate);
  for (let i = 0; done < total; i += BLOCK) {
    eng.process(o.start - preroll + i, BLOCK, L, R);
    const from = Math.max(0, skip - i); if (from >= BLOCK) continue;
    const n = Math.min(BLOCK - from, total - done), l = L.subarray(from, from + n), r = R.subarray(from, from + n);
    meter.process(l, r, n);
    for (let k = 0; k < n; k++) { out[fill++] = l[k]; out[fill++] = r[k]; }
    done += n;
    if (fill > out.length - BLOCK * 2 || done === total) { o.write(out.subarray(0, fill)); fill = 0; }
    if ((++blocks & 255) === 0) { if (o.cancelled?.()) throw new Cancelled(); o.progress?.(done / total); }
  }
  return meter.report();
}

/** Applies a gain and true-peak limiter to interleaved stereo blocks, latency removed. */
export class NormalizePass {
  private lim: Limiter; private gain: number; private skip: number; readonly meter: LoudnessMeter;
  constructor(sr: number, gainDb: number, ceilingDb: number) {
    this.lim = new Limiter(sr); this.lim.update(newEffect('limiter', { ceiling: ceilingDb })); this.lim.reset();
    this.gain = dbToGain(gainDb); this.skip = this.lim.latency; this.meter = new LoudnessMeter(sr);
  }
  get latency(): number { return this.lim.latency; }
  process(x: Float32Array): Float32Array {
    const n = x.length / 2, L = new Float32Array(n), R = new Float32Array(n);
    for (let i = 0; i < n; i++) { L[i] = x[2 * i] * this.gain; R[i] = x[2 * i + 1] * this.gain; }
    this.lim.process(L, R, n);
    const s = Math.min(this.skip, n); this.skip -= s;
    this.meter.process(L.subarray(s), R.subarray(s), n - s);
    const o = new Float32Array((n - s) * 2);
    for (let i = s, k = 0; i < n; i++) { o[k++] = L[i]; o[k++] = R[i]; }
    return o;
  }
}
