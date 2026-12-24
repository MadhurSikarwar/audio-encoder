import type { BackendInfo, RenderRequest, RenderResult } from '../../shared/ipc';
import { uid, type MediaAsset, type SourceRef, type SpectralEdit, type StemName } from '../../shared/model';

export interface JobView {
  id: string; kind: string; label: string; progress: number; message: string; error: string | null; result: unknown;
  state: 'queued' | 'running' | 'done' | 'failed' | 'cancelled';
}
export class JobCancelled extends Error { constructor() { super('Cancelled'); } }

let info: BackendInfo | null = null;
let socket: WebSocket | null = null;
let ready!: () => void;
let whenReady = new Promise<void>((r) => (ready = r));
const waiting = new Map<string, { ok: (v: unknown) => void; fail: (e: Error) => void }>();
const finished = new Map<string, JobView>();
let onJob: (j: JobView) => void = () => {};
let onStatus: (ok: boolean, error?: string) => void = () => {};

export function connect(job: typeof onJob, status: typeof onStatus): void {
  onJob = job; onStatus = status;
  window.theka.onBackend((s) => { if (s.ok && s.info) attach(s.info); else { lost(s.error); } });
  window.theka.backend().then(attach, (e: Error) => lost(clean(e)));
}
const clean = (e: Error) => e.message.replace(/^Error invoking remote method '[^']+': (Error: )?/, '');

function lost(error?: string): void {
  if (info) whenReady = new Promise<void>((r) => (ready = r));
  info = null; for (const w of waiting.values()) w.fail(new Error('The processing service restarted. Try again.'));
  waiting.clear(); onStatus(false, error);
}
function attach(i: BackendInfo): void {
  if (info?.port === i.port) return;
  info = i; socket?.close();
  const s = (socket = new WebSocket(`ws://127.0.0.1:${i.port}/ws?token=${i.token}`));
  s.onopen = () => { ready(); onStatus(true); };
  s.onmessage = (e) => settle(JSON.parse(e.data) as JobView);
  s.onclose = () => { if (socket !== s || info?.port !== i.port) return; lost(); setTimeout(() => { if (!info) attach(i); }, 1000); };
}
function settle(j: JobView): void {
  onJob(j);
  if (j.state === 'queued' || j.state === 'running') return;
  const w = waiting.get(j.id);
  // A fast job can finish before the request that started it has returned.
  if (!w) { finished.set(j.id, j); if (finished.size > 100) finished.delete(finished.keys().next().value!); return; }
  waiting.delete(j.id);
  if (j.state === 'done') w.ok(j.result); else w.fail(j.state === 'cancelled' ? new JobCancelled() : new Error(j.error ?? 'Failed'));
}

async function send(method: string, path: string, body?: unknown): Promise<Response> {
  await whenReady;
  const r = await fetch(`http://127.0.0.1:${info!.port}${path}`, { method, headers: { 'content-type': 'application/json', 'x-theka-token': info!.token }, body: body === undefined ? undefined : JSON.stringify(body) });
  if (!r.ok) {
    const d = await r.json().catch(() => ({ detail: r.statusText })) as { detail: unknown };
    throw new Error(typeof d.detail === 'string' ? d.detail : 'The request was not valid');
  }
  return r;
}
export const get = async <T,>(p: string): Promise<T> => (await send('GET', p)).json() as Promise<T>;
export const post = async <T,>(p: string, b: unknown): Promise<T> => (await send('POST', p, b)).json() as Promise<T>;
export const del = async (p: string): Promise<void> => { await send('DELETE', p); };
export const bytes = async (p: string, b: unknown): Promise<Response> => send('POST', p, b);

/** Starts a job and resolves with its result. */
export async function job<T>(path: string, body: unknown, started?: (id: string) => void): Promise<T> {
  const { jobId } = await post<{ jobId: string }>(path, body); started?.(jobId);
  return new Promise<T>((ok, fail) => {
    waiting.set(jobId, { ok: ok as (v: unknown) => void, fail });
    const done = finished.get(jobId); if (done) { finished.delete(jobId); settle(done); }
  });
}

const renderProgress = new Map<string, (p: number) => void>();
export function initRenders(): void { window.theka.onRenderProgress((id, p) => renderProgress.get(id)?.(p)); }

/** Offline render on the worker thread, shown in the job list like any other job. */
export async function render(label: string, req: RenderRequest, opt: { quiet?: boolean; started?: (cancel: () => void) => void } = {}): Promise<RenderResult> {
  const id = `r${uid()}`, view: JobView = { id, kind: 'render', label, state: 'running', progress: 0, message: '', result: null, error: null };
  const show = (v: Partial<JobView>) => { Object.assign(view, v); if (!opt.quiet) onJob({ ...view }); };
  renderProgress.set(id, (p) => show({ progress: p })); show({});
  opt.started?.(() => window.theka.cancelRender(id));
  try { const r = await window.theka.render(id, req); show({ state: 'done', progress: 1 }); return r; } catch (e) {
    const m = clean(e as Error); show({ state: m === 'Cancelled' ? 'cancelled' : 'failed', error: m });
    throw m === 'Cancelled' ? new JobCancelled() : new Error(m);
  } finally { renderProgress.delete(id); }
}
export const cancelJob = (id: string): void => { if (id.startsWith('r')) window.theka.cancelRender(id); else void del(`/jobs/${id}`); };

export type Imported = Omit<MediaAsset, 'id'>;
export type Variant = { source: SourceRef; dry: SourceRef };
export interface Recipe { speed: number; preservePitch: boolean; semitones: number; spectralEdits: SpectralEdit[] }
export const renderVariant = (source: SourceRef, rate: number, r: Recipe) =>
  job<Variant>('/variant', { source, rate, speed: r.speed, preservePitch: r.preservePitch, semitones: r.semitones, spectralEdits: r.spectralEdits });
export interface SeparationInfo { available: boolean; gpu: { name: string; vram: number } | null; models: Record<string, { label: string; stems: StemName[]; note: string }> }
