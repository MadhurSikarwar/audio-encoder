import { describe, expect, it } from 'vitest';
import { EFFECTS, newEffect } from '../../shared/effects';
import type { EffectType } from '../../shared/model';
import { MixEngine } from '../src/graph';
import { Cancelled } from '../src/offline';
import { clip, impulse, maxDiff, MemReader, noise, project, rmsDb, run, sine, SR, track } from './util';

describe('timeline', () => {
  it('places clips on the exact sample', () => {
    const r = new MemReader(), s = r.add('i', impulse(100, 0));
    for (const at of [0, 1, 127, 128, 129, 12345]) {
      const { L } = run(r, project([track([clip(s, at)])]), 20000);
      expect(L.indexOf(1)).toBe(at);
      expect(L.filter((x) => x !== 0).length).toBe(1);
    }
  });
  it('is bit-exact through a neutral chain and split clips are seamless', () => {
    const r = new MemReader(), x = noise(30000), s = r.add('n', x);
    expect(maxDiff(run(r, project([track([clip(s)])]), 30000).L, x)).toBe(0);
    const parts = [clip(s, 0, { length: 10007 }), clip(s, 10007, { offset: 10007, length: 30000 - 10007 })];
    expect(maxDiff(run(r, project([track(parts)])  , 30000).L, x)).toBe(0);
  });
  it('sums tracks, applies volume, pan, mute and solo', () => {
    const r = new MemReader(), s = r.add('n', noise(48000));
    const base = rmsDb(run(r, project([track([clip(s)])]), 48000).L);
    expect(rmsDb(run(r, project([track([clip(s)]), track([clip(s)])]), 48000).L) - base).toBeCloseTo(6.02, 1);
    const p = run(r, project([track([clip(s)], { volumeDb: -6, pan: 1 })]), 48000);
    expect(rmsDb(p.R) - base).toBeCloseTo(-6, 2); expect(rmsDb(p.L)).toBeLessThan(-200);
    expect(rmsDb(run(r, project([track([clip(s)], { mute: true })]), 48000).L)).toBeLessThan(-200);
    const solo = run(r, project([track([clip(s)]), track([clip(s)], { solo: true })]), 48000);
    expect(rmsDb(solo.L)).toBeCloseTo(base, 3);
  });
  it('applies fades and clip gain', () => {
    const r = new MemReader(), s = r.add('dc', new Float32Array(1000).fill(1));
    const { L } = run(r, project([track([clip(s, 0, { fadeIn: 100, fadeOut: 200, gainDb: -6.0206 })])]), 1000);
    expect(L[49]).toBeCloseTo(0.2475, 3); expect(L[500]).toBeCloseTo(0.5, 4); expect(L[899]).toBeCloseTo(0.25, 2); expect(L[999]).toBeLessThan(0.002);
  });
  it('follows volume automation between points', () => {
    const r = new MemReader(), s = r.add('dc', new Float32Array(48000).fill(1));
    const { L } = run(r, project([track([clip(s)], { automation: { volume: [{ frame: 0, value: 0 }, { frame: 48000, value: -24 }], pan: [] } })]), 48000);
    expect(20 * Math.log10(L[24000])).toBeCloseTo(-12, 0); expect(20 * Math.log10(L[47000])).toBeCloseTo(-23.5, 0);
  });
  it('bounces a region identical to the same part of the whole', () => {
    const r = new MemReader(), s = r.add('n', noise(SR * 3)), p = project([track([clip(s)], { effects: [newEffect('eq'), newEffect('limiter')] })]);
    const all = run(r, p, SR * 3).L, part = run(r, p, SR * 3, { start: SR + 77 }).L;
    expect(maxDiff(all.subarray(SR + 77), part)).toBeLessThan(1e-4);
  });
  it('stops when cancelled', () => {
    const r = new MemReader(), s = r.add('n', noise(SR * 4));
    expect(() => run(r, project([track([clip(s)])]), SR * 4, { cancelled: () => true })).toThrow(Cancelled);
  });
});

describe('latency compensation', () => {
  const wet = () => [newEffect('limiter'), newEffect('denoise')];
  it('keeps tracks aligned when only one has latency', () => {
    const r = new MemReader(), s = r.add('i', impulse(9000, 5000, 0.5));
    const { L } = run(r, project([track([clip(s)], { effects: wet() }), track([clip(s)])]), 9000);
    expect(L[5000]).toBeCloseTo(1, 2);
    expect(Math.abs(L[4999]) + Math.abs(L[5001])).toBeLessThan(0.01);
  });
  it('keeps timing when effects are bypassed or original is played', () => {
    const r = new MemReader(), x = noise(20000), s = r.add('n', x);
    const p = project([track([clip(s)], { effects: wet().map((e) => ({ ...e, bypass: true })) })]);
    expect(maxDiff(run(r, p, 20000).L, x)).toBeLessThan(1e-6);
    const q = project([track([clip(s)], { effects: [newEffect('gain', { gain: 6 }), ...wet()] })]);
    expect(maxDiff(run(r, q, 20000, { original: true }).L, x)).toBeLessThan(1e-6);
  });
  it('compensates master effects too', () => {
    const r = new MemReader(), s = r.add('i', impulse(9000, 5000, 0.5));
    expect(run(r, project([track([clip(s)])], { volumeDb: 0, effects: wet() }), 9000).L[5000]).toBeCloseTo(0.5, 3);
  });
});

describe('every effect', () => {
  for (const type of Object.keys(EFFECTS) as EffectType[]) {
    it(`${type} stays finite at parameter extremes and on silence`, () => {
      const r = new MemReader(), x = new Float32Array(SR); x.set(noise(SR / 2, 0.9)); const s = r.add('n', x);
      for (const edge of ['min', 'max', 'def'] as const) {
        const e = newEffect(type, Object.fromEntries(EFFECTS[type].params.map((p) => [p.key, p[edge]])));
        const { L, R } = run(r, project([track([clip(s)], { effects: [e] })]), SR);
        expect(L.every(Number.isFinite) && R.every(Number.isFinite)).toBe(true);
        expect(L.reduce((m, v) => Math.max(m, Math.abs(v)), 0)).toBeLessThan(400);
      }
    });
  }
});

it('changing parameters mid-stream does not click', () => {
  const r = new MemReader(), s = r.add('s', sine(SR, 100, 0.5)), eng = new MixEngine(SR, r), t = track([clip(s)]);
  eng.setProject(project([t])); eng.reset();
  const L = new Float32Array(128), R = new Float32Array(128); let prev = 0, jump = 0;
  for (let b = 0; b < 300; b++) {
    if (b === 100) eng.setProject(project([{ ...t, volumeDb: -40 }]));
    if (b === 200) eng.setProject(project([{ ...t, mute: true }]));
    eng.process(b * 128, 128, L, R);
    for (const v of L) { jump = Math.max(jump, Math.abs(v - prev)); prev = v; }
  }
  expect(jump).toBeLessThan(0.012); // the sine itself moves 0.0065 per sample
});
