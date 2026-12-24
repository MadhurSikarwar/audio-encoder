import type { AutomationPoint, Clip, Effect, EffectType, FadeCurve, Project, SourceRef, Track } from '../../shared/model';
import { dbToGain, DelayLine } from './dsp';
import { Compressor, GainFx, Gate, HumRemover, Limiter, ParametricEq, Smooth, Width, type Processor } from './effects/basic';
import { BayanEnhancer, DayanClarity, Denoiser, TransientShaper } from './effects/tabla';
import { Reverb } from './effects/reverb';
import { LoudnessMeter } from './loudness';

export const BLOCK = 128;

export interface SourceReader {
  /** True when every frame in the range can be read right now. */
  ready(src: SourceRef, start: number, n: number): boolean;
  /** Copies frames into L/R starting at index `at`. Mono sources fill both channels. */
  read(src: SourceRef, start: number, n: number, L: Float32Array, R: Float32Array, at: number): void;
}

export type EngineProject = Pick<Project, 'sampleRate' | 'tracks' | 'master'>;

export const createProcessor = (type: EffectType, sr: number): Processor => {
  switch (type) {
    case 'eq': return new ParametricEq(sr);
    case 'gate': return new Gate(sr);
    case 'compressor': return new Compressor(sr);
    case 'limiter': return new Limiter(sr);
    case 'reverb': return new Reverb(sr);
    case 'transient': return new TransientShaper(sr);
    case 'bayan': return new BayanEnhancer(sr);
    case 'dayan': return new DayanClarity(sr);
    case 'hum': return new HumRemover(sr);
    case 'denoise': return new Denoiser();
    case 'width': return new Width(sr);
    case 'gain': return new GainFx(sr);
  }
};

/** One effect plus a latency-matched dry path, so bypass never shifts timing or clicks. */
class Slot {
  proc: Processor; private dry: DelayLine; private wet = new Smooth(1); bypass = false;
  private dl = new Float32Array(BLOCK); private dr = new Float32Array(BLOCK);
  constructor(public type: EffectType, private sr: number) { this.proc = createProcessor(type, sr); this.dry = new DelayLine(this.proc.latency); }
  reset(): void { this.proc.reset(); this.dry.reset(); this.wet.cur = NaN; }
  process(L: Float32Array, R: Float32Array, n: number, original: boolean): void {
    this.wet.target = this.bypass || original ? 0 : 1;
    const d = this.wet.step(n, this.sr, 0.008);
    const full = d === 0 && this.wet.cur === 1;
    this.dry.process(L, R, this.dl, this.dr, n);
    this.proc.process(L, R, n);
    if (full) return;
    let w = this.wet.cur;
    for (let i = 0; i < n; i++) { w += d; L[i] = this.dl[i] + (L[i] - this.dl[i]) * w; R[i] = this.dr[i] + (R[i] - this.dr[i]) * w; }
    this.wet.cur = d === 0 ? this.wet.target : w;
    if (this.wet.cur === 0) this.proc.reduction = 0;
  }
}

class Chain {
  slots = new Map<string, Slot>(); private order: Slot[] = []; latency = 0;
  constructor(private sr: number) {}
  update(fx: Effect[]): void {
    const next = new Map<string, Slot>(); this.order = [];
    for (const e of fx) {
      let s = this.slots.get(e.id);
      if (!s || s.type !== e.type) s = new Slot(e.type, this.sr);
      s.bypass = e.bypass; s.proc.update(e); next.set(e.id, s); this.order.push(s);
    }
    this.slots = next; this.latency = this.order.reduce((a, s) => a + s.proc.latency, 0);
  }
  reset(): void { this.order.forEach((s) => s.reset()); }
  process(L: Float32Array, R: Float32Array, n: number, original: boolean): void { for (const s of this.order) s.process(L, R, n, original); }
}

export class ChannelMeter {
  peakL = 0; peakR = 0; private sl = 0; private sr = 0; private n = 0; clipped = false;
  add(L: Float32Array, R: Float32Array, n: number): void {
    for (let i = 0; i < n; i++) {
      const l = Math.abs(L[i]), r = Math.abs(R[i]);
      if (l > this.peakL) this.peakL = l;
      if (r > this.peakR) this.peakR = r;
      this.sl += l * l; this.sr += r * r;
    }
    this.n += n; if (this.peakL > 1 || this.peakR > 1) this.clipped = true;
  }
  take(): [number, number, number, number, boolean] {
    const n = this.n || 1, v: [number, number, number, number, boolean] = [this.peakL, this.peakR, Math.sqrt(this.sl / n), Math.sqrt(this.sr / n), this.clipped];
    this.peakL = this.peakR = this.sl = this.sr = this.n = 0; this.clipped = false; return v;
  }
}

export const automationAt = (pts: AutomationPoint[], frame: number): number => {
  if (!pts.length) return 0;
  if (frame <= pts[0].frame) return pts[0].value;
  let lo = 0, hi = pts.length - 1;
  if (frame >= pts[hi].frame) return pts[hi].value;
  while (hi - lo > 1) { const m = (lo + hi) >> 1; if (pts[m].frame <= frame) lo = m; else hi = m; }
  const a = pts[lo], b = pts[hi];
  return a.value + ((b.value - a.value) * (frame - a.frame)) / (b.frame - a.frame);
};

const shape = (c: FadeCurve, t: number): number => (c === 'linear' ? t : c === 'equal' ? Math.sin((t * Math.PI) / 2) : t * t * (3 - 2 * t));

/** Clip gain at a frame relative to the clip start, including fades. */
export const clipGainAt = (c: Clip, i: number): number => {
  let g = 1;
  if (i < c.fadeIn) g *= shape(c.fadeCurve, (i + 0.5) / c.fadeIn);
  const left = c.length - i;
  if (left <= c.fadeOut) g *= shape(c.fadeCurve, Math.max(0, (left - 0.5) / c.fadeOut));
  return g;
};

class TrackNode {
  chain: Chain; meter = new ChannelMeter(); align = new DelayLine(0); L = new Float32Array(BLOCK); R = new Float32Array(BLOCK);
  private gl = new Smooth(1); private gr = new Smooth(1); private input = new Smooth(1); t!: Track; audible = true;
  constructor(private sr: number) { this.chain = new Chain(sr); }
  reset(): void { this.chain.reset(); this.align.reset(); this.gl.cur = this.gr.cur = this.input.cur = NaN; }

  render(reader: SourceReader, pos: number, n: number, original: boolean, tl: Float32Array, tr: Float32Array): void {
    const { L, R, t } = this;
    L.fill(0, 0, n); R.fill(0, 0, n);
    for (const c of t.clips) {
      const a = Math.max(pos, c.start), b = Math.min(pos + n, c.start + c.length);
      if (b <= a) continue;
      const m = b - a, at = a - pos, rel = a - c.start;
      reader.read(original ? c.dry : c.source, c.offset + rel, m, tl, tr, 0);
      const g = dbToGain(c.gainDb), fading = rel < c.fadeIn || c.length - rel - m < c.fadeOut;
      if (fading) for (let i = 0; i < m; i++) { const f = g * clipGainAt(c, rel + i); L[at + i] += tl[i] * f; R[at + i] += tr[i] * f; }
      else for (let i = 0; i < m; i++) { L[at + i] += tl[i] * g; R[at + i] += tr[i] * g; }
    }
    this.input.target = dbToGain(t.inputGainDb);
    ramp(this.input, this.input, L, R, n, this.sr);
    this.chain.process(L, R, n, original);
    this.align.process(L, R, L, R, n);
    // The signal here is late by the compensated latency, so automation is read at the matching time.
    const at = pos + n - this.chain.latency - this.align.length;
    const vol = this.audible ? dbToGain(t.volumeDb + automationAt(t.automation.volume, at)) : 0;
    const pan = Math.max(-1, Math.min(1, t.pan + automationAt(t.automation.pan, at)));
    this.gl.target = vol * (pan > 0 ? Math.cos((pan * Math.PI) / 2) : 1);
    this.gr.target = vol * (pan < 0 ? Math.cos((pan * Math.PI) / 2) : 1);
    ramp(this.gl, this.gr, L, R, n, this.sr);
    this.meter.add(L, R, n);
  }
}

function ramp(a: Smooth, b: Smooth, L: Float32Array, R: Float32Array, n: number, sr: number): void {
  const da = a.step(n, sr, 0.006), db = b.step(n, sr, 0.006);
  if (da === 0 && db === 0) {
    if (a.cur !== 1 || b.cur !== 1) for (let i = 0; i < n; i++) { L[i] *= a.cur; R[i] *= b.cur; }
    return;
  }
  let x = a.cur, y = b.cur;
  for (let i = 0; i < n; i++) { x += da; y += db; L[i] *= x; R[i] *= y; }
  a.cur = x; b.cur = y;
}

export class MixEngine {
  private nodes = new Map<string, TrackNode>(); private order: TrackNode[] = []; private master: Chain; private vol = new Smooth(1);
  private tl = new Float32Array(BLOCK); private tr = new Float32Array(BLOCK);
  masterMeter = new ChannelMeter(); loudness: LoudnessMeter;
  /** Plays unprocessed audio with identical timing. */
  original = false;
  tapTarget = 'master'; tapL = new Float32Array(BLOCK); tapR = new Float32Array(BLOCK);
  trackLatency = 0;

  constructor(public readonly sr: number, private reader: SourceReader) { this.master = new Chain(sr); this.loudness = new LoudnessMeter(sr); }

  get latency(): number { return this.trackLatency + this.master.latency; }

  setProject(p: EngineProject): void {
    const solo = p.tracks.some((t) => t.solo), next = new Map<string, TrackNode>(); this.order = [];
    for (const t of p.tracks) {
      const n = this.nodes.get(t.id) ?? new TrackNode(this.sr);
      n.t = t; n.audible = !t.mute && (!solo || t.solo); n.chain.update(t.effects);
      next.set(t.id, n); this.order.push(n);
    }
    this.nodes = next;
    this.trackLatency = this.order.reduce((m, n) => Math.max(m, n.chain.latency), 0);
    for (const n of this.order) { const d = this.trackLatency - n.chain.latency; if (n.align.length !== d) n.align = new DelayLine(d); }
    this.master.update(p.master.effects); this.vol.target = dbToGain(p.master.volumeDb);
  }

  /** Clears tails and parameter ramps; used on seek and before a bounce. */
  reset(): void { this.order.forEach((n) => n.reset()); this.master.reset(); this.vol.cur = NaN; }

  ready(pos: number, n: number): boolean {
    for (const t of this.order) for (const c of t.t.clips) {
      const a = Math.max(pos, c.start), b = Math.min(pos + n, c.start + c.length);
      if (b > a && !this.reader.ready(this.original ? c.dry : c.source, c.offset + a - c.start, b - a)) return false;
    }
    return true;
  }

  /** Renders n ≤ BLOCK frames of the timeline starting at pos. Output lags by `latency` frames. */
  process(pos: number, n: number, oL: Float32Array, oR: Float32Array): void {
    oL.fill(0, 0, n); oR.fill(0, 0, n);
    for (const t of this.order) {
      t.render(this.reader, pos, n, this.original, this.tl, this.tr);
      for (let i = 0; i < n; i++) { oL[i] += t.L[i]; oR[i] += t.R[i]; }
      if (t.t.id === this.tapTarget) { this.tapL.set(t.L.subarray(0, n)); this.tapR.set(t.R.subarray(0, n)); }
    }
    this.master.process(oL, oR, n, this.original);
    ramp(this.vol, this.vol, oL, oR, n, this.sr);
    this.masterMeter.add(oL, oR, n); this.loudness.process(oL, oR, n);
    if (this.tapTarget === 'master') { this.tapL.set(oL.subarray(0, n)); this.tapR.set(oR.subarray(0, n)); }
  }

  /** Peak/RMS per track id, and gain change per effect id. */
  takeMeters(): { tracks: Record<string, [number, number, number, number, boolean]>; reduction: Record<string, number> } {
    const tracks: Record<string, [number, number, number, number, boolean]> = {}, reduction: Record<string, number> = {};
    for (const [id, n] of this.nodes) { tracks[id] = n.meter.take(); for (const [fid, s] of n.chain.slots) reduction[fid] = s.proc.reduction; }
    for (const [fid, s] of this.master.slots) reduction[fid] = s.proc.reduction;
    return { tracks, reduction };
  }
}
