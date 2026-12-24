/** All timeline positions and lengths are integer frames at Project.sampleRate. */

export interface SourceRef {
  /** Interleaved float32 little-endian PCM at the project rate. */
  path: string;
  frames: number;
  channels: 1 | 2;
}

export type StemName = 'vocals' | 'drums' | 'bass' | 'guitar' | 'piano' | 'other';

export interface MediaAsset {
  id: string;
  name: string;
  kind: 'audio' | 'video' | 'stem';
  originalPath: string;
  hash: string;
  source: SourceRef;
  info: {
    codec: string;
    sampleRate: number;
    channels: number;
    bitDepth: number | null;
    bitRate: number | null;
    duration: number;
    container: string;
  };
  stem?: { parentId: string; name: StemName; model: string };
}

export interface SpectralEdit {
  id: string;
  /** Frames in the base (unstretched) media source. */
  start: number;
  end: number;
  low: number;
  high: number;
  gainDb: number;
  fftSize: number;
}

export type FadeCurve = 'linear' | 'equal' | 'smooth';

export interface Clip {
  id: string;
  name: string;
  mediaId: string;
  start: number;
  /** First frame used, in frames of `source`. */
  offset: number;
  length: number;
  gainDb: number;
  fadeIn: number;
  fadeOut: number;
  fadeCurve: FadeCurve;
  speed: number;
  preservePitch: boolean;
  semitones: number;
  spectralEdits: SpectralEdit[];
  /** Rendered recipe (spectral edits + speed + pitch). */
  source: SourceRef;
  /** Same timing without spectral edits, used by A/B. */
  dry: SourceRef;
}

export type EffectType =
  | 'eq' | 'gate' | 'compressor' | 'limiter' | 'reverb' | 'transient'
  | 'bayan' | 'dayan' | 'hum' | 'denoise' | 'width' | 'gain';

export type BandType =
  | 'peak' | 'lowshelf' | 'highshelf' | 'lowpass' | 'highpass' | 'bandpass' | 'bandstop' | 'notch';

export interface EqBand {
  id: string;
  type: BandType;
  freq: number;
  gain: number;
  q: number;
  /** dB per octave, low-pass and high-pass only. */
  slope: 12 | 24 | 48;
  on: boolean;
}

export interface Effect {
  id: string;
  type: EffectType;
  bypass: boolean;
  params: Record<string, number>;
  bands?: EqBand[];
  /** Denoiser only: learned noise magnitude per FFT bin, in dB. */
  profile?: number[];
}

export interface AutomationPoint { frame: number; value: number }

export interface Track {
  id: string;
  name: string;
  color: string;
  height: number;
  inputGainDb: number;
  volumeDb: number;
  pan: number;
  mute: boolean;
  solo: boolean;
  effects: Effect[];
  clips: Clip[];
  automation: { volume: AutomationPoint[]; pan: AutomationPoint[] };
}

export type MarkerKind = 'beat' | 'transition' | 'sync';
export interface Marker { id: string; frame: number; label: string; kind: MarkerKind }

export interface ExportSettings {
  format: 'wav' | 'flac' | 'mp3' | 'aac' | 'opus' | 'mp4';
  sampleRate: number;
  bitDepth: 16 | 24 | 32;
  mode: 'cbr' | 'vbr';
  bitrate: number;
  /** Encoder-specific VBR quality, 0 (best) to 9. */
  quality: number;
  channels: 1 | 2;
  dither: boolean;
  normalize: boolean;
  targetLufs: number;
  ceilingDb: number;
  tail: number;
  metadata: Record<string, string>;
  coverPath: string | null;
}

export interface Project {
  version: 1;
  id: string;
  name: string;
  sampleRate: number;
  media: Record<string, MediaAsset>;
  tracks: Track[];
  master: { volumeDb: number; effects: Effect[] };
  markers: Marker[];
  loop: { start: number; end: number; enabled: boolean };
  tempo: { bpm: number; offset: number };
  exportSettings: ExportSettings;
}

export const uid = (): string => {
  const a = new Uint8Array(8);
  globalThis.crypto.getRandomValues(a);
  return Array.from(a, (b) => b.toString(16).padStart(2, '0')).join('');
};

export const defaultExportSettings = (): ExportSettings => ({
  format: 'wav', sampleRate: 48000, bitDepth: 24, mode: 'cbr', bitrate: 320, quality: 0, channels: 2,
  dither: true, normalize: false, targetLufs: -14, ceilingDb: -1, tail: 2, metadata: {}, coverPath: null,
});

export const newProject = (sampleRate = 48000): Project => ({
  version: 1, id: uid(), name: 'Untitled cover', sampleRate, media: {}, tracks: [],
  master: { volumeDb: 0, effects: [] }, markers: [], loop: { start: 0, end: 0, enabled: false },
  tempo: { bpm: 0, offset: 0 }, exportSettings: defaultExportSettings(),
});

export const TRACK_COLORS = ['#c98b52', '#7fa08a', '#6f93b5', '#b57a86', '#a59a5b', '#8c83b0', '#5f9ea0', '#b0785a'];

export const newTrack = (name: string, index: number): Track => ({
  id: uid(), name, color: TRACK_COLORS[index % TRACK_COLORS.length], height: 92, inputGainDb: 0, volumeDb: 0,
  pan: 0, mute: false, solo: false, effects: [], clips: [], automation: { volume: [], pan: [] },
});

export const projectEnd = (p: Project): number =>
  p.tracks.reduce((m, t) => t.clips.reduce((n, c) => Math.max(n, c.start + c.length), m), 0);
