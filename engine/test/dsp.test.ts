import { spawnSync } from 'node:child_process';
import { describe, expect, it } from 'vitest';
import { newBand, newEffect } from '../../shared/effects';
import type { BandType, Effect } from '../../shared/model';
import { Biquad } from '../src/dsp';
import { learnNoiseProfile } from '../src/effects/tabla';
import { cascadeDb, designBand } from '../src/filters';
import { LoudnessMeter } from '../src/loudness';
import { NormalizePass } from '../src/offline';
import { clip, impulse, MemReader, noise, project, rmsDb, run, sine, SR, toneDb, track } from './util';

const through = (x: Float32Array, fx: Effect[], R = x) => { const r = new MemReader(); return run(r, project([track([clip(r.add('x', x, R))], { effects: fx })]), x.length); };
const db = (type: BandType, f: number, f0 = 1000, gain = 0, q?: number) => { const b = newBand(type, f0, gain, q); return cascadeDb(designBand(b, SR), f, SR); };

describe('equaliser', () => {
  it('designs each filter shape to specification', () => {
    expect(db('peak', 1000, 1000, 9)).toBeCloseTo(9, 3); expect(db('peak', 50, 1000, 9)).toBeCloseTo(0, 1);
    expect(db('lowshelf', 20, 1000, -6)).toBeCloseTo(-6, 1); expect(db('lowshelf', 18000, 1000, -6)).toBeCloseTo(0, 1);
    expect(db('highshelf', 20000, 1000, 6)).toBeCloseTo(6, 1); expect(db('highshelf', 30, 1000, 6)).toBeCloseTo(0, 1);
    expect(db('lowpass', 1000)).toBeCloseTo(-3.01, 1); expect(db('lowpass', 4000)).toBeLessThan(-46);
    expect(db('highpass', 1000)).toBeCloseTo(-3.01, 1); expect(db('highpass', 250)).toBeLessThan(-46);
    expect(db('notch', 1000)).toBeLessThan(-100); expect(db('notch', 1100)).toBeGreaterThan(-0.5);
    const half = 2 ** (Math.asinh(0.5) / Math.LN2);
    for (const e of [1000 / half, 1000 * half]) { expect(db('bandpass', e)).toBeCloseTo(-3.01, 1); expect(db('bandstop', e)).toBeCloseTo(-3.01, 1); }
    expect(db('bandpass', 1000)).toBeCloseTo(0, 1); expect(db('bandpass', 100)).toBeLessThan(-35);
    expect(db('bandstop', 1000)).toBeLessThan(-60); expect(db('bandstop', 50)).toBeCloseTo(0, 1);
  });
  it('audio matches the drawn curve', () => {
    const bands = [newBand('peak', 1000, 7, 1.4), newBand('highpass', 200), newBand('bandstop', 5000, 0, 1.2)];
    const e = newEffect('eq', {}, bands);
    for (const f of [150, 1000, 3000, 5200]) {
      const want = bands.reduce((s, b) => s + cascadeDb(designBand(b, SR), f, SR), 0);
      const y = through(sine(SR, f, 0.1), [e]).L;
      expect(toneDb(y, f, SR / 2) + 20).toBeCloseTo(want, 1);
    }
  });
});

describe('dynamics', () => {
  it('compressor follows its static curve', () => {
    const y = through(sine(SR * 2, 1000, 0.5), [newEffect('compressor', { threshold: -20, ratio: 4, knee: 0, attack: 0.1, release: 500 })]).L;
    const peakIn = -6.02, want = -20 + (peakIn + 20) / 4;
    expect(Math.abs(toneDb(y, 1000, SR) - want)).toBeLessThan(0.6);
  });
  it('gate opens for strokes and closes for noise', () => {
    const x = noise(SR, 0.001); for (let i = 0; i < 4800; i++) x[20000 + i] += 0.5 * Math.sin(i * 0.05) * Math.exp(-i / 1200);
    const y = through(x, [newEffect('gate', { threshold: -30, range: -60, hold: 10, release: 40 })]).L;
    expect(rmsDb(y, 5000, 15000)).toBeLessThan(rmsDb(x, 5000, 15000) - 55);
    expect(rmsDb(y, 20100, 21000) - rmsDb(x, 20100, 21000)).toBeGreaterThan(-0.3);
  });
  it('limiter never exceeds the ceiling, including between samples', () => {
    const x = noise(SR, 1.8), hot = sine(SR, SR / 4 + 1, 1.5);
    for (const src of [x, hot]) {
      const { L, report } = through(src, [newEffect('limiter', { ceiling: -1, gain: 6 })]);
      expect(L.reduce((m, v) => Math.max(m, Math.abs(v)), 0)).toBeLessThanOrEqual(10 ** (-1 / 20) + 1e-6);
      expect(report.truePeakDb).toBeLessThan(-0.6);
    }
  });
  it('limiter leaves quiet audio untouched', () => {
    const x = noise(SR, 0.2), y = through(x, [newEffect('limiter')]).L;
    let m = 0; for (let i = 0; i < x.length; i++) m = Math.max(m, Math.abs(x[i] - y[i]));
    expect(m).toBeLessThan(1e-6);
  });
});

describe('tabla tools', () => {
  const stroke = (f: number) => Float32Array.from({ length: SR }, (_, i) => { const t = (i % 24000) / SR; return 0.4 * Math.exp(-t * 9) * Math.sin(2 * Math.PI * f * t) * Math.min(1, t * 2000); });
  it('transient shaper raises attacks relative to the ring', () => {
    const x = stroke(400), y = through(x, [newEffect('transient', { attack: 60 })]).L;
    const crest = (z: Float32Array) => rmsDb(z, 24000, 24500) - rmsDb(z, 28000, 32000);
    expect(crest(y) - crest(x)).toBeGreaterThan(3);
  });
  it('transient shaping does not depend on level', () => {
    const x = stroke(400), q = x.map((v) => v * 0.25), fx = [newEffect('transient', { attack: 60 })];
    const lift = (a: Float32Array) => rmsDb(through(a, fx).L, 24000, 24500) - rmsDb(a, 24000, 24500);
    expect(Math.abs(lift(x) - lift(q))).toBeLessThan(0.5);
  });
  it('bayan enhancer boosts the fundamental and creates audible harmonics', () => {
    const x = sine(SR, 80, 0.3), y = through(x, [newEffect('bayan', { freq: 80, boost: 6, harmonics: 50 })]).L;
    expect(toneDb(y, 80, 24000) - toneDb(x, 80, 24000)).toBeGreaterThan(4.5);
    expect(toneDb(y, 160, 24000)).toBeGreaterThan(-35); expect(toneDb(y, 240, 24000)).toBeGreaterThan(-40);
  });
  it('dayan clarity is transparent at neutral and lifts highs otherwise', () => {
    const x = noise(SR, 0.2), flat = through(x, [newEffect('dayan', { attack: 0, presence: 0, harmonics: 0 })]).L;
    let m = 0; for (let i = 0; i < x.length; i++) m = Math.max(m, Math.abs(x[i] - flat[i])); expect(m).toBeLessThan(1e-6);
    const y = through(sine(SR, 8000, 0.05), [newEffect('dayan', { attack: 0, presence: 6, harmonics: 0 })]).L;
    expect(toneDb(y, 8000, 24000) + 26.02).toBeCloseTo(6, 0);
  });
  it('hum remover cuts 50 Hz harmonics and spares the bayan', () => {
    const n = SR * 4, x = sine(n, 50, 0.1), b = sine(n, 85, 0.1), c = sine(n, 150, 0.1); for (let i = 0; i < n; i++) x[i] += b[i] + c[i];
    const y = through(x, [newEffect('hum', { freq: 50, harmonics: 4, depth: -40 })]).L;
    expect(toneDb(y, 50, n / 2)).toBeLessThan(-50); expect(toneDb(y, 150, n / 2)).toBeLessThan(-50); expect(toneDb(y, 85, n / 2)).toBeGreaterThan(-20.3);
  });
  it('noise reduction lowers noise, keeps strokes, and is transparent without a profile', () => {
    const n = noise(SR * 2, 0.02), sig = new Float32Array(SR * 2); sig.set(stroke(400), SR);
    const x = n.map((v, i) => v + sig[i]), profile = learnNoiseProfile(n.slice(0, SR), noise(SR, 0.02, 9));
    const y = through(x, [{ ...newEffect('denoise', { reduction: 24 }), profile }], x).L;
    expect(rmsDb(y, 8000, 40000) - rmsDb(x, 8000, 40000)).toBeLessThan(-15);
    const a = SR + 24000; expect(Math.abs(rmsDb(y, a, a + 2400) - rmsDb(x, a, a + 2400))).toBeLessThan(0.7);
    const z = through(x, [newEffect('denoise')], x).L; let m = 0; for (let i = 0; i < z.length; i++) m = Math.max(m, Math.abs(z[i] - x[i])); expect(m).toBeLessThan(1e-6);
  });
  it('reverb decays at the requested RT60', () => {
    const y = through(impulse(SR * 3, 100, 1), [newEffect('reverb', { mix: 100, decay: 1.5, damping: 20000, lowcut: 20 })]).L;
    const drop = rmsDb(y, SR * 0.5, SR * 0.6) - rmsDb(y, SR * 1.25, SR * 1.35);
    expect(drop).toBeGreaterThan(24); expect(drop).toBeLessThan(38); // 30 dB in half of RT60
  });
  it('width collapses to mono and keeps the mid', () => {
    const l = noise(SR, 0.2, 3), r = noise(SR, 0.2, 4), y = through(l, [newEffect('width', { width: 0 })], r);
    expect(y.L).toEqual(y.R); expect(y.L[500]).toBeCloseTo((l[500] + r[500]) / 2, 5);
  });
});

describe('loudness', () => {
  const ffmpeg = (x: Float32Array, y: Float32Array, sr: number) => {
    const b = new Float32Array(x.length * 2); for (let i = 0; i < x.length; i++) { b[2 * i] = x[i]; b[2 * i + 1] = y[i]; }
    const p = spawnSync('ffmpeg', ['-hide_banner', '-f', 'f32le', '-ar', `${sr}`, '-ac', '2', '-i', '-', '-af', 'ebur128=peak=true', '-f', 'null', '-'], { input: Buffer.from(b.buffer), maxBuffer: 1e9 });
    const s = p.stderr.toString().split('Summary:')[1];
    return { I: Number(/I:\s+(-?[\d.]+) LUFS/.exec(s)![1]), TP: Number(/Peak:\s+(-?[\d.]+) dBFS/.exec(s)![1]) };
  };
  it('reads -23 LUFS for the EBU reference tone', () => {
    const m = new LoudnessMeter(SR), x = sine(SR * 5, 1000, 10 ** (-23 / 20)); m.process(x, x, x.length);
    expect(m.integrated()).toBeCloseTo(-23, 1);
  });
  for (const sr of [44100, 48000, 96000]) it(`agrees with FFmpeg ebur128 at ${sr} Hz`, () => {
    const n = sr * 8, l = noise(n, 0.5, 5), r = noise(n, 0.3, 6);
    for (let i = 0; i < n; i++) { const e = i < n / 3 ? 0.01 : 0.2 + 0.8 * Math.exp(-(i % (sr / 2)) / (sr / 12)); l[i] *= e; r[i] *= e; }
    // Finite interpolators, FFmpeg's included, are only accurate below about 18 kHz at 48 kHz.
    const c = designBand({ type: 'lowpass', freq: sr * 0.34, gain: 0, q: 0.7, slope: 48 }, sr);
    for (let o = 0; o < c.length; o += 5) { const b = new Biquad(); b.set(c, o); b.process(l, r, n); }
    const m = new LoudnessMeter(sr); m.process(l, r, n); const ref = ffmpeg(l, r, sr);
    expect(Math.abs(m.integrated() - ref.I)).toBeLessThan(0.15); expect(Math.abs(20 * Math.log10(m.truePeak) - ref.TP)).toBeLessThan(0.15);
  });
  it('normalises to a target without exceeding the ceiling', () => {
    const x = noise(SR * 6, 0.05), m = new LoudnessMeter(SR); m.process(x, x, x.length);
    const pass = new NormalizePass(SR, -14 - m.integrated(), -1), inter = new Float32Array(x.length * 2);
    for (let i = 0; i < x.length; i++) inter[2 * i] = inter[2 * i + 1] = x[i];
    pass.process(inter);
    expect(pass.meter.integrated()).toBeCloseTo(-14, 0); expect(pass.meter.report().truePeakDb).toBeLessThan(-0.6);
  });
});
