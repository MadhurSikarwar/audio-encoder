/// <reference lib="webworker" />
import type { SourceRef } from '../../shared/model';
import { BLOCK, MixEngine, type EngineProject, type SourceReader } from './graph';

declare const sampleRate: number;
declare function registerProcessor(name: string, c: unknown): void;
declare class AudioWorkletProcessor { readonly port: MessagePort }

/** Frames per streamed chunk. */
export const CHUNK = 32768;
const MAX_CHUNKS = 800; // about 210 MB
const REPORT = 1024;

interface Chunk { L: Float32Array; R: Float32Array; used: number }

/** Decoded chunks held in worklet memory. Missing chunks make the transport wait, never a single track. */
class ChunkStore implements SourceReader {
  private chunks = new Map<string, Chunk>(); private pending = new Map<string, number>(); private clock = 0; port: MessagePort | null = null;
  connect(port: MessagePort): void {
    this.port = port;
    port.onmessage = (e: MessageEvent<{ key: string; L?: Float32Array; R?: Float32Array }>) => {
      const { key, L, R } = e.data; this.pending.delete(key);
      if (L && R) this.chunks.set(key, { L, R, used: ++this.clock });
      if (this.chunks.size > MAX_CHUNKS) this.evict();
    };
  }
  private evict(): void {
    const old = [...this.chunks].sort((a, b) => a[1].used - b[1].used).slice(0, MAX_CHUNKS / 8);
    for (const [k] of old) this.chunks.delete(k);
  }
  request(src: SourceRef, start: number, n: number): void {
    const last = Math.min(src.frames - 1, start + n - 1);
    for (let i = Math.floor(Math.max(0, start) / CHUNK); i * CHUNK <= last; i++) {
      const key = `${src.path}#${i}`, c = this.chunks.get(key);
      if (c) { c.used = ++this.clock; continue; }
      const asked = this.pending.get(key);
      if (asked !== undefined && currentTime_() - asked < 3) continue; // retry a read that never came back
      this.pending.set(key, currentTime_());
      this.port?.postMessage({ key, path: src.path, channels: src.channels, start: i * CHUNK, frames: Math.min(CHUNK, src.frames - i * CHUNK) });
    }
  }
  ready(src: SourceRef, start: number, n: number): boolean {
    const last = Math.min(src.frames - 1, start + n - 1);
    for (let i = Math.floor(Math.max(0, start) / CHUNK); i * CHUNK <= last; i++) if (!this.chunks.has(`${src.path}#${i}`)) return false;
    return true;
  }
  read(src: SourceRef, start: number, n: number, L: Float32Array, R: Float32Array, at: number): void {
    let i = 0;
    while (i < n) {
      const f = start + i;
      if (f < 0 || f >= src.frames) { L[at + i] = 0; R[at + i] = 0; i++; continue; }
      const c = this.chunks.get(`${src.path}#${Math.floor(f / CHUNK)}`), o = f % CHUNK, m = Math.min(n - i, CHUNK - o, src.frames - f);
      if (c) for (let k = 0; k < m; k++) { L[at + i + k] = c.L[o + k]; R[at + i + k] = c.R[o + k]; }
      else for (let k = 0; k < m; k++) { L[at + i + k] = 0; R[at + i + k] = 0; }
      i += m;
    }
  }
}
const currentTime_ = (): number => (globalThis as unknown as { currentTime: number }).currentTime;

class Transport {
  playing = false; pos = 0; gain = 0; loop = { start: 0, end: 0, enabled: false };
  /** Applied once the output has faded to zero. */
  pending: (() => void) | null = null; wrapped = false; from = 0; buffering = false;
}

class ThekaProcessor extends AudioWorkletProcessor {
  private store = new ChunkStore(); private main = new MixEngine(sampleRate, this.store); private aux = new MixEngine(sampleRate, this.store);
  private project: EngineProject | null = null; private auxProject: EngineProject | null = null; private auxEnd = 0; private useAux = false;
  private t = new Transport(); private tick = 0; private since = 0; private tap = new Float32Array(REPORT); private tapMaster = new Float32Array(REPORT);

  constructor() {
    super();
    this.port.onmessage = (e) => this.message(e.data);
  }
  private get eng(): MixEngine { return this.useAux ? this.aux : this.main; }

  // eslint-disable-next-line @typescript-eslint/no-explicit-any
  private message(m: any): void {
    const t = this.t;
    switch (m.type) {
      case 'port': this.store.connect(m.port); break;
      case 'project': this.project = m.project; this.main.setProject(m.project); if (!t.playing) this.prefetch(0.6); break;
      case 'loop': t.loop = m.loop; break;
      case 'play': this.soft(() => { this.useAux = false; this.begin(m.pos); }); break;
      case 'preview': this.soft(() => { this.useAux = true; this.auxProject = m.project; this.auxEnd = m.end; this.aux.setProject(m.project); this.begin(m.pos ?? 0); }); break;
      case 'stop': this.soft(() => { const p = this.audible(); t.playing = false; t.pos = m.pos ?? p; this.useAux = false; this.report(true); }); break;
      case 'seek': this.soft(() => { t.pos = t.from = m.pos; t.wrapped = false; this.eng.reset(); this.prefetch(0.6); }); break;
      case 'original': this.main.original = m.on; this.prefetch(0.6); break;
      case 'tap': this.main.tapTarget = m.target; break;
      case 'resetLoudness': this.main.loudness.reset(); break;
    }
  }
  private begin(pos: number): void {
    const t = this.t; t.pos = t.from = pos; t.playing = true; t.wrapped = false; this.eng.reset(); this.prefetch(2.5);
  }
  /** Runs an action after a 128-sample fade so transport changes never click. */
  private soft(fn: () => void): void {
    if (this.t.playing && this.t.gain > 0) { const prev = this.t.pending; this.t.pending = () => { prev?.(); fn(); }; } else fn();
  }
  /** Timeline position currently leaving the engine. */
  private audible(): number {
    const { t } = this, p = t.pos - this.eng.latency;
    if (t.wrapped && t.loop.enabled && p < t.loop.start) return p + t.loop.end - t.loop.start;
    return Math.max(p, t.from);
  }
  private prefetch(seconds: number): void {
    const p = this.useAux ? this.auxProject : this.project; if (!p) return;
    const span = Math.round(seconds * sampleRate), { pos, loop } = this.t, orig = this.eng.original;
    const want = (a: number, b: number) => {
      for (const tr of p.tracks) for (const c of tr.clips) {
        const s = Math.max(a, c.start), e = Math.min(b, c.start + c.length);
        if (e > s) this.store.request(orig ? c.dry : c.source, c.offset + s - c.start, e - s);
      }
    };
    want(pos, pos + span);
    if (!this.useAux && loop.enabled && loop.end > pos && loop.end < pos + span) want(loop.start, loop.start + pos + span - loop.end);
  }

  process(_: Float32Array[][], outputs: Float32Array[][]): boolean {
    const L = outputs[0][0], R = outputs[0][1] ?? new Float32Array(L.length), t = this.t, eng = this.eng;
    if (t.playing) {
      if ((this.tick++ & 15) === 0) this.prefetch(2.5);
      let i = 0;
      while (i < L.length) {
        let n = Math.min(BLOCK, L.length - i);
        const looping = !this.useAux && t.loop.enabled && t.loop.end > t.loop.start && t.pos < t.loop.end;
        if (looping) n = Math.min(n, t.loop.end - t.pos);
        if (!eng.ready(t.pos, n)) { t.buffering = true; L.fill(0, i); R.fill(0, i); break; }
        t.buffering = false;
        eng.process(t.pos, n, i === 0 && n === L.length ? L : L.subarray(i, i + n), i === 0 && n === L.length ? R : R.subarray(i, i + n));
        this.collect(L, R, i, n);
        t.pos += n; i += n;
        if (looping && t.pos >= t.loop.end) { t.pos = t.loop.start; t.wrapped = true; }
      }
      const target = t.pending ? 0 : 1, d = 1 / L.length;
      for (let k = 0; k < L.length; k++) { if (t.gain !== target) t.gain = target ? Math.min(1, t.gain + d) : Math.max(0, t.gain - d); L[k] *= t.gain; R[k] *= t.gain; }
      if (t.pending && (t.gain === 0 || t.buffering)) { const f = t.pending; t.pending = null; t.gain = 0; f(); }
      if (this.useAux && t.pos >= this.auxEnd + this.aux.latency) { t.playing = false; t.gain = 0; this.useAux = false; this.report(true); }
      if (t.buffering && this.since === 0) this.report(false);
    }
    return true;
  }
  private collect(L: Float32Array, R: Float32Array, at: number, n: number): void {
    const { tapL, tapR } = this.eng;
    for (let k = 0; k < n; k++) { this.tapMaster[this.since] = (L[at + k] + R[at + k]) * 0.5; this.tap[this.since++] = (tapL[k] + tapR[k]) * 0.5; if (this.since === REPORT) { this.report(false); this.since = 0; } }
  }
  private report(stopped: boolean): void {
    const e = this.eng, m = e.takeMeters(), l = e.loudness, full = this.since === REPORT;
    this.port.postMessage({
      type: 'report', playing: this.t.playing && !stopped, preview: this.useAux, pos: stopped ? this.t.pos : this.audible(), buffering: this.t.buffering,
      master: e.masterMeter.take(), tracks: m.tracks, reduction: m.reduction, latency: e.latency,
      momentary: l.momentary, shortTerm: l.shortTerm, truePeak: l.truePeak, clipped: l.clipped, integrated: (this.tick & 63) < 8 ? l.integrated() : null,
      tap: full ? this.tap.slice() : null, tapMaster: full ? this.tapMaster.slice() : null,
    });
  }
}
registerProcessor('theka', ThekaProcessor);
