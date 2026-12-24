import type { EngineProject } from '../../engine/src/graph';
import type { Clip, MediaAsset } from '../../shared/model';
import { newTrack } from '../../shared/model';
import { S, set, toast, useStore } from './store';

type Meter = [number, number, number, number, boolean];
export interface Report {
  type: 'report'; playing: boolean; preview: boolean; pos: number; buffering: boolean; master: Meter; tracks: Record<string, Meter>; reduction: Record<string, number>;
  latency: number; momentary: number; shortTerm: number; truePeak: number; clipped: number; integrated: number | null; tap: Float32Array | null; tapMaster: Float32Array | null;
}

/** Values that change many times a second. Canvases read these directly; React never sees them. */
export const live = {
  pos: 0, at: 0, rate: 48000, playing: false, meters: {} as Record<string, Meter>, master: [0, 0, 0, 0, false] as Meter, reduction: {} as Record<string, number>,
  momentary: -Infinity, shortTerm: -Infinity, integrated: -Infinity, truePeak: 0, clipped: 0, latency: 0, stamp: 0,
};
const listeners = new Set<(r: Report) => void>();
export const onReport = (fn: (r: Report) => void): (() => void) => { listeners.add(fn); return () => listeners.delete(fn); };

let ctx: AudioContext | null = null, node: AudioWorkletNode | null = null, starting: Promise<void> | null = null, streamer: Worker | null = null;

/** Playhead position now, interpolated between reports and corrected for output latency. */
export function playhead(): number {
  if (!live.playing) return live.pos;
  const p = live.pos + ((performance.now() - live.at) / 1000) * live.rate, { loop } = S().project;
  return loop.enabled && live.pos < loop.end && p >= loop.end ? loop.start + (p - loop.end) : p;
}

async function start(rate: number): Promise<void> {
  if (ctx) { node?.disconnect(); streamer?.terminate(); await ctx.close(); ctx = node = null; }
  const c = new AudioContext({ sampleRate: rate, latencyHint: 0.03 });
  await c.audioWorklet.addModule('/audio/worklet.js');
  const n = new AudioWorkletNode(c, 'theka', { numberOfInputs: 0, numberOfOutputs: 1, outputChannelCount: [2] });
  streamer = new Worker('/audio/streamer.js');
  const ch = new MessageChannel();
  streamer.postMessage({ port: ch.port1 }, [ch.port1]); n.port.postMessage({ type: 'port', port: ch.port2 }, [ch.port2]);
  n.port.onmessage = (e: MessageEvent<Report>) => receive(e.data, c);
  n.onprocessorerror = () => { toast('The audio engine stopped and was restarted', 'error'); ctx = null; void ensure(); };
  n.connect(c.destination); ctx = c; node = n; live.rate = rate;
  sync(); send({ type: 'original', on: S().original }); send({ type: 'tap', target: S().selTrack ?? 'master' });
}
function ensure(): Promise<void> {
  const rate = S().project.sampleRate;
  if (ctx && ctx.sampleRate === rate) return Promise.resolve();
  return (starting ??= start(rate).catch((e: Error) => { toast(`No audio output: ${e.message}`, 'error'); throw e; }).finally(() => { starting = null; }));
}
const send = (m: unknown): void => { node?.port.postMessage(m); };

function receive(r: Report, c: AudioContext): void {
  if (!r.preview) { live.pos = Math.max(0, r.pos - (r.playing ? (c.outputLatency || 0) * c.sampleRate : 0)); live.at = performance.now(); live.playing = r.playing && !r.buffering; }
  live.meters = r.tracks; live.master = r.master; live.reduction = r.reduction; live.stamp = performance.now(); live.latency = r.latency;
  live.momentary = r.momentary; live.shortTerm = r.shortTerm; live.truePeak = r.truePeak; live.clipped = r.clipped; if (r.integrated !== null) live.integrated = r.integrated;
  const s = S();
  if (s.playing !== (r.playing && !r.preview) || s.buffering !== r.buffering) set({ playing: r.playing && !r.preview, buffering: r.buffering });
  if (s.preview && !r.playing) set({ preview: null });
  for (const fn of listeners) fn(r);
}

const sync = (): void => { const { project: p } = S(); send({ type: 'project', project: { sampleRate: p.sampleRate, tracks: p.tracks, master: p.master } satisfies EngineProject }); send({ type: 'loop', loop: p.loop }); };

export function initAudio(): void {
  let queued = false;
  useStore.subscribe((s, o) => {
    if (s.project !== o.project) {
      if (ctx && ctx.sampleRate !== s.project.sampleRate) { live.pos = 0; live.playing = false; void ensure(); } else if (!queued) { queued = true; requestAnimationFrame(() => { queued = false; sync(); }); }
    }
    if (s.original !== o.original) send({ type: 'original', on: s.original });
    if (s.selTrack !== o.selTrack) send({ type: 'tap', target: s.selTrack ?? 'master' });
  });
  void ensure().catch(() => {});
}

export async function play(from = playhead()): Promise<void> {
  await ensure(); if (ctx!.state !== 'running') await ctx!.resume();
  const { loop } = S().project; if (loop.enabled && loop.end > loop.start && (from < loop.start || from >= loop.end)) from = loop.start;
  live.pos = from; set({ preview: null }); send({ type: 'play', pos: Math.round(from) }); set({ playing: true });
}
export function stop(pos?: number): void { send({ type: 'stop', pos: pos === undefined ? undefined : Math.round(pos) }); if (pos !== undefined && !live.playing) live.pos = pos; }
export const togglePlay = (): void => { if (S().playing) stop(); else void play().catch(() => {}); };
export function seek(pos: number): void {
  const p = Math.max(0, Math.round(pos)); live.pos = p; live.at = performance.now(); send({ type: 'seek', pos: p }); set({});
  for (const fn of seekers) fn();
}
const seekers = new Set<() => void>();
export const onSeek = (fn: () => void): (() => void) => { seekers.add(fn); return () => seekers.delete(fn); };
export const resetLoudness = (): void => { send({ type: 'resetLoudness' }); live.integrated = live.momentary = live.shortTerm = -Infinity; live.truePeak = live.clipped = 0; };

/** Plays one media item on its own, outside the project. */
export async function previewMedia(m: MediaAsset): Promise<void> {
  if (S().preview === m.id) { stop(); set({ preview: null }); return; }
  await ensure(); if (ctx!.state !== 'running') await ctx!.resume();
  const clip: Clip = { id: 'p', name: m.name, mediaId: m.id, start: 0, offset: 0, length: m.source.frames, gainDb: 0, fadeIn: 0, fadeOut: 0, fadeCurve: 'linear', speed: 1, preservePitch: true, semitones: 0, spectralEdits: [], source: m.source, dry: m.source };
  const project: EngineProject = { sampleRate: S().project.sampleRate, tracks: [{ ...newTrack('preview', 0), clips: [clip] }], master: { volumeDb: 0, effects: [] } };
  send({ type: 'preview', project, end: m.source.frames }); set({ preview: m.id, playing: false });
}
