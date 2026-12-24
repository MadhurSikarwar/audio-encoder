import { uid, type BandType, type Effect, type EffectType, type EqBand } from './model';

export interface ParamSpec {
  key: string;
  label: string;
  min: number;
  max: number;
  def: number;
  unit?: string;
  step?: number;
  /** Logarithmic control travel. */
  log?: boolean;
  /** Discrete choices; the value is the option's number. */
  options?: { value: number; label: string }[];
}

export interface EffectSpec { type: EffectType; label: string; note: string; params: ParamSpec[] }

const onOff = [{ value: 0, label: 'Off' }, { value: 1, label: 'On' }];

export const EFFECTS: Record<EffectType, EffectSpec> = {
  eq: { type: 'eq', label: 'Parametric EQ', note: 'Drag points on the graph', params: [
    { key: 'output', label: 'Output', min: -24, max: 24, def: 0, unit: 'dB', step: 0.1 },
  ] },
  gate: { type: 'gate', label: 'Noise gate', note: 'Silences bleed between strokes', params: [
    { key: 'threshold', label: 'Threshold', min: -90, max: 0, def: -48, unit: 'dB', step: 0.5 },
    { key: 'range', label: 'Range', min: -90, max: 0, def: -40, unit: 'dB', step: 0.5 },
    { key: 'attack', label: 'Attack', min: 0.05, max: 50, def: 0.3, unit: 'ms', step: 0.05, log: true },
    { key: 'hold', label: 'Hold', min: 0, max: 500, def: 60, unit: 'ms', step: 1 },
    { key: 'release', label: 'Release', min: 5, max: 1500, def: 180, unit: 'ms', step: 1, log: true },
  ] },
  compressor: { type: 'compressor', label: 'Compressor', note: 'Evens out stroke dynamics', params: [
    { key: 'threshold', label: 'Threshold', min: -60, max: 0, def: -20, unit: 'dB', step: 0.5 },
    { key: 'ratio', label: 'Ratio', min: 1, max: 20, def: 3, unit: ':1', step: 0.1, log: true },
    { key: 'knee', label: 'Knee', min: 0, max: 24, def: 6, unit: 'dB', step: 0.5 },
    { key: 'attack', label: 'Attack', min: 0.1, max: 200, def: 15, unit: 'ms', step: 0.1, log: true },
    { key: 'release', label: 'Release', min: 10, max: 2000, def: 140, unit: 'ms', step: 1, log: true },
    { key: 'makeup', label: 'Makeup', min: -12, max: 24, def: 0, unit: 'dB', step: 0.1 },
    { key: 'mix', label: 'Mix', min: 0, max: 100, def: 100, unit: '%', step: 1 },
  ] },
  limiter: { type: 'limiter', label: 'Peak limiter', note: 'True-peak detection with look-ahead', params: [
    { key: 'gain', label: 'Drive', min: 0, max: 24, def: 0, unit: 'dB', step: 0.1 },
    { key: 'ceiling', label: 'Ceiling', min: -12, max: 0, def: -1, unit: 'dBTP', step: 0.1 },
    { key: 'release', label: 'Release', min: 5, max: 1000, def: 80, unit: 'ms', step: 1, log: true },
  ] },
  reverb: { type: 'reverb', label: 'Reverb', note: 'Eight-line feedback delay network', params: [
    { key: 'mix', label: 'Mix', min: 0, max: 100, def: 18, unit: '%', step: 1 },
    { key: 'decay', label: 'Decay', min: 0.1, max: 10, def: 1.4, unit: 's', step: 0.05, log: true },
    { key: 'size', label: 'Size', min: 0.3, max: 1.5, def: 0.8, unit: '×', step: 0.01 },
    { key: 'predelay', label: 'Pre-delay', min: 0, max: 200, def: 18, unit: 'ms', step: 1 },
    { key: 'damping', label: 'Damping', min: 1000, max: 20000, def: 6500, unit: 'Hz', step: 10, log: true },
    { key: 'lowcut', label: 'Low cut', min: 20, max: 1000, def: 180, unit: 'Hz', step: 1, log: true },
    { key: 'width', label: 'Width', min: 0, max: 100, def: 100, unit: '%', step: 1 },
  ] },
  transient: { type: 'transient', label: 'Transient shaper', note: 'Level-independent attack and ring control', params: [
    { key: 'attack', label: 'Attack', min: -100, max: 100, def: 30, unit: '%', step: 1 },
    { key: 'sustain', label: 'Sustain', min: -100, max: 100, def: 0, unit: '%', step: 1 },
    { key: 'output', label: 'Output', min: -18, max: 18, def: 0, unit: 'dB', step: 0.1 },
  ] },
  bayan: { type: 'bayan', label: 'Bayan enhancer', note: 'Low resonance plus audible harmonics', params: [
    { key: 'freq', label: 'Centre', min: 40, max: 220, def: 85, unit: 'Hz', step: 1, log: true },
    { key: 'boost', label: 'Boost', min: 0, max: 15, def: 4, unit: 'dB', step: 0.1 },
    { key: 'harmonics', label: 'Harmonics', min: 0, max: 100, def: 25, unit: '%', step: 1 },
    { key: 'subcut', label: 'Sub cut', min: 10, max: 60, def: 28, unit: 'Hz', step: 1, log: true },
  ] },
  dayan: { type: 'dayan', label: 'Dayan clarity', note: 'High-band attack and presence', params: [
    { key: 'freq', label: 'Split', min: 800, max: 8000, def: 2200, unit: 'Hz', step: 10, log: true },
    { key: 'attack', label: 'Attack', min: 0, max: 100, def: 40, unit: '%', step: 1 },
    { key: 'presence', label: 'Presence', min: -6, max: 12, def: 2.5, unit: 'dB', step: 0.1 },
    { key: 'harmonics', label: 'Edge', min: 0, max: 100, def: 10, unit: '%', step: 1 },
  ] },
  hum: { type: 'hum', label: 'Hum remover', note: 'Narrow notches on the mains series', params: [
    { key: 'freq', label: 'Mains', min: 45, max: 65, def: 50, unit: 'Hz', step: 0.01 },
    { key: 'harmonics', label: 'Harmonics', min: 1, max: 16, def: 6, step: 1 },
    { key: 'depth', label: 'Depth', min: -60, max: 0, def: -36, unit: 'dB', step: 1 },
    { key: 'width', label: 'Width', min: 0.5, max: 12, def: 2, unit: 'Hz', step: 0.1, log: true },
  ] },
  denoise: { type: 'denoise', label: 'Noise reduction', note: 'Needs a learned noise profile', params: [
    { key: 'reduction', label: 'Reduction', min: 0, max: 40, def: 14, unit: 'dB', step: 0.5 },
    { key: 'sensitivity', label: 'Sensitivity', min: -10, max: 20, def: 4, unit: 'dB', step: 0.5 },
    { key: 'transients', label: 'Keep attacks', min: 0, max: 100, def: 80, unit: '%', step: 1 },
  ] },
  width: { type: 'width', label: 'Stereo width', note: 'Mid/side balance with mono lows', params: [
    { key: 'width', label: 'Width', min: 0, max: 200, def: 100, unit: '%', step: 1 },
    { key: 'monobelow', label: 'Mono below', min: 0, max: 400, def: 0, unit: 'Hz', step: 1 },
  ] },
  gain: { type: 'gain', label: 'Gain', note: 'Trim, polarity and channel swap', params: [
    { key: 'gain', label: 'Gain', min: -48, max: 48, def: 0, unit: 'dB', step: 0.1 },
    { key: 'invert', label: 'Invert polarity', min: 0, max: 1, def: 0, options: onOff },
    { key: 'swap', label: 'Swap L/R', min: 0, max: 1, def: 0, options: onOff },
  ] },
};

export const EFFECT_ORDER: EffectType[] = [
  'eq', 'bayan', 'dayan', 'transient', 'compressor', 'gate', 'hum', 'denoise', 'reverb', 'width', 'limiter', 'gain',
];

export const BAND_LABELS: Record<BandType, string> = {
  peak: 'Bell', lowshelf: 'Low shelf', highshelf: 'High shelf', lowpass: 'Low-pass', highpass: 'High-pass',
  bandpass: 'Band-pass', bandstop: 'Band-stop', notch: 'Notch',
};
export const bandHasGain = (t: BandType) => t === 'peak' || t === 'lowshelf' || t === 'highshelf';

export const newBand = (type: BandType, freq: number, gain = 0, q?: number): EqBand => ({
  id: uid(), type, freq, gain, slope: 24, on: true,
  q: q ?? (type === 'notch' ? 20 : type === 'peak' ? 1 : type === 'bandpass' || type === 'bandstop' ? 1 : 0.707),
});

export const newEffect = (type: EffectType, params: Record<string, number> = {}, bands?: EqBand[]): Effect => {
  const e: Effect = { id: uid(), type, bypass: false, params: {} };
  for (const p of EFFECTS[type].params) e.params[p.key] = params[p.key] ?? p.def;
  if (type === 'eq') {
    e.bands = bands ?? [
      newBand('highpass', 30), newBand('lowshelf', 110), newBand('peak', 450), newBand('peak', 3000), newBand('highshelf', 9000),
    ];
    if (!bands) e.bands[0].on = false;
  }
  return e;
};

/** Fresh ids so a preset can be applied to several tracks. */
export const cloneEffects = (fx: Effect[]): Effect[] =>
  fx.map((e) => ({ ...structuredClone(e), id: uid(), bands: e.bands?.map((b) => ({ ...b, id: uid() })) }));

export interface ChainPreset { id: string; name: string; note: string; builtin: boolean; effects: Effect[] }

/** Starting points only: tabla pitch, mic and room differ, so every value stays editable after loading. */
export const builtinChains = (): ChainPreset[] => [
  { id: 'b-clarity', name: 'Tabla clarity', note: 'Clears boxiness, keeps dynamics', builtin: true, effects: [
    newEffect('eq', {}, [newBand('highpass', 38), newBand('peak', 320, -3, 1.1), newBand('peak', 3200, 2, 0.9), newBand('highshelf', 9000, 1.5)]),
    newEffect('dayan', { attack: 35, presence: 1.5, harmonics: 8 }),
    newEffect('compressor', { threshold: -18, ratio: 2, attack: 20, release: 120, makeup: 1 }),
  ] },
  { id: 'b-bayan', name: 'Deep bayan', note: 'Fuller ge and meend', builtin: true, effects: [
    newEffect('bayan', { freq: 80, boost: 6, harmonics: 35, subcut: 30 }),
    newEffect('eq', {}, [newBand('peak', 240, -2.5, 1.2), newBand('peak', 2800, 1, 1)]),
    newEffect('compressor', { threshold: -20, ratio: 2.5, attack: 28, release: 180, makeup: 1.5 }),
  ] },
  { id: 'b-dayan', name: 'Sharp dayan', note: 'Crisp na and tin', builtin: true, effects: [
    newEffect('eq', {}, [newBand('highpass', 55), newBand('peak', 500, -2, 1), newBand('peak', 4200, 2.5, 1)]),
    newEffect('transient', { attack: 40, sustain: -12 }),
    newEffect('dayan', { freq: 2600, attack: 55, presence: 3, harmonics: 15 }),
  ] },
  { id: 'b-balanced', name: 'Balanced tabla cover', note: 'Sits over a song without masking vocals', builtin: true, effects: [
    newEffect('eq', {}, [newBand('highpass', 34), newBand('peak', 350, -2, 1), newBand('peak', 1800, -1, 1.2), newBand('highshelf', 8000, 1.5)]),
    newEffect('bayan', { boost: 2.5, harmonics: 18 }),
    newEffect('dayan', { attack: 28, presence: 1.5, harmonics: 6 }),
    newEffect('compressor', { threshold: -20, ratio: 2.8, attack: 14, release: 130, makeup: 2 }),
    newEffect('reverb', { mix: 12, decay: 1.1 }),
  ] },
  { id: 'b-master', name: 'Gentle master', note: 'Glue compression and true-peak limit', builtin: true, effects: [
    newEffect('compressor', { threshold: -14, ratio: 1.6, knee: 10, attack: 30, release: 220, makeup: 0.5 }),
    newEffect('limiter', { ceiling: -1 }),
  ] },
];
