import { useEffect, useRef, useState } from 'react';
import { FFT } from '../../../engine/src/dsp';
import { projectEnd, type Project, type SourceRef } from '../../../shared/model';
import * as A from '../actions';
import { bytes, JobCancelled, render } from '../api';
import { onReport, playhead, seek } from '../audio';
import { fitCanvas } from '../spectrum';
import { fromHalf, SpecRenderer } from '../specgl';
import { edit, fail, findClip, formatTime, S, set, useStore, type SpecSettings } from '../store';
import { Icon, Num, openMenu, Slider } from './controls';

const LIVE_COLS = 1024, LIVE_HOP = 512, NOTES = ['C', 'C#', 'D', 'D#', 'E', 'F', 'F#', 'G', 'G#', 'A', 'A#', 'B'];
const WINDOWS: Record<string, string> = { hann: 'Hann', hamming: 'Hamming', blackman: 'Blackman', blackmanharris: 'Blackman-Harris', kaiser: 'Kaiser', rect: 'Rectangular' };
const clamp = (v: number, a: number, b: number) => Math.min(b, Math.max(a, v));
const hzText = (f: number) => (f >= 1000 ? `${(f / 1000).toFixed(f >= 10000 ? 1 : 2)} kHz` : `${f.toFixed(f < 100 ? 1 : 0)} Hz`);
const note = (f: number) => { const m = 69 + 12 * Math.log2(f / 440), n = Math.round(m), c = Math.round((m - n) * 100); return `${NOTES[((n % 12) + 12) % 12]}${Math.floor(n / 12) - 1}${c ? ` ${c > 0 ? '+' : ''}${c}` : ''}`; };
const yOf = (f: number, s: SpecSettings, h: number) => h * (1 - (s.log ? Math.log(f / s.low) / Math.log(s.high / s.low) : (f - s.low) / (s.high - s.low)));
const fOf = (y: number, s: SpecSettings, h: number) => { const p = 1 - y / h; return s.log ? s.low * (s.high / s.low) ** p : s.low + p * (s.high - s.low); };

function windowOf(name: string, n: number): Float64Array {
  const c = { hann: [0.5, 0.5], hamming: [0.54, 0.46], blackman: [0.42, 0.5, 0.08], blackmanharris: [0.35875, 0.48829, 0.14128, 0.01168], rect: [1] }[name], i0 = (x: number) => { let s = 1, t = 1; for (let k = 1; k < 40; k++) { t *= (x / (2 * k)) ** 2; s += t; } return s; };
  return Float64Array.from({ length: n }, (_, i) => (c ? c.reduce((s, a, k) => s + (k % 2 ? -a : a) * Math.cos((2 * Math.PI * k * i) / n), 0) : i0(9 * Math.sqrt(1 - ((2 * i) / n - 1) ** 2)) / i0(9)));
}

interface Loaded { key: string; data: Uint16Array; cols: number; bins: number; from: number; perCol: number; a: number; b: number; limit: [number, number]; fft: number }
/** What the current mode shows: a PCM file, where its frame 0 sits on the timeline, and the part that is audible. */
interface Subject { src: SourceRef; base: number; limit: [number, number] }
interface Bounced extends Subject { key: string }

const memo = new WeakMap<object, string>();
/** Only what changes the sound; renaming or resizing a track must not trigger a render. */
const soundKey = (o: object): string => { let k = memo.get(o); if (!k) memo.set(o, (k = JSON.stringify(o, (n, v) => (n === 'name' || n === 'color' || n === 'height' ? undefined : v)))); return k; };
const mixKey = (p: Project, target: string, original: boolean): string => `${original}|${p.sampleRate}|${target === 'master' ? p.tracks.map(soundKey).join() + soundKey(p.master) : soundKey(p.tracks.find((t) => t.id === target) ?? {})}`;

export function Spectrogram({ height }: { height: number }) {
  const spec = useStore((s) => s.spec), sel = useStore((s) => s.spectral), selClip = useStore((s) => s.selClips[0]), hasClip = useStore((s) => !!findClip(s.project, s.selClips[0])), trackName = useStore((s) => s.project.tracks.find((t) => t.id === s.selTrack)?.name), sr = useStore((s) => s.project.sampleRate), empty = useStore((s) => !s.project.tracks.some((t) => t.clips.length));
  const wrap = useRef<HTMLDivElement>(null), glc = useRef<HTMLCanvasElement>(null), over = useRef<HTMLCanvasElement>(null), readout = useRef<HTMLDivElement>(null), gl = useRef<SpecRenderer | null>(null), loaded = useRef<Loaded | null>(null), dirty = useRef(true), mouse = useRef<{ x: number; y: number } | null>(null), ring = useRef({ head: 0, fft: 0, data: new Float32Array(0) });
  const [busy, setBusy] = useState<string | null>(null), [error, setError] = useState<string | null>(null), shown = height > 30, upd = (p: Partial<SpecSettings>) => set((s) => ({ spec: { ...s.spec, ...p } }));

  /* Drawing: the texture only when something changed, the overlay every frame. */
  useEffect(() => {
    if (!shown) return; if (!gl.current) try { gl.current = new SpecRenderer(glc.current!); } catch (e) { setError((e as Error).message); return; }
    const r = gl.current!; let raf = 0; dirty.current = true; const off = useStore.subscribe((s, o) => { if (s.view !== o.view || s.spec !== o.spec || s.project !== o.project) dirty.current = true; });
    const size = new ResizeObserver(() => { dirty.current = true; }); size.observe(wrap.current!);
    const f = () => {
      raf = requestAnimationFrame(f); const box = wrap.current; if (!box || !box.clientWidth) return; const { spec: s, view: v, project: p, spectral, range, selClips } = S(), w = box.clientWidth, h = box.clientHeight, rate = p.sampleRate, l = loaded.current, isLive = s.mode === 'live';
      if (dirty.current || isLive) {
        dirty.current = false; r.resize(w, h); const c = { low: s.low, high: Math.min(s.high, rate / 2), log: s.log, min: s.min, max: s.max };
        if (isLive && ring.current.fft) r.draw({ ...c, start: 0, span: LIVE_COLS - 1, from: 0, perCol: 1, binsPerHz: ring.current.fft / rate, ring: ring.current.head, clip: [0, 1] });
        else if (!isLive && l) r.draw({ ...c, start: v.start - l.from, span: w * v.fpp, from: 0, perCol: l.perCol, binsPerHz: l.fft / rate, ring: -1, clip: [(l.limit[0] - v.start) / (w * v.fpp), (l.limit[1] - v.start) / (w * v.fpp)] });
        else r.clear();
      }
      const { g } = fitCanvas(over.current!), x = (t: number) => (t - v.start) / v.fpp, y = (q: number) => yOf(q, s, h); g.clearRect(0, 0, w, h); g.font = "11px 'IBM Plex Sans Condensed'"; g.textBaseline = 'middle';
      const marks = s.log ? [20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000, 40000, 80000] : (() => { const st = [50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000].find((q) => ((s.high - s.low) / q) * 22 < h) ?? 20000, o: number[] = []; for (let q = Math.ceil(s.low / st) * st; q <= s.high; q += st) o.push(q); return o; })();
      for (const q of marks) if (q >= s.low && q <= s.high) { const Y = Math.round(y(q)); g.fillStyle = 'rgb(230 223 207 / 0.09)'; g.fillRect(0, Y, w, 1); if (Y > 6 && Y < h - 5) { g.fillStyle = 'rgb(14 16 17 / 0.75)'; g.fillRect(0, Y - 7, 30, 14); g.fillStyle = '#c5c4bb'; g.fillText(q >= 1000 ? `${q / 1000}k` : String(q), 4, Y); } }
      if (!isLive) {
        if (range) { g.fillStyle = 'rgb(230 223 207 / 0.07)'; g.fillRect(x(range.start), 0, (range.end - range.start) / v.fpp, h); }
        const clip = s.mode === 'clip' && !S().original ? findClip(p, selClips[0])?.clip : null;
        if (clip) for (const e of clip.spectralEdits) { const k = 2 ** (clip.semitones / 12) * (clip.preservePitch ? 1 : clip.speed), a = x(e.start / clip.speed - clip.offset + clip.start), b = x(e.end / clip.speed - clip.offset + clip.start), t = y(Math.min(s.high, e.high * k)), d = y(Math.max(s.low, e.low * k)); g.setLineDash([4, 3]); g.strokeStyle = 'rgb(230 223 207 / 0.6)'; g.strokeRect(a + 0.5, t + 0.5, b - a, d - t); g.setLineDash([]); if (b - a > 40) { g.fillStyle = '#e6dfcf'; g.fillText(e.gainDb <= -96 ? 'Removed' : `${e.gainDb > 0 ? '+' : ''}${e.gainDb} dB`, a + 4, t + 8); } }
        if (spectral) { const a = x(spectral.start), b = x(spectral.end), t = y(Math.min(s.high, spectral.high)), d = y(Math.max(s.low, spectral.low)); g.fillStyle = 'rgb(214 174 92 / 0.14)'; g.fillRect(a, t, b - a, d - t); g.strokeStyle = '#d6ae5c'; g.lineWidth = 1.5; g.strokeRect(a, t, b - a, d - t); g.lineWidth = 1; }
        const ph = x(playhead()); if (ph >= 0 && ph <= w) { g.fillStyle = '#e6dfcf'; g.fillRect(Math.round(ph), 0, 1, h); }
      }
      const m = mouse.current, ro = readout.current!; ro.style.display = m ? 'block' : 'none';
      if (m) {
        const q = fOf(m.y, s, h); g.fillStyle = 'rgb(230 223 207 / 0.35)'; g.fillRect(m.x, 0, 1, h); g.fillRect(0, m.y, w, 1); let db = NaN, t = '';
        if (isLive) { const { head, data, fft } = ring.current, c = (Math.round((m.x / w) * (LIVE_COLS - 1)) + head) % LIVE_COLS; if (fft) db = data[c * (fft / 2 + 1) + Math.round((q * fft) / rate)]; t = `${(((w - m.x) / w) * LIVE_COLS * LIVE_HOP / rate).toFixed(2)} s ago`; }
        else { const fr = v.start + m.x * v.fpp; t = formatTime(fr, rate); if (l && fr >= l.limit[0] && fr <= l.limit[1]) { const c = Math.round((fr - l.from) / l.perCol), b = Math.round((q * l.fft) / rate); if (c >= 0 && c < l.cols && b < l.bins) db = fromHalf(l.data[c * l.bins + b]); } }
        ro.textContent = `${t}   ${hzText(q)} (${note(q)})   ${Number.isFinite(db) ? `${db.toFixed(1)} dB` : 'no audio'}`;
      }
    }; f(); return () => { cancelAnimationFrame(raf); off(); size.disconnect(); gl.current?.release(); gl.current = null; };
  }, [shown]);

  /* Loading: keeps a stretch around the visible part at enough resolution for the zoom. */
  useEffect(() => {
    if (!shown || spec.mode === 'live' || error) { setBusy(null); return; } let timer = 0, dead = false, run = 0, bounced: Bounced | null = null, cancel: (() => void) | null = null, abort = 0;
    loaded.current = null; dirty.current = true;
    const drop = () => { if (bounced) window.theka.dropRender(bounced.src.path); bounced = null; };
    const subject = (): Subject | 'render' | null => {
      const { project: p, original, selClips, selTrack, view: v } = S();
      if (spec.mode === 'clip') { const c = findClip(p, selClips[0])?.clip; return c ? { src: original ? c.dry : c.source, base: c.start - c.offset, limit: [c.start, c.start + c.length] } : null; }
      const target = spec.mode === 'master' ? 'master' : selTrack, end = projectEnd(p); if (!end || !target || (target === 'master') !== (spec.mode === 'master')) return null;
      const need = [Math.max(0, v.start), Math.min(end, v.start + A.viewWidth.px * v.fpp)]; if (need[1] <= need[0]) return null;
      return bounced && bounced.key === mixKey(p, target, original) && bounced.limit[0] <= need[0] && bounced.limit[1] >= need[1] ? bounced : 'render';
    };
    const load = async () => {
      const mine = ++run; abort = mine; const s = subject(); if (!s) { loaded.current = null; dirty.current = true; setBusy(null); return; }
      const { project: p, view: v, original, selTrack } = S(), span = A.viewWidth.px * v.fpp;
      try {
        let sub: Subject;
        if (s === 'render') {
          cancel?.(); setBusy(spec.mode === 'master' ? 'Rendering the mix…' : 'Rendering the track…'); const target = spec.mode === 'master' ? 'master' : selTrack!, key = mixKey(p, target, original), start = Math.max(0, Math.floor(v.start - span * 0.5)), end = Math.min(projectEnd(p), Math.ceil(v.start + span * 1.5));
          const r = await render('Render for spectrogram', { mode: 'bounce', project: A.engineProject(p), target, start, end, original }, { started: (c) => { cancel = c; } }); cancel = null;
          if (dead || mine !== abort) { window.theka.dropRender(r.source!.path); return; } drop(); bounced = { key, src: r.source!, base: start, limit: [start, end] }; sub = bounced;
        } else sub = s;
        const v0 = Math.max(sub.limit[0], v.start), v1 = Math.min(sub.limit[1], v.start + span); if (v1 <= v0) { setBusy(null); return; }
        const hop = clamp(Math.floor(v.fpp), 1, spec.fft / spec.overlap), key = [sub.src.path, sub.base, spec.fft, spec.overlap, spec.window, spec.channel].join('|'), l = loaded.current;
        if (l && l.key === key && l.a <= v0 && l.b >= v1 && l.perCol <= Math.max(hop, v.fpp * 1.7)) { l.limit = sub.limit; dirty.current = true; setBusy(null); return; }
        const a = Math.round(Math.max(sub.limit[0], v0 - span * 0.5)), b = Math.round(Math.min(sub.limit[1], v1 + span * 0.5)), cols = clamp(Math.ceil((b - a) / v.fpp), 16, Math.min(8192, gl.current!.maxSize)); if (s !== 'render' && !l) setBusy('Analysing…');
        const r = await bytes('/spectrum', { source: sub.src, start: a - sub.base, end: b - sub.base, cols, fft: spec.fft, hop, window: spec.window, channel: spec.channel }), m = JSON.parse(r.headers.get('x-spectrum')!) as { cols: number; bins: number; start: number; framesPerCol: number }, data = new Uint16Array(await r.arrayBuffer());
        if (dead || mine !== run) return; gl.current!.upload(data, m.bins, m.cols); loaded.current = { key, data, cols: m.cols, bins: m.bins, from: m.start + sub.base + (m.framesPerCol - hop) / 2, perCol: m.framesPerCol, a, b, limit: sub.limit, fft: spec.fft }; dirty.current = true; setBusy(null);
      } catch (e) { if (!dead && mine === run) { setBusy(null); if (!(e instanceof JobCancelled)) fail(e); } }
    };
    const soon = (ms: number) => { clearTimeout(timer); timer = window.setTimeout(() => void load(), ms); }; soon(0);
    const off = useStore.subscribe((s, o) => { if (s.view !== o.view || s.project !== o.project || s.original !== o.original || s.selClips !== o.selClips || s.selTrack !== o.selTrack) soon(spec.mode === 'clip' ? 90 : s.project !== o.project ? 700 : 250); });
    return () => { dead = true; clearTimeout(timer); off(); cancel?.(); drop(); };
  }, [shown, error, spec.mode, spec.fft, spec.overlap, spec.window, spec.channel]);

  /* Live: analyses the audio leaving the engine, two columns per report. */
  useEffect(() => {
    if (!shown || spec.mode !== 'live' || error || !gl.current) return; const n = Math.min(spec.fft, 8192), bins = n / 2 + 1, fft = new FFT(n), win = windowOf(spec.window, n), gain = 2 / win.reduce((a, b) => a + b, 0), buf = new Float32Array(n), re = new Float64Array(n), im = new Float64Array(n), col = new Float32Array(bins);
    ring.current = { head: 0, fft: n, data: new Float32Array(bins * LIVE_COLS).fill(-160) }; gl.current.upload(null, bins, LIVE_COLS, true); for (let i = 0; i < LIVE_COLS; i++) gl.current.column(i, ring.current.data.subarray(0, bins));
    const off = onReport((r) => {
      const x = S().selTrack === 'master' || !S().selTrack ? r.tapMaster : r.tap; if (!x || !r.playing) return;
      for (let at = 0; at < x.length; at += LIVE_HOP) { buf.copyWithin(0, LIVE_HOP); buf.set(x.subarray(at, at + LIVE_HOP), n - LIVE_HOP); for (let i = 0; i < n; i++) { re[i] = buf[i] * win[i]; im[i] = 0; } fft.forward(re, im); for (let k = 0; k < bins; k++) col[k] = 10 * Math.log10((re[k] ** 2 + im[k] ** 2) * gain * gain + 1e-16); const q = ring.current; q.data.set(col, q.head * bins); gl.current!.column(q.head, col); q.head = (q.head + 1) % LIVE_COLS; }
    }); return () => { off(); loaded.current = null; dirty.current = true; };
  }, [shown, error, spec.mode, spec.fft, spec.window]);

  const pos = (e: { clientX: number; clientY: number }) => { const b = wrap.current!.getBoundingClientRect(); return { x: clamp(e.clientX - b.left, 0, b.width), y: clamp(e.clientY - b.top, 0, b.height), h: b.height }; };
  useEffect(() => {
    const el = over.current; if (!el || !shown) return; const wheel = (e: WheelEvent) => {
      e.preventDefault(); const p = pos(e), { spec: s, view: v } = S(), d = e.deltaY || e.deltaX; if (e.ctrlKey) { A.zoom(d > 0 ? 1.25 : 0.8, p.x); return; } if (e.shiftKey) { set({ view: { ...v, start: Math.max(0, v.start + d * v.fpp) } }); return; }
      // Zooms frequency around the pointer, in the axis' own scale.
      const top = S().project.sampleRate / 2, k = d > 0 ? 1.18 : 0.85, u = 1 - p.y / p.h, F = (x: number) => (s.log ? Math.log(x) : x), I = (x: number) => (s.log ? Math.exp(x) : x), c = F(fOf(p.y, s, p.h)), sp = (F(s.high) - F(s.low)) * k, low = clamp(I(c - sp * u), s.log ? 10 : 0, top * 0.9), high = clamp(I(c + sp * (1 - u)), low + 40, top); upd({ low: Math.round(low * 10) / 10, high: Math.round(high) });
    }; el.addEventListener('wheel', wheel, { passive: false }); return () => el.removeEventListener('wheel', wheel);
  }, [shown]);
  const down = (e: React.PointerEvent) => {
    if (e.button || spec.mode === 'live') return; const el = over.current!, a = pos(e); let moved = false; el.setPointerCapture(e.pointerId);
    const go = (m: PointerEvent) => { const b = pos(m), { view: v, spec: s } = S(); mouse.current = b; if (!moved && Math.hypot(b.x - a.x, b.y - a.y) < 4) return; moved = true; const t = [a.x, b.x].map((x) => Math.max(0, Math.round(v.start + x * v.fpp))), f = [a.y, b.y].map((y) => fOf(y, s, b.h)); set({ spectral: { start: Math.min(...t), end: Math.max(...t), low: Math.min(...f), high: Math.max(...f) } }); };
    const up = () => { el.removeEventListener('pointermove', go); el.removeEventListener('pointerup', up); if (!moved) { set({ spectral: null }); seek(S().view.start + a.x * S().view.fpp); } }; el.addEventListener('pointermove', go); el.addEventListener('pointerup', up);
  };
  const editable = spec.mode === 'clip' ? hasClip : spec.mode === 'track' && !!trackName, message = error ?? (empty ? null : spec.mode === 'clip' && !hasClip ? 'Select a clip to see its spectrogram, or switch to Track or Master.' : spec.mode === 'track' && !trackName ? 'Select a track to see its spectrogram.' : null);
  const menu = (e: React.MouseEvent) => openMenu(e, [{ label: 'Show all frequencies', run: () => upd({ low: 30, high: Math.min(20000, sr / 2) }) }, { label: 'Bayan range, 40 to 500 Hz', run: () => upd({ low: 40, high: 500 }) }, { label: 'Dayan range, 200 Hz to 6 kHz', run: () => upd({ low: 200, high: 6000 }) }, { label: '', sep: true }, { label: 'Loop this region', disabled: !sel, run: loopSel }, { label: 'Clear region', disabled: !sel, run: () => set({ spectral: null }) }]);
  if (!shown) return null;
  return (
    <div className="spectro" style={{ height }}>
      <div className="controls">
        <div className="seg" role="group" aria-label="Spectrogram source">{(['clip', 'track', 'master', 'live'] as const).map((m) => <button key={m} className={spec.mode === m ? 'on' : ''} aria-pressed={spec.mode === m} title={{ clip: 'The selected clip, before effects', track: 'The selected track, after effects', master: 'The whole mix, after mastering', live: 'What is playing now' }[m]} onClick={() => upd({ mode: m })}>{m[0].toUpperCase() + m.slice(1)}</button>)}</div>
        <label className="field"><span>Scale</span><select value={spec.log ? 'log' : 'lin'} onChange={(e) => upd({ log: e.target.value === 'log', low: e.target.value === 'log' ? Math.max(20, spec.low) : spec.low })}><option value="log">Logarithmic</option><option value="lin">Linear</option></select></label>
        <label className="field"><span>FFT size</span><select value={spec.fft} onChange={(e) => upd({ fft: Number(e.target.value) })}>{[256, 512, 1024, 2048, 4096, 8192, 16384].map((n) => <option key={n} value={n}>{n} ({((n / sr) * 1000).toFixed(n < 1024 ? 1 : 0)} ms)</option>)}</select></label>
        <label className="field"><span>Hop</span><select value={spec.overlap} disabled={spec.mode === 'live'} onChange={(e) => upd({ overlap: Number(e.target.value) })}>{[1, 2, 4, 8, 16].map((n) => <option key={n} value={n}>{spec.fft / n} ({Math.round((1 - 1 / n) * 100)}% overlap)</option>)}</select></label>
        <label className="field"><span>Window</span><select value={spec.window} onChange={(e) => upd({ window: e.target.value })}>{Object.entries(WINDOWS).map(([k, n]) => <option key={k} value={k}>{n}</option>)}</select></label>
        <label className="field"><span>Channel</span><select value={spec.channel} disabled={spec.mode === 'live'} onChange={(e) => upd({ channel: e.target.value as SpecSettings['channel'] })}><option value="mix">Left + right</option><option value="left">Left</option><option value="right">Right</option><option value="side">Side (L − R)</option></select></label>
        <div className="field"><span>Level, dB</span><div className="pair"><Num label="Darkest level" value={spec.min} min={-160} max={spec.max - 6} digits={0} onChange={(v) => upd({ min: v })} /><Num label="Brightest level" value={spec.max} min={spec.min + 6} max={20} digits={0} onChange={(v) => upd({ max: v })} /></div></div>
        <div className="field"><span>Range, Hz</span><div className="pair"><Num label="Lowest frequency" value={spec.low} min={spec.log ? 10 : 0} max={spec.high - 40} digits={0} onChange={(v) => upd({ low: v })} /><Num label="Highest frequency" value={spec.high} min={spec.low + 40} max={sr / 2} digits={0} onChange={(v) => upd({ high: v })} /></div></div>
      </div>
      <div className="canvas-wrap" ref={wrap}>
        <canvas ref={glc} style={{ width: '100%', height: '100%' }} /><canvas ref={over} style={{ width: '100%', height: '100%', cursor: 'crosshair', touchAction: 'none' }} role="img" aria-label="Spectrogram" onPointerDown={down} onPointerMove={(e) => { mouse.current = pos(e); }} onPointerLeave={() => { mouse.current = null; }} onContextMenu={menu} />
        <div className="readout" ref={readout} />{(message || busy) && <div className="note">{message ?? busy}</div>}
        {sel && spec.mode !== 'live' && <RegionBar key={selClip} editable={editable} />}
      </div>
    </div>
  );
}

const loopSel = () => { const s = S().spectral; if (s) edit((p) => { p.loop = { start: s.start, end: s.end, enabled: true }; }); };
function RegionBar({ editable }: { editable: boolean }) {
  const sel = useStore((s) => s.spectral)!, [gain, setGain] = useState(-12), [busy, setBusy] = useState(false);
  const apply = async (g: number) => { setBusy(true); await A.applySpectral(sel, g); setBusy(false); set({ spectral: null }); }, put = (p: Partial<typeof sel>) => set({ spectral: { ...sel, ...p } });
  return <div className="region-bar" role="group" aria-label="Selected region" style={{ left: 40, bottom: 8 }}>
    <Num label="Region low frequency" value={sel.low} min={0} max={sel.high - 5} digits={0} unit="Hz" onChange={(v) => put({ low: v })} /><span className="dim">to</span><Num label="Region high frequency" value={sel.high} min={sel.low + 5} digits={0} unit="Hz" onChange={(v) => put({ high: v })} />
    {editable ? <><div style={{ width: 110 }}><Slider label="Region gain" value={gain} min={-48} max={24} def={0} step={0.5} onChange={setGain} /></div><Num label="Region gain" value={gain} min={-96} max={24} unit="dB" onChange={setGain} /><button className="primary" disabled={busy || !gain} onClick={() => void apply(gain)}>{busy ? 'Applying…' : gain < 0 ? 'Lower' : 'Raise'}</button><button disabled={busy} onClick={() => void apply(-96)}>Remove</button></> : <span className="dim">Switch to Clip or Track to change this region</span>}
    <button onClick={loopSel}>Loop</button><button className="icon quiet" aria-label="Clear region" onClick={() => set({ spectral: null })}><Icon n="x" /></button></div>;
}
