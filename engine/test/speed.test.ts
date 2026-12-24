import { expect, it } from 'vitest';
import { builtinChains, newEffect } from '../../shared/effects';
import { clip, MemReader, noise, project, run, SR, track } from './util';

it('mixes a full session well faster than real time', () => {
  const r = new MemReader(), s = r.add('n', noise(SR * 20)), chain = () => builtinChains()[3].effects;
  const p = project(Array.from({ length: 8 }, () => track([clip(s)], { effects: chain() })), { volumeDb: 0, effects: [newEffect('eq'), newEffect('compressor'), newEffect('limiter')] });
  const t = performance.now(); run(r, p, SR * 20); const x = 20 / ((performance.now() - t) / 1000);
  console.log(`8 tracks x 5 effects + mastering: ${x.toFixed(1)}x real time`);
  expect(x).toBeGreaterThan(3);
});
