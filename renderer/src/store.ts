import { produce } from 'immer';
import { create } from 'zustand';
import { newProject, type Clip, type Effect, type Project, type Track } from '../../shared/model';
import type { JobView } from './api';

export interface SpectralSelection { start: number; end: number; low: number; high: number }
export type SpecMode = 'clip' | 'track' | 'master' | 'live';
export interface SpecSettings { mode: SpecMode; fft: number; overlap: number; window: string; log: boolean; min: number; max: number; low: number; high: number; channel: 'mix' | 'left' | 'right' | 'side' }
export type DialogName = 'export' | 'separate' | 'shortcuts' | 'recover' | 'confirmClose' | 'align' | null;
export interface Toast { id: number; text: string; kind: 'info' | 'error'; action?: { label: string; run: () => void } }
export interface MenuItem { label: string; run?: () => void; key?: string; disabled?: boolean; danger?: boolean; checked?: boolean; sep?: boolean }

interface State {
  project: Project; path: string | null; savedRef: Project; past: Project[]; future: Project[];
  selClips: string[]; selTrack: string | null; range: { start: number; end: number } | null; spectral: SpectralSelection | null;
  view: { start: number; fpp: number }; tool: 'select' | 'split'; snap: boolean; follow: boolean;
  /** Track id → automation lane being edited. */
  lanes: Record<string, 'volume' | 'pan'>;
  playing: boolean; preview: string | null; original: boolean; buffering: boolean;
  jobs: Record<string, JobView>; toasts: Toast[]; dialog: DialogName; dialogArg: string | null; menu: { x: number; y: number; items: MenuItem[] } | null;
  service: { ok: boolean; error?: string }; spec: SpecSettings; savedAt: number | null;
}

const first = newProject();
export const useStore = create<State>()(() => ({
  project: first, path: null, savedRef: first, past: [], future: [],
  selClips: [], selTrack: null, range: null, spectral: null,
  view: { start: 0, fpp: 1200 }, tool: 'select', snap: true, follow: true, lanes: {},
  playing: false, preview: null, original: false, buffering: false,
  jobs: {}, toasts: [], dialog: null, dialogArg: null, menu: null, service: { ok: false }, savedAt: null,
  spec: { mode: 'clip', fft: 2048, overlap: 4, window: 'hann', log: true, min: -90, max: -10, low: 30, high: 20000, channel: 'mix' },
}));
export const S = () => useStore.getState();
export const set = useStore.setState;

let lastKey: string | undefined, lastTime = 0;
/** Applies an undoable change. Edits sharing a key within a second, or during one pointer drag, become one undo step. */
export function edit(fn: (p: Project) => void, key?: string): void {
  const s = S(), next = produce(s.project, (d) => { fn(d as Project); });
  if (next === s.project) return;
  const now = performance.now(), merge = key !== undefined && key === lastKey && (key.startsWith('drag') || now - lastTime < 1000) && s.past.length > 0;
  lastKey = key; lastTime = now;
  set({ project: next, past: merge ? s.past : [...s.past.slice(-199), s.project], future: [] });
  prune();
}
/** Drops selections that point at things which no longer exist. */
function prune(): void {
  const { project: p, selClips, selTrack } = S(), ids = new Set(p.tracks.flatMap((t) => t.clips.map((c) => c.id)));
  const keep = selClips.filter((c) => ids.has(c)), track = selTrack === 'master' || p.tracks.some((t) => t.id === selTrack) ? selTrack : null;
  if (keep.length !== selClips.length || track !== selTrack) set({ selClips: keep, selTrack: track });
}
export function undo(): void { const s = S(), p = s.past.at(-1); if (!p) return; lastKey = undefined; set({ project: p, past: s.past.slice(0, -1), future: [s.project, ...s.future] }); prune(); }
export function redo(): void { const s = S(), p = s.future[0]; if (!p) return; lastKey = undefined; set({ project: p, past: [...s.past, s.project], future: s.future.slice(1) }); prune(); }

export function resetProject(p: Project, path: string | null, dirty = false): void {
  lastKey = undefined;
  set({ project: p, path, savedRef: dirty ? first : p, past: [], future: [], selClips: [], selTrack: p.tracks[0]?.id ?? null, range: null, spectral: null, lanes: {}, original: false, savedAt: null });
}
export const isDirty = (s = S()): boolean => s.project !== s.savedRef;

export const findClip = (p: Project, id: string | undefined): { clip: Clip; track: Track } | null => {
  if (id) for (const track of p.tracks) { const clip = track.clips.find((c) => c.id === id); if (clip) return { clip, track }; }
  return null;
};
export const chainOf = (p: Project, target: string): Effect[] | undefined => (target === 'master' ? p.master.effects : p.tracks.find((t) => t.id === target)?.effects);

let toastId = 0;
export function toast(text: string, kind: Toast['kind'] = 'info', action?: Toast['action']): void {
  const id = ++toastId; set((s) => ({ toasts: [...s.toasts.slice(-3), { id, text, kind, action }] }));
  setTimeout(() => set((s) => ({ toasts: s.toasts.filter((t) => t.id !== id) })), kind === 'error' ? 9000 : 5000);
}
export const fail = (e: unknown): void => { const m = (e as Error).message; if (m !== 'Cancelled') toast(m, 'error'); };

export const formatTime = (frames: number, sr: number, digits = 3): string => {
  const s = Math.max(0, frames) / sr, m = Math.floor(s / 60);
  return `${m}:${(s - m * 60).toFixed(digits).padStart(digits ? digits + 3 : 2, '0')}`;
};
