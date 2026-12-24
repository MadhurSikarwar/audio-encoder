import type { LoudnessReport } from '../engine/src/loudness';
import type { EngineProject } from '../engine/src/graph';
import type { SourceRef } from './model';

export interface RenderRequest {
  mode: 'bounce' | 'measure' | 'noise';
  project: EngineProject;
  start: number;
  end: number;
  target: string;
  normalize?: { targetLufs: number; ceilingDb: number };
  /** noise mode: stop the track's chain before this effect. */
  effectId?: string;
  quietest?: boolean;
  /** Bypass effects and spectral edits, for A/B. */
  original?: boolean;
}
export interface RenderResult { source?: SourceRef; loudness?: LoudnessReport; profile?: number[]; gainDb?: number }

export type DialogKind = 'media' | 'project' | 'saveProject' | 'image' | 'folder' | 'export';
export interface BackendInfo { port: number; token: string }

export interface ThekaBridge {
  backend(): Promise<BackendInfo>;
  onBackend(fn: (s: { ok: boolean; info?: BackendInfo; error?: string }) => void): void;
  dialog(kind: DialogKind, opts?: { name?: string; ext?: string; dir?: string }): Promise<string[]>;
  pathFor(file: File): string;
  render(id: string, req: RenderRequest): Promise<RenderResult>;
  cancelRender(id: string): void;
  dropRender(path: string): void;
  onRenderProgress(fn: (id: string, p: number) => void): void;
  reveal(path: string): void;
  setTitle(title: string): void;
  /** Main asks before closing; the renderer answers when it is safe. */
  onCloseRequest(fn: () => void): void;
  confirmClose(): void;
  onOpenFile(fn: (path: string) => void): void;
}
declare global { interface Window { theka: ThekaBridge } }
