import { useEffect, useRef, useState } from 'react';
import { gainToDb } from '../../../engine/src/dsp';
import type { Track } from '../../../shared/model';
import * as A from '../actions';
import { live, playhead, resetLoudness, seek, togglePlay } from '../audio';
import { fitCanvas, LiveSpectrum } from '../spectrum';
import { edit, formatTime, S, set, useStore } from '../store';
import { Icon, Knob, Num } from './controls';

/** Fader travel follows the ear: fine around unity, coarse near silence. */
const facePos = (db: number) => (db <= -60 ? 0 : db < -20 ? ((db + 60) / 40) * 0.35 : 0.35 + ((db + 20) / 32) * 0.65);
const faceDb = (p: number) => (p <= 0.004 ? -60 : p < 0.35 ? -60 + (p / 0.35) * 40 : -20 + ((p - 0.35) / 0.65) * 32);

function Fader({ value, onChange, label }: { value: number; onChange: (v: number) => void; label: string }) {
  const ref = useRef<HTMLDivElement>(null), now = useRef(value); now.current = value;
  const put = (p: number) => onChange(Math.round(faceDb(Math.min(1, Math.max(0, p))) * 10) / 10);
  return <div ref={ref} className="fader" role="slider" tabIndex={0} aria-label={label} aria-orientation="vertical" aria-valuemin={-60} aria-valuemax={12} aria-valuenow={value} onDoubleClick={() => onChange(0)}
    onKeyDown={(e) => { const d = { ArrowUp: 0.5, ArrowDown: -0.5, PageUp: 3, PageDown: -3 }[e.key]; if (d) { e.preventDefault(); e.stopPropagation(); onChange(Math.min(12, Math.max(-60, value + d))); } }}
    onPointerDown={(e) => { if (e.button) return; const el = e.currentTarget, h = el.clientHeight; let p = facePos(now.current); el.setPointerCapture(e.pointerId); const go = (m: PointerEvent) => { p -= (m.movementY / h) * (m.shiftKey ? 0.15 : 1); put(p); }, up = () => { el.removeEventListener('pointermove', go); el.removeEventListener('pointerup', up); }; el.addEventListener('pointermove', go); el.addEventListener('pointerup', up); }}>
    <i style={{ top: `${(1 - facePos(0)) * 100}%` }} /><b style={{ top: `${(1 - facePos(value)) * 100}%` }} /></div>;
}

/** Peak bars with an RMS core, 1.7 s peak hold and a latched clip light. */
function Meter({ read, wide }: { read: () => [number, number, number, number, boolean] | undefined; wide?: boolean }) {
  const ref = useRef<HTMLCanvasElement>(null), clip = useRef(false), fn = useRef(read); fn.current = read;
  useEffect(() => {
    let raf = 0; const lv = [-90, -90, -90, -90], hold = [-90, -90], at = [0, 0];
    const f = () => {
      raf = requestAnimationFrame(f); const c = ref.current; if (!c) return; const w = c.clientWidth, h = c.clientHeight, dpr = devicePixelRatio; if (c.width !== w * dpr || c.height !== h * dpr) { c.width = w * dpr; c.height = h * dpr; }
      const m = performance.now() - live.stamp < 200 ? fn.current() : undefined, g = c.getContext('2d')!; g.setTransform(dpr, 0, 0, dpr, 0, 0); g.fillStyle = '#0e1011'; g.fillRect(0, 0, w, h); if (m?.[4]) clip.current = true;
      const bar = (w - 1) / 2, y = (db: number) => 5 + (h - 5) * (1 - Math.max(0, Math.min(1, (db + 60) / 66)));
      for (let k = 0; k < 4; k++) lv[k] = Math.max(m ? gainToDb(m[k] as number) : -90, lv[k] - (k < 2 ? 0.9 : 1.4));
      for (let k = 0; k < 2; k++) {
        const X = k * (bar + 1), db = lv[k]; for (const [lo, hi, col] of [[-60, -18, '#78ad84'], [-18, -6, '#c3b566'], [-6, 6, '#d9604a']] as const) if (db > lo) { const a = y(Math.min(db, hi)); g.globalAlpha = 0.5; g.fillStyle = col; g.fillRect(X, a, bar, y(lo) - a); g.globalAlpha = 1; const r = lv[k + 2]; if (r > lo) { const b = y(Math.min(r, hi)); g.fillRect(X, b, bar, y(lo) - b); } }
        if (db >= hold[k]) { hold[k] = db; at[k] = performance.now(); } else if (performance.now() - at[k] > 1700) hold[k] -= 0.8; if (hold[k] > -60) { g.fillStyle = '#e6dfcf'; g.fillRect(X, y(hold[k]), bar, 1); }
        g.fillStyle = clip.current ? '#ff5a3f' : '#2a3034'; g.fillRect(X, 0, bar, 4);
      }
      g.fillStyle = 'rgb(230 223 207 / 0.25)'; g.fillRect(0, y(0), w, 1);
    }; f(); return () => cancelAnimationFrame(raf);
  }, []);
  return <canvas ref={ref} className="meter" style={{ width: wide ? 26 : 14 }} title="Click to clear the clip light" onClick={() => { clip.current = false; }} />;
}

function Strip({ t, sel }: { t: Track; sel: boolean }) {
  const pan = Math.round(t.pan * 100);
  return (
    <div className={`strip ${sel ? 'sel' : ''}`} style={{ '--c': t.color } as React.CSSProperties} onPointerDown={() => set({ selTrack: t.id })}>
      <div className="name clip-text" title={t.name}>{t.name}</div><Knob label={`${t.name} pan`} value={pan} min={-100} max={100} def={0} step={1} size={32} onChange={(v) => A.editTrack(t.id, (x) => { x.pan = v / 100; }, 'pan')} /><div className="dim" style={{ fontSize: 12, lineHeight: 1 }}>{pan === 0 ? 'Centre' : `${Math.abs(pan)}${pan < 0 ? ' L' : ' R'}`}</div>
      <div className="row" style={{ gap: 4 }}><button className={`tag mute ${t.mute ? 'on' : ''}`} aria-pressed={t.mute} aria-label={`Mute ${t.name}`} onClick={() => A.editTrack(t.id, (x) => { x.mute = !x.mute; })}>M</button><button className={`tag ${t.solo ? 'on' : ''}`} aria-pressed={t.solo} aria-label={`Solo ${t.name}`} onClick={() => A.editTrack(t.id, (x) => { x.solo = !x.solo; })}>S</button></div>
      <div className="fader-row"><Fader label={`${t.name} volume`} value={t.volumeDb} onChange={(v) => A.editTrack(t.id, (x) => { x.volumeDb = v; }, 'vol')} /><Meter read={() => live.meters[t.id]} /></div>
      <Num label={`${t.name} volume`} value={t.volumeDb} min={-60} max={12} unit="dB" onChange={(v) => A.editTrack(t.id, (x) => { x.volumeDb = v; }, 'vol')} />
    </div>
  );
}

/** Live spectrum of the master output, with a slow peak trace. */
function Spectrum() {
  const ref = useRef<HTMLCanvasElement>(null);
  useEffect(() => {
    const spec = new LiveSpectrum('tapMaster'); let raf = 0;
    const f = () => {
      raf = requestAnimationFrame(f); if (!ref.current) return; spec.tick(); const { g, w, h } = fitCanvas(ref.current); g.clearRect(0, 0, w, h); g.font = "11px 'IBM Plex Sans Condensed'";
      for (const hz of [50, 100, 200, 500, 1000, 2000, 5000, 10000]) { const x = (Math.log(hz / 25) / Math.log(800)) * w; g.fillStyle = '#242a2e'; g.fillRect(x, 0, 1, h); g.fillStyle = '#92958f'; g.fillText(hz >= 1000 ? `${hz / 1000}k` : String(hz), x + 3, h - 4); }
      const y = (db: number) => Math.min(h + 2, (-db / 90) * h); spec.trace(g, spec.level, w, 25, 20000, y); g.lineTo(w, h + 2); g.lineTo(0, h + 2); g.fillStyle = 'rgb(214 174 92 / 0.28)'; g.fill(); spec.trace(g, spec.peak, w, 25, 20000, y); g.strokeStyle = 'rgb(230 223 207 / 0.55)'; g.stroke();
    }; f(); return () => { spec.close(); cancelAnimationFrame(raf); };
  }, []);
  return <canvas ref={ref} role="img" aria-label="Master spectrum" />;
}

function Loudness() {
  const [, tick] = useState(0); useEffect(() => { const t = setInterval(() => tick((n) => n + 1), 200); return () => clearInterval(t); }, []);
  const f = (v: number) => (Number.isFinite(v) && v > -99 ? v.toFixed(1) : '–'), tp = live.truePeak > 0 ? gainToDb(live.truePeak) : -Infinity;
  return <div className="loud"><Spectrum /><div className="row"><dl className="grow"><dt title="Average over 0.4 s, LUFS">Momentary</dt><dt title="Average over 3 s, LUFS">Short</dt><dt title="Since playback started or last reset, LUFS">Integrated</dt><dt title="Highest true peak, dBTP">Peak</dt><dd>{f(live.momentary)}</dd><dd>{f(live.shortTerm)}</dd><dd>{f(live.integrated)}</dd><dd className={live.clipped || tp > 0 ? 'hot' : ''}>{f(tp)}</dd></dl><button onClick={() => { resetLoudness(); tick((n) => n + 1); }}>Reset</button></div>{live.clipped > 0 && <div style={{ color: 'var(--red)' }}>{live.clipped} samples clipped. Lower the master or add a limiter.</div>}</div>;
}

export function Mixer() {
  const tracks = useStore((s) => s.project.tracks), master = useStore((s) => s.project.master), sel = useStore((s) => s.selTrack);
  const vol = (v: number) => edit((p) => { p.master.volumeDb = v; }, 'mastervol');
  return <div className="mixer"><div className="strips">{tracks.map((t) => <Strip key={t.id} t={t} sel={t.id === sel} />)}</div><div className="master"><div className={`strip ${sel === 'master' ? 'sel' : ''}`} onPointerDown={() => set({ selTrack: 'master' })}><div className="name">Master</div><button style={{ width: '100%', padding: '3px 2px' }}>{master.effects.length ? `${master.effects.length} effect${master.effects.length > 1 ? 's' : ''}` : 'Effects'}</button><div className="fader-row"><Fader label="Master volume" value={master.volumeDb} onChange={vol} /><Meter wide read={() => live.master} /></div><Num label="Master volume" value={master.volumeDb} min={-60} max={12} unit="dB" onChange={vol} /></div><Loudness /></div></div>;
}

export function Transport() {
  const s = useStore(), { project: p } = s, clock = useRef<HTMLDivElement>(null);
  useEffect(() => { let raf = 0; const f = () => { raf = requestAnimationFrame(f); if (clock.current) clock.current.textContent = formatTime(playhead(), S().project.sampleRate); }; f(); return () => cancelAnimationFrame(raf); }, []);
  return (
    <div className="transport">
      <button className="icon" aria-label="Go to start" title="Go to start (Home)" onClick={() => seek(0)}><Icon n="start" /></button><button className={`play ${s.playing ? 'on' : ''}`} aria-label={s.playing ? 'Pause' : 'Play'} title="Play or pause (Space)" onClick={togglePlay}><Icon n={s.playing ? 'pause' : 'play'} /></button><button className={`icon ${p.loop.enabled ? 'on' : ''}`} aria-label="Loop" aria-pressed={p.loop.enabled} title="Loop the time selection (L)" onClick={A.loopRange}><Icon n="loop" /></button>
      <div className="clock" ref={clock}>0:00.000</div>{s.buffering && <span className="dim">Loading audio…</span>}<div className="sep" />
      <div className="seg" role="group" aria-label="Compare" style={{ width: 170 }}><button className={s.original ? 'on' : ''} aria-pressed={s.original} title="Hear the recordings without effects or spectral edits (A)" onClick={() => set({ original: true })}>A Original</button><button className={!s.original ? 'on' : ''} aria-pressed={!s.original} title="Hear the processed mix (A)" onClick={() => set({ original: false })}>B Processed</button></div>
      <div className="sep" /><span className="dim">Tempo</span><Num label="Tempo" value={p.tempo.bpm} min={0} max={400} digits={2} unit="BPM" onChange={(v) => edit((d) => { d.tempo.bpm = v; })} /><button className="quiet" title="Put beat 1 of the grid at the playhead" onClick={() => edit((d) => { d.tempo.offset = Math.round(playhead()); })}>Set beat 1</button>
      <span className="grow" />{s.range && <span className="dim">Selection {formatTime(s.range.start, p.sampleRate)} to {formatTime(s.range.end, p.sampleRate)} ({((s.range.end - s.range.start) / p.sampleRate).toFixed(3)} s)</span>}<span className="dim">{p.sampleRate / 1000} kHz</span>
    </div>
  );
}
