import type { EngineProject } from '../../engine/src/graph';
import { cloneEffects, newEffect } from '../../shared/effects';
import { newProject, newTrack, projectEnd, uid, type Clip, type Effect, type EffectType, type ExportSettings, type Marker, type MarkerKind, type MediaAsset, type Project, type SourceRef, type StemName, type Track } from '../../shared/model';
import { del, get, job, post, render, renderVariant, type Imported, type Recipe } from './api';
import { live, playhead, seek, stop } from './audio';
import { chainOf, edit, fail, findClip, isDirty, resetProject, S, set, toast, undo, type SpectralSelection } from './store';

const MEDIA_EXT = /\.(mp3|wav|flac|aac|m4a|ogg|opus|mp4|mov|mkv|avi|webm)$/i;
const RATES = [44100, 48000, 88200, 96000, 192000];
export const engineProject = (p: Project = S().project): EngineProject => ({ sampleRate: p.sampleRate, tracks: p.tracks, master: p.master });

/* ---------- media ---------- */
const newClip = (m: MediaAsset, start: number): Clip => ({
  id: uid(), name: m.name, mediaId: m.id, start: Math.max(0, Math.round(start)), offset: 0, length: m.source.frames, gainDb: 0, fadeIn: 0, fadeOut: 0, fadeCurve: 'equal',
  speed: 1, preservePitch: true, semitones: 0, spectralEdits: [], source: m.source, dry: m.source,
});

/** Imports files. With `place`, each file also becomes a clip, on the given track or on new tracks. */
export async function importFiles(paths: string[], place?: { frame: number; trackId?: string }): Promise<void> {
  const ok = paths.filter((p) => MEDIA_EXT.test(p));
  if (ok.length < paths.length) toast(`Skipped ${paths.length - ok.length} file(s) that are not supported audio or video`, 'error');
  if (!ok.length) return;
  if (!Object.keys(S().project.media).length) {
    // The first file sets the project rate, so the main recording is never resampled.
    try { const i = await post<{ sampleRate: number }>('/probe', { path: ok[0], rate: 48000 }); const r = RATES.includes(i.sampleRate) ? i.sampleRate : 48000; if (r !== S().project.sampleRate) edit((p) => { p.sampleRate = r; p.exportSettings.sampleRate = r; }); } catch (e) { fail(e); }
  }
  const rate = S().project.sampleRate, id = S().project.id;
  let target = place?.trackId;
  await Promise.all(ok.map(async (path) => {
    try {
      const m: MediaAsset = { ...(await job<Imported>('/import', { path, rate })), id: uid() };
      if (S().project.id !== id) return;
      edit((p) => {
        const same = Object.values(p.media).find((x) => x.hash === m.hash && x.kind !== 'stem'), media = same ?? m;
        if (!same) p.media[m.id] = m;
        if (!place) return;
        const clip = newClip(media, place.frame); let t = p.tracks.find((x) => x.id === target); target = undefined;
        if (!t) { t = newTrack(media.name, p.tracks.length); p.tracks.push(t); t = p.tracks[p.tracks.length - 1]; }
        t.clips.push(clip);
      });
      if (!S().selTrack) set({ selTrack: S().project.tracks[0]?.id ?? null });
      if (m.info.channels > 2) toast(`${m.name} has ${m.info.channels} channels and was folded down to stereo`);
    } catch (e) { fail(e); }
  }));
}
export function placeMedia(mediaId: string, frame = playhead(), trackId?: string): void {
  const m = S().project.media[mediaId]; if (!m) return; const clip = newClip(m, frame), track = newTrack(m.name, S().project.tracks.length); let id = track.id;
  edit((p) => { const t = p.tracks.find((x) => x.id === trackId); if (t) { t.clips.push(clip); id = t.id; } else p.tracks.push({ ...track, clips: [clip] }); });
  set({ selClips: [clip.id], selTrack: id });
}
export function removeMedia(id: string): void {
  edit((p) => {
    const gone = new Set([id, ...Object.values(p.media).filter((m) => m.stem?.parentId === id).map((m) => m.id)]);
    for (const g of gone) delete p.media[g];
    for (const t of p.tracks) t.clips = t.clips.filter((c) => !gone.has(c.mediaId));
  });
}
export async function extractOriginal(m: MediaAsset): Promise<void> {
  const [dir] = await window.theka.dialog('folder'); if (!dir) return;
  try { const r = await job<{ path: string; codec: string }>('/extract', { project: { path: m.originalPath }, path: dir }); toast(`Copied the ${r.codec.toUpperCase()} audio without re-encoding`, 'info', { label: 'Show in folder', run: () => window.theka.reveal(r.path) }); } catch (e) { fail(e); }
}

/* ---------- tracks ---------- */
export function addTrack(): void { const t = newTrack(`Track ${S().project.tracks.length + 1}`, S().project.tracks.length); edit((p) => { p.tracks.push(t); }); set({ selTrack: t.id }); }
export const editTrack = (id: string, fn: (t: Track) => void, key?: string): void => edit((p) => { const t = p.tracks.find((x) => x.id === id); if (t) fn(t); }, key && `${key}:${id}`);
export const removeTrack = (id: string): void => edit((p) => { p.tracks = p.tracks.filter((t) => t.id !== id); });
export const moveTrack = (id: string, by: number): void => edit((p) => { const i = p.tracks.findIndex((t) => t.id === id), j = i + by; if (i < 0 || j < 0 || j >= p.tracks.length) return; const [t] = p.tracks.splice(i, 1); p.tracks.splice(j, 0, t); });
export function duplicateTrack(id: string): void {
  edit((p) => { const i = p.tracks.findIndex((t) => t.id === id); if (i < 0) return; const t = structuredClone(JSON.parse(JSON.stringify(p.tracks[i])) as Track); t.id = uid(); t.name += ' copy'; t.effects = cloneEffects(t.effects); t.clips.forEach((c) => { c.id = uid(); }); p.tracks.splice(i + 1, 0, t); });
}

/* ---------- clips ---------- */
export const editClip = (id: string, fn: (c: Clip) => void, key?: string): void => edit((p) => { for (const t of p.tracks) { const c = t.clips.find((x) => x.id === id); if (c) fn(c); } }, key && `${key}:${id}`);

/** Cuts one clip in two; fades stay on the outer edges. */
const cut = (c: Clip, at: number): Clip | null => {
  const d = Math.round(at) - c.start; if (d <= 0 || d >= c.length) return null;
  const right: Clip = { ...(JSON.parse(JSON.stringify(c)) as Clip), id: uid(), start: c.start + d, offset: c.offset + d, length: c.length - d, fadeIn: 0 };
  right.fadeOut = Math.min(right.fadeOut, right.length); c.length = d; c.fadeOut = 0; c.fadeIn = Math.min(c.fadeIn, d); return right;
};
/** Splits the selected clips at a frame, or every clip under it when nothing is selected. */
export function splitAt(frame = playhead(), only?: string): void {
  const sel = only ? [only] : S().selClips;
  edit((p) => { for (const t of p.tracks) for (const c of [...t.clips]) { if (sel.length && !sel.includes(c.id)) continue; const r = cut(c, frame); if (r) t.clips.push(r); } });
}
export function deleteSelection(): void {
  const { selClips, range } = S();
  if (selClips.length) edit((p) => { for (const t of p.tracks) t.clips = t.clips.filter((c) => !selClips.includes(c.id)); });
  else if (range) clearRange();
}
/** Removes audio inside the time selection from the selected track, or all tracks. Nothing moves. */
export function clearRange(): void {
  const { range: r, selTrack } = S(); if (!r) return;
  edit((p) => { for (const t of p.tracks) { if (selTrack && selTrack !== 'master' && t.id !== selTrack) continue; for (const c of [...t.clips]) { const a = cut(c, r.start); if (a) t.clips.push(a); } for (const c of [...t.clips]) { const b = cut(c, r.end); if (b) t.clips.push(b); } t.clips = t.clips.filter((c) => c.start < r.start || c.start + c.length > r.end); } });
}
/** Keeps only the part of the selected clips inside the time selection. */
export function cropToRange(): void {
  const { range: r, selClips } = S(); if (!r) { toast('Drag across the ruler to choose what to keep first'); return; }
  edit((p) => { for (const t of p.tracks) for (const c of t.clips) { if (!selClips.includes(c.id)) continue; const a = Math.max(c.start, r.start), b = Math.min(c.start + c.length, r.end); if (b > a) trim(c, a, b); } });
}
export function trim(c: Clip, a: number, b: number): void {
  const s = Math.max(a, c.start - c.offset, 0), e = Math.min(b, c.start - c.offset + c.source.frames); if (e - s < 16) return;
  c.offset += s - c.start; c.length = e - s; c.start = s; c.fadeIn = Math.min(c.fadeIn, c.length); c.fadeOut = Math.min(c.fadeOut, c.length - c.fadeIn);
}
export function duplicateClips(): void {
  const ids: string[] = [], { selClips } = S();
  edit((p) => {
    const all = p.tracks.flatMap((t) => t.clips.filter((c) => selClips.includes(c.id))); if (!all.length) return;
    const by = Math.max(...all.map((c) => c.start + c.length)) - Math.min(...all.map((c) => c.start));
    for (const t of p.tracks) for (const c of [...t.clips]) if (selClips.includes(c.id)) { const d = { ...(JSON.parse(JSON.stringify(c)) as Clip), id: uid(), start: c.start + by }; t.clips.push(d); ids.push(d.id); }
  });
  if (ids.length) set({ selClips: ids });
}

/* ---------- rendered clip recipes ---------- */
const queue = new Map<string, Promise<void>>();
/** Re-renders a clip with changed speed, pitch or spectral edits, then commits it as one undo step. */
export function changeRecipe(id: string, patch: (c: Clip) => Partial<Recipe>): Promise<void> {
  const next = (queue.get(id) ?? Promise.resolve()).then(async () => {
    const f = findClip(S().project, id); if (!f) return;
    const { clip } = f, m = S().project.media[clip.mediaId], r: Recipe = { speed: clip.speed, preservePitch: clip.preservePitch, semitones: clip.semitones, spectralEdits: clip.spectralEdits, ...patch(clip) };
    const v = await renderVariant(m.source, S().project.sampleRate, r);
    editClip(id, (c) => {
      const k = c.speed / r.speed, w = (x: number) => Math.round(x * k);
      if (k !== 1) { c.offset = Math.min(w(c.offset), v.source.frames - 1); c.length = Math.min(Math.max(1, w(c.length)), v.source.frames - c.offset); c.fadeIn = Math.min(w(c.fadeIn), c.length); c.fadeOut = Math.min(w(c.fadeOut), c.length - c.fadeIn); }
      Object.assign(c, r, v);
    });
  }).catch(fail);
  queue.set(id, next); return next;
}
/** Applies a gain to the selected time-frequency region of every clip it covers. */
export async function applySpectral(sel: SpectralSelection, gainDb: number): Promise<void> {
  const { project: p, spec, selClips, selTrack } = S();
  const targets = spec.mode === 'clip' ? p.tracks.flatMap((t) => t.clips).filter((c) => c.id === selClips[0]) : (p.tracks.find((t) => t.id === selTrack)?.clips ?? []);
  const hit = targets.filter((c) => c.start < sel.end && c.start + c.length > sel.start);
  if (!hit.length) { toast('The selection does not cover any audio'); return; }
  await Promise.all(hit.map((c) => {
    const a = Math.max(sel.start, c.start), b = Math.min(sel.end, c.start + c.length), at = (f: number) => Math.round((f - c.start + c.offset) * c.speed), k = 2 ** (c.semitones / 12) * (c.preservePitch ? 1 : c.speed);
    return changeRecipe(c.id, (x) => ({ spectralEdits: [...x.spectralEdits, { id: uid(), start: at(a), end: at(b), low: sel.low / k, high: sel.high / k, gainDb, fftSize: Math.min(8192, Math.max(512, spec.fft)) }] }));
  }));
}

/* ---------- effects ---------- */
export const editEffect = (target: string, id: string, fn: (e: Effect) => void, key?: string): void => edit((p) => { const e = chainOf(p, target)?.find((x) => x.id === id); if (e) fn(e); }, key && `${key}:${id}`);
export const addEffect = (target: string, type: EffectType): void => edit((p) => { chainOf(p, target)?.push(newEffect(type)); });
export const removeEffect = (target: string, id: string): void => edit((p) => { const c = chainOf(p, target); const i = c?.findIndex((e) => e.id === id) ?? -1; if (i >= 0) c!.splice(i, 1); });
export const moveEffect = (target: string, id: string, to: number): void => edit((p) => { const c = chainOf(p, target); if (!c) return; const i = c.findIndex((e) => e.id === id); if (i < 0) return; const [e] = c.splice(i, 1); c.splice(Math.max(0, Math.min(c.length, to)), 0, e); });
export const bypassAll = (target: string, bypass: boolean): void => edit((p) => { chainOf(p, target)?.forEach((e) => { e.bypass = bypass; }); });
export const loadChain = (target: string, fx: Effect[]): void => { const copy = cloneEffects(JSON.parse(JSON.stringify(fx)) as Effect[]); edit((p) => { const c = chainOf(p, target); if (c) c.splice(0, c.length, ...copy); }); };

/** Learns the noise floor from the time selection, or from the quietest moments of the track. */
export async function learnNoise(target: string, effectId: string): Promise<void> {
  const { project: p, range } = S(), t = p.tracks.find((x) => x.id === target); if (!t?.clips.length) { toast('This track has no audio to learn from'); return; }
  const a = Math.min(...t.clips.map((c) => c.start)), b = Math.max(...t.clips.map((c) => c.start + c.length)), sr = p.sampleRate;
  const r = range ? { start: range.start, end: range.end } : { start: a, end: Math.min(b, a + sr * 60) };
  try {
    const { profile } = await render('Learn noise', { mode: 'noise', project: engineProject(), ...r, target, effectId, quietest: !range });
    editEffect(target, effectId, (e) => { e.profile = profile; }); toast(range ? 'Learned noise from the selection' : 'Learned noise from the quietest moments');
  } catch (e) { fail(e); }
}

/** Sets clip gain so the clip alone measures at the target loudness, backing off if peaks would clip. */
export async function normalizeClip(id: string, target: number): Promise<void> {
  const f = findClip(S().project, id); if (!f) return;
  const c: Clip = { ...f.clip, gainDb: 0 }, p: EngineProject = { sampleRate: S().project.sampleRate, tracks: [{ ...newTrack('m', 0), clips: [c] }], master: { volumeDb: 0, effects: [] } };
  try {
    const { loudness: l } = await render('Measure loudness', { mode: 'measure', project: p, start: c.start, end: c.start + c.length, target: 'master' });
    if (!l || !Number.isFinite(l.integrated)) { toast('This clip is too short or too quiet to measure', 'error'); return; }
    const want = target - l.integrated, g = Math.min(want, -1 - l.truePeakDb);
    editClip(id, (x) => { x.gainDb = Math.round(g * 100) / 100; });
    toast(g < want ? `Set to ${(l.integrated + g).toFixed(1)} LUFS; going louder would clip. Use a limiter to reach ${target}.` : `Set to ${target} LUFS`);
  } catch (e) { fail(e); }
}

/* ---------- markers, tempo and sync ---------- */
export const addMarker = (kind: MarkerKind = 'transition', frame = playhead()): void => edit((p) => { p.markers.push({ id: uid(), frame: Math.max(0, Math.round(frame)), kind, label: '' }); });
export const editMarker = (id: string, fn: (m: Marker) => void, key?: string): void => edit((p) => { const m = p.markers.find((x) => x.id === id); if (m) fn(m); }, key && `${key}:${id}`);
export const removeMarker = (id: string): void => edit((p) => { p.markers = p.markers.filter((m) => m.id !== id); });

export async function detectBeats(clipId: string): Promise<void> {
  const f = findClip(S().project, clipId); if (!f) return; const { clip: c } = f;
  try {
    const r = await job<{ bpm: number; beats: number[] }>('/beats', { source: c.source, start: c.offset, end: c.offset + c.length, rate: S().project.sampleRate });
    edit((p) => {
      p.markers = p.markers.filter((m) => m.kind !== 'beat');
      for (const b of r.beats) p.markers.push({ id: uid(), frame: b - c.offset + c.start, kind: 'beat', label: '' });
      p.tempo = { bpm: r.bpm, offset: r.beats.length ? r.beats[0] - c.offset + c.start : 0 };
    });
    toast(`Found ${r.beats.length} beats at ${r.bpm} BPM`);
  } catch (e) { fail(e); }
}
export async function alignClip(id: string, refId: string): Promise<void> {
  const a = findClip(S().project, refId), b = findClip(S().project, id); if (!a || !b) return;
  try {
    const r = await job<{ offset: number; confidence: number; method: string }>('/align', { reference: a.clip.dry, referenceRange: [a.clip.offset, a.clip.offset + a.clip.length], target: b.clip.dry, targetRange: [b.clip.offset, b.clip.offset + b.clip.length], rate: S().project.sampleRate });
    const start = a.clip.start + r.offset, sr = S().project.sampleRate;
    editClip(id, (c) => { if (start < 0) { trim(c, c.start - start, c.start + c.length); c.start = 0; } else c.start = start; });
    const weak = r.confidence < 0.15;
    toast(`${r.method === 'waveform' ? 'Matched the song heard in the take' : 'Matched by rhythm'}. ${weak ? 'The match is weak, so check it by ear.' : `Moved to ${(Math.max(0, start) / sr).toFixed(3)} s.`}`, weak ? 'error' : 'info', { label: 'Undo', run: undo });
  } catch (e) { fail(e); }
}

/* ---------- separation ---------- */
export interface SeparateOptions { mediaId: string; model: string; device: 'auto' | 'cuda' | 'cpu'; shifts: number; drumsDb: number; place: boolean }
export async function separateMedia(o: SeparateOptions): Promise<void> {
  const src = S().project.media[o.mediaId]; if (!src) return; const id = S().project.id, sr = S().project.sampleRate;
  try {
    const r = await job<{ stems: { name: StemName; source: SourceRef }[]; device: string; cached: boolean }>('/separate', { source: src.source, rate: sr, model: o.model, device: o.device, shifts: o.shifts, name: src.name });
    if (S().project.id !== id) return;
    const uses = o.place ? S().project.tracks.flatMap((t) => t.clips.filter((c) => c.mediaId === o.mediaId).map((c) => ({ ...c, from: t.id }))) : [];
    const variants = await Promise.all(r.stems.map((s) => Promise.all(uses.map((c) => (c.speed === 1 && c.semitones === 0 ? { source: s.source, dry: s.source } : renderVariant(s.source, sr, { speed: c.speed, preservePitch: c.preservePitch, semitones: c.semitones, spectralEdits: [] }))))));
    edit((p) => {
      let at = uses.length ? p.tracks.findIndex((t) => t.id === uses[0].from) + 1 : p.tracks.length;
      r.stems.forEach((s, i) => {
        const old = Object.values(p.media).find((m) => m.stem?.parentId === o.mediaId && m.stem.model === o.model && m.stem.name === s.name);
        const m: MediaAsset = old ?? { id: uid(), name: `${src.name} ${s.name}`, kind: 'stem', originalPath: src.originalPath, hash: `${src.hash}:${o.model}:${s.name}`, source: s.source, info: { ...JSON.parse(JSON.stringify(src.info)), channels: 2, codec: 'pcm_f32le', bitDepth: 32 }, stem: { parentId: o.mediaId, name: s.name, model: o.model } };
        if (!old) p.media[m.id] = m;
        if (!o.place) return;
        const t = newTrack(`${s.name[0].toUpperCase()}${s.name.slice(1)}`, at); if (s.name === 'drums') t.volumeDb = o.drumsDb;
        t.clips = uses.length ? uses.map(({ from: _, ...c }, k) => ({ ...(JSON.parse(JSON.stringify(c)) as Clip), id: uid(), mediaId: m.id, name: m.name, spectralEdits: [], ...variants[i][k] })) : [newClip(m, 0)];
        p.tracks.splice(at++, 0, t);
      });
      for (const u of uses) { const t = p.tracks.find((x) => x.id === u.from); if (t) t.mute = true; }
    });
    toast(`Separated ${src.name} into ${r.stems.length} stems${r.cached ? ' (from cache)' : r.device === 'cuda' ? ' on the GPU' : ' on the CPU'}${uses.length ? '. The original track is muted.' : ''}`);
  } catch (e) { fail(e); }
}

/* ---------- export ---------- */
export type ExportScope = { kind: 'mix' } | { kind: 'range' } | { kind: 'tracks'; ids: string[] } | { kind: 'media'; ids: string[] };
export interface Exported { path: string; bytes: number; codec: string; sampleRate: number; channels: number; bitRate: number | null; bitDepth: number | null; duration: number; clipped: number; lufs: number | null; truePeak: number | null }
const safe = (s: string) => s.replace(/[<>:"/\\|?*\u0000-\u001f]/g, '_').trim() || 'Untitled';
export const EXTENSION: Record<ExportSettings['format'], string> = { wav: 'wav', flac: 'flac', mp3: 'mp3', aac: 'm4a', opus: 'opus', mp4: 'mp4' };

export function exportRange(scope: ExportScope, tail: number): { start: number; end: number } {
  const { project: p, range } = S(); if (scope.kind === 'range' && range) return range;
  return { start: 0, end: projectEnd(p) + Math.round(tail * p.sampleRate) };
}
export async function runExport(scope: ExportScope, s: ExportSettings, videoSize: string): Promise<Exported[]> {
  const p = S().project, ext = EXTENSION[s.format]; await post('/encode/validate', s);
  const jobs = scope.kind === 'tracks' ? p.tracks.filter((t) => scope.ids.includes(t.id)).map((t) => ({ name: t.name, target: t.id })) : scope.kind === 'media' ? scope.ids.map((id) => ({ name: p.media[id].name, target: id })) : [{ name: p.name, target: 'master' }];
  let paths: string[];
  if (jobs.length === 1) paths = await window.theka.dialog('export', { name: safe(jobs[0].name), ext });
  else { const [dir] = await window.theka.dialog('folder'); const used = new Map<string, number>(); paths = dir ? jobs.map((j) => { const n = safe(`${p.name} - ${j.name}`), k = (used.get(n) ?? 0) + 1; used.set(n, k); return `${dir}\\${n}${k > 1 ? ` ${k}` : ''}.${ext}`; }) : []; }
  if (!paths.length) return [];
  const out: Exported[] = [], range = exportRange(scope, s.tail);
  for (let i = 0; i < jobs.length; i++) {
    const j = jobs[i], media = scope.kind === 'media' ? p.media[j.target] : null; let src: SourceRef, lufs: number | null = null, tp: number | null = null;
    if (media && !s.normalize) src = media.source; // untouched stems go straight to the encoder
    else {
      const project = media ? { sampleRate: p.sampleRate, tracks: [{ ...newTrack('x', 0), clips: [newClip(media, 0)] }], master: { volumeDb: 0, effects: [] } } : engineProject(p);
      const r = await render(`Render ${j.name}`, { mode: 'bounce', project, target: media ? 'master' : j.target, ...(media ? { start: 0, end: media.source.frames } : range), normalize: s.normalize ? { targetLufs: s.targetLufs, ceilingDb: s.ceilingDb } : undefined });
      src = r.source!; lufs = r.loudness!.integrated; tp = r.loudness!.truePeakDb;
    }
    const metadata = { ...s.metadata, title: jobs.length > 1 ? j.name : s.metadata.title || p.name };
    const e = await job<Omit<Exported, 'lufs' | 'truePeak'>>('/encode', { source: src, rate: p.sampleRate, settings: { ...s, metadata }, outPath: paths[i], videoSize, deleteSource: !media || s.normalize });
    out.push({ ...e, lufs, truePeak: tp });
  }
  return out;
}

/* ---------- projects ---------- */
export async function saveProject(as = false): Promise<boolean> {
  let { path } = S(); const project = S().project;
  if (!path || as) { [path] = await window.theka.dialog('saveProject', { name: safe(project.name) }); if (!path) return false; }
  const name = path.split(/[\\/]/).pop()!.replace(/\.theka$/i, ''), named = project.name === 'Untitled cover' ? { ...project, name } : project;
  try { const r = await post<{ path: string }>('/project/save', { path, project: named }); if (S().project === project) set({ project: named, savedRef: named, path: r.path, savedAt: Date.now() }); else set({ savedRef: named, path: r.path }); return true; } catch (e) { fail(e); return false; }
}
const confirmDiscard = async (): Promise<boolean> => { if (!isDirty()) return true; return new Promise((ok) => { discardAnswer = ok; set({ dialog: 'confirmClose' }); }); };
let discardAnswer: ((v: boolean) => void) | null = null;
export async function answerDiscard(a: 'save' | 'discard' | 'cancel'): Promise<void> {
  const f = discardAnswer; discardAnswer = null; set({ dialog: null });
  if (a === 'discard') await del(`/autosave/${S().project.id}`).catch(() => {});
  f?.(a === 'discard' || (a === 'save' && (await saveProject())));
}
export async function newDocument(): Promise<void> { if (!(await confirmDiscard())) return; stop(0); live.pos = 0; resetProject(newProject(), null); set({ view: { start: 0, fpp: 1200 } }); }
interface Restored { project: Project; missing: string[]; path?: string | null }
function opened(r: Restored, path: string | null, dirty: boolean): void {
  stop(0); live.pos = 0; resetProject(r.project, path, dirty); fitView(); seek(0);
  if (r.missing.length) toast(`Could not find: ${r.missing.join(', ')}. Those clips are silent until the files are back.`, 'error');
}
export async function openProject(path?: string): Promise<void> {
  if (!(await confirmDiscard())) return;
  if (!path) [path] = await window.theka.dialog('project'); if (!path) return;
  try { opened(await job<Restored>('/project/load', { path }), path, false); } catch (e) { fail(e); }
}
export async function recover(id: string): Promise<void> { try { const r = await job<Restored>(`/autosave/${id}/restore`, {}); opened(r, r.path ?? null, true); set({ dialog: null }); } catch (e) { fail(e); } }
export async function collectMedia(): Promise<void> {
  if (!S().path && !(await saveProject())) return;
  try { const r = await job<{ paths: Record<string, string>; folder: string }>('/project/collect', { path: S().path, project: S().project }); edit((p) => { for (const [id, path] of Object.entries(r.paths)) if (p.media[id]) p.media[id].originalPath = path; }); await saveProject(); toast('Copied the original recordings next to the project', 'info', { label: 'Show in folder', run: () => window.theka.reveal(r.folder) }); } catch (e) { fail(e); }
}
export async function requestClose(): Promise<void> { if (await confirmDiscard()) window.theka.confirmClose(); }

let lastAuto: Project | null = null;
/** Writes a recovery copy a few seconds after edits settle, and at least every 30 seconds while editing. */
export function initAutosave(): void {
  setInterval(() => {
    const s = S(); if (!s.service.ok || !isDirty(s) || s.project === lastAuto || (!s.project.tracks.length && !Object.keys(s.project.media).length)) return;
    const p = s.project; lastAuto = p; post('/autosave', { project: p, path: s.path }).then(() => set({ savedAt: Date.now() })).catch(() => { lastAuto = null; });
  }, 5000);
}
export const recentProjects = () => get<{ path: string; name: string; opened: number }[]>('/project/recent');

/* ---------- view ---------- */
export const viewWidth = { px: 1000 };
export function fitView(): void { const end = projectEnd(S().project) || S().project.sampleRate * 30; set({ view: { start: 0, fpp: Math.max(0.02, (end * 1.04) / viewWidth.px) } }); }
export function zoom(factor: number, anchorPx = viewWidth.px / 2): void {
  const { start, fpp } = S().view, max = Math.max(4000, (projectEnd(S().project) * 4) / viewWidth.px), next = Math.min(max, Math.max(0.02, fpp * factor)); set({ view: { start: Math.max(0, start + anchorPx * (fpp - next)), fpp: next } });
}
export function zoomToRange(): void { const { range } = S(); if (range && range.end > range.start) set({ view: { start: Math.max(0, range.start - (range.end - range.start) * 0.05), fpp: Math.max(0.02, ((range.end - range.start) * 1.1) / viewWidth.px) } }); else fitView(); }
export function loopRange(): void { const { range, project: p } = S(); if (p.loop.enabled) edit((d) => { d.loop.enabled = false; }); else if (range) edit((d) => { d.loop = { ...range, enabled: true }; }); else if (p.loop.end > p.loop.start) edit((d) => { d.loop.enabled = true; }); else toast('Drag across the ruler to choose a loop region first'); }
