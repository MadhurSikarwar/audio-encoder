import { useEffect, useRef, useState } from 'react';
import { cascadeDb, designBand } from '../../../engine/src/filters';
import { BAND_LABELS, bandHasGain, newBand } from '../../../shared/effects';
import type { BandType, Effect, EqBand } from '../../../shared/model';
import * as A from '../actions';
import { live } from '../audio';
import { fitCanvas, LiveSpectrum } from '../spectrum';
import { S } from '../store';
import { Icon, Num, openMenu } from './controls';

const LO = 20, HI = 20000, G = 24, HUES = ['#c98b52', '#7fa08a', '#6f93b5', '#b57a86', '#b3a75e', '#8c83b0', '#5f9ea0', '#b0785a'];
const clamp = (v: number, a: number, b: number) => Math.min(b, Math.max(a, v));
const fx = (f: number, w: number) => (Math.log(f / LO) / Math.log(HI / LO)) * w, xf = (x: number, w: number) => LO * (HI / LO) ** (x / w);
const gy = (g: number, h: number) => h / 2 - (g / G) * (h / 2 - 8), yg = (y: number, h: number) => ((h / 2 - y) / (h / 2 - 8)) * G;
const at = (b: EqBand) => (bandHasGain(b.type) ? b.gain : 0);

/** Draggable response curve over the live spectrum of the same track. */
export function EqGraph({ target, effect }: { target: string; effect: Effect }) {
  const ref = useRef<HTMLCanvasElement>(null), fxr = useRef(effect), [sel, setSel] = useState<string | null>(null), selr = useRef(sel); fxr.current = effect; selr.current = sel;
  const change = (id: string, fn: (b: EqBand) => void, key?: string) => A.editEffect(target, effect.id, (e) => { const b = e.bands!.find((x) => x.id === id); if (b) fn(b); }, key && `${key}:${id}`);
  const add = (type: BandType, freq: number, gain = 0) => { const b = newBand(type, Math.round(clamp(freq, LO, HI)), gain); A.editEffect(target, effect.id, (e) => { e.bands!.push(b); }); setSel(b.id); };
  const remove = (id: string) => A.editEffect(target, effect.id, (e) => { e.bands = e.bands!.filter((b) => b.id !== id); });

  useEffect(() => {
    const spec = new LiveSpectrum(target === 'master' ? 'tapMaster' : 'tap'); let raf = 0;
    const f = () => {
      raf = requestAnimationFrame(f); const c = ref.current; if (!c || !c.clientWidth) return; spec.tick(); const { g, w, h } = fitCanvas(c), sr = S().project.sampleRate, e = fxr.current; g.clearRect(0, 0, w, h); g.font = "11px 'IBM Plex Sans Condensed'";
      for (const hz of [50, 100, 200, 500, 1000, 2000, 5000, 10000]) { g.fillStyle = '#242a2e'; g.fillRect(fx(hz, w), 0, 1, h); g.fillStyle = '#92958f'; g.fillText(hz >= 1000 ? `${hz / 1000}k` : String(hz), fx(hz, w) + 3, h - 4); }
      for (const d of [-12, 0, 12]) { g.fillStyle = d ? '#242a2e' : '#454e53'; g.fillRect(0, gy(d, h), w, 1); g.fillStyle = '#92958f'; g.fillText(`${d > 0 ? '+' : ''}${d}`, 3, gy(d, h) - 3); }
      if (performance.now() - live.stamp < 500) { spec.trace(g, spec.level, w, LO, HI, (db) => Math.min(h + 2, (-db / 90) * h)); g.lineTo(w, h + 2); g.lineTo(0, h + 2); g.fillStyle = 'rgb(230 223 207 / 0.1)'; g.fill(); }
      const bands = e.bands!, curve = (co: number[], off: number) => { g.beginPath(); for (let x = 0; x <= w; x += 1) g.lineTo(x, clamp(gy(cascadeDb(co, Math.min(xf(x, w), sr * 0.499), sr) + off, h), -4, h + 4)); };
      const s = bands.find((b) => b.id === selr.current); if (s?.on) { curve(designBand(s, sr), 0); g.lineTo(w, gy(0, h)); g.lineTo(0, gy(0, h)); g.fillStyle = `${HUES[bands.indexOf(s) % 8]}40`; g.fill(); }
      curve(bands.filter((b) => b.on).flatMap((b) => designBand(b, sr)), e.params.output ?? 0); g.strokeStyle = e.bypass ? '#6d726f' : '#d6ae5c'; g.lineWidth = 2; g.stroke(); g.lineWidth = 1;
      bands.forEach((b, i) => { const x = fx(b.freq, w), y = gy(at(b), h); g.beginPath(); g.arc(x, y, b.id === selr.current ? 7 : 5.5, 0, 7); g.fillStyle = b.on ? HUES[i % 8] : '#3a4247'; g.fill(); g.strokeStyle = b.id === selr.current ? '#e6dfcf' : '#15181a'; g.lineWidth = 1.5; g.stroke(); g.lineWidth = 1; });
    }; f(); return () => { spec.close(); cancelAnimationFrame(raf); };
  }, [target]);

  const pos = (e: { clientX: number; clientY: number }) => { const r = ref.current!.getBoundingClientRect(); return { x: e.clientX - r.left, y: e.clientY - r.top, w: r.width, h: r.height }; };
  const near = (e: { clientX: number; clientY: number }) => { const p = pos(e); return fxr.current.bands!.map((b) => ({ b, d: Math.hypot(fx(b.freq, p.w) - p.x, gy(at(b), p.h) - p.y) })).sort((a, b) => a.d - b.d).find((q) => q.d < 12)?.b; };
  // Wheel must be able to stop the panel scrolling, which React's passive listener cannot.
  useEffect(() => {
    const c = ref.current!, wheel = (e: WheelEvent) => { const b = near(e) ?? fxr.current.bands!.find((x) => x.id === selr.current); if (!b) return; e.preventDefault(); change(b.id, (x) => { x.q = Number(clamp(x.q * (e.deltaY < 0 ? 1.12 : 1 / 1.12), 0.1, 40).toFixed(2)); }, 'eqq'); };
    c.addEventListener('wheel', wheel, { passive: false }); return () => c.removeEventListener('wheel', wheel);
  }, [target, effect.id]);
  const down = (e: React.PointerEvent) => {
    if (e.button) return; const b = near(e); setSel(b?.id ?? null); if (!b) return; const c = ref.current!, s = pos(e), x0 = fx(b.freq, s.w), y0 = gy(at(b), s.h); let dx = 0, dy = 0; c.setPointerCapture(e.pointerId);
    const go = (m: PointerEvent) => { const k = m.shiftKey ? 0.15 : 1; dx += m.movementX * k; dy += m.movementY * k; const f = xf(clamp(x0 + dx, 0, s.w), s.w); change(b.id, (q) => { q.freq = f < 200 ? Math.round(f * 10) / 10 : Math.round(f); if (bandHasGain(q.type)) q.gain = Math.round(clamp(yg(y0 + dy, s.h), -G, G) * 10) / 10; }, 'drageq'); };
    const up = () => { c.removeEventListener('pointermove', go); c.removeEventListener('pointerup', up); c.removeEventListener('pointercancel', up); }; c.addEventListener('pointermove', go); c.addEventListener('pointerup', up); c.addEventListener('pointercancel', up);
  };
  const menu = (e: React.MouseEvent) => {
    const b = near(e), p = pos(e), f = xf(p.x, p.w); setSel(b?.id ?? null);
    openMenu(e, b ? [...(Object.keys(BAND_LABELS) as BandType[]).map((t) => ({ label: BAND_LABELS[t], checked: b.type === t, run: () => change(b.id, (x) => { x.type = t; }) })), { label: '', sep: true }, { label: b.on ? 'Turn band off' : 'Turn band on', run: () => change(b.id, (x) => { x.on = !x.on; }) }, { label: 'Remove band', danger: true, run: () => remove(b.id) }]
      : (Object.keys(BAND_LABELS) as BandType[]).map((t) => ({ label: `Add ${BAND_LABELS[t].toLowerCase()} here`, run: () => add(t, f, bandHasGain(t) ? Math.round(clamp(yg(p.y, p.h), -G, G)) : 0) })));
  };
  return (
    <div className="eq stack">
      <canvas ref={ref} role="img" aria-label="EQ response. Bands are editable in the table below." title="Drag a point to set frequency and gain, scroll to set Q, double-click to add" onPointerDown={down} onContextMenu={menu} onDoubleClick={(e) => { const b = near(e); if (b) { if (bandHasGain(b.type)) change(b.id, (x) => { x.gain = 0; }); return; } const p = pos(e); add('peak', xf(p.x, p.w), Math.round(clamp(yg(p.y, p.h), -G, G))); }} />
      <div className="bands">
        {effect.bands!.map((b, i) => <div key={b.id} className={`band ${b.id === sel ? 'sel' : ''}`} onPointerDown={() => setSel(b.id)}>
          <button className="power" style={b.on ? { background: HUES[i % 8], borderColor: HUES[i % 8] } : undefined} aria-label={`Band ${i + 1} on`} aria-pressed={b.on} onClick={() => change(b.id, (x) => { x.on = !x.on; })} />
          <select aria-label={`Band ${i + 1} type`} value={b.type} onChange={(e) => change(b.id, (x) => { x.type = e.target.value as BandType; })}>{(Object.keys(BAND_LABELS) as BandType[]).map((t) => <option key={t} value={t}>{BAND_LABELS[t]}</option>)}</select>
          <Num label={`Band ${i + 1} frequency`} value={b.freq} min={LO} max={HI} digits={b.freq < 200 ? 1 : 0} unit="Hz" onChange={(v) => change(b.id, (x) => { x.freq = v; }, 'eqf')} />
          {bandHasGain(b.type) ? <Num label={`Band ${i + 1} gain`} value={b.gain} min={-G} max={G} unit="dB" onChange={(v) => change(b.id, (x) => { x.gain = v; }, 'eqg')} /> : b.type === 'lowpass' || b.type === 'highpass' ? <select aria-label={`Band ${i + 1} slope`} value={b.slope} onChange={(e) => change(b.id, (x) => { x.slope = Number(e.target.value) as EqBand['slope']; })}>{[12, 24, 48].map((s) => <option key={s} value={s}>{s} dB/oct</option>)}</select> : <span className="dim">{Math.round(b.freq / b.q)} Hz wide</span>}
          {(b.type === 'lowpass' || b.type === 'highpass') && b.slope !== 12 ? <span className="dim">Flat Q</span> : <Num label={`Band ${i + 1} Q`} value={b.q} min={0.1} max={40} digits={2} unit="Q" onChange={(v) => change(b.id, (x) => { x.q = v; }, 'eqw')} />}
          <button className="icon quiet" aria-label={`Remove band ${i + 1}`} onClick={() => remove(b.id)}><Icon n="x" /></button>
        </div>)}
      </div>
      <button className="quiet" style={{ alignSelf: 'start' }} onClick={() => add('peak', 1000)}>Add band</button>
    </div>
  );
}
