import { useCallback, useEffect, useRef, useState } from 'react';
import { automationAt, clipGainAt } from '../../../engine/src/graph';
import { gainToDb } from '../../../engine/src/dsp';
import { projectEnd, uid, type Clip, type Marker, type Project, type Track } from '../../../shared/model';
import * as A from '../actions';
import { live, onSeek, playhead, seek } from '../audio';
import { onPeaks, peaksFor, rangeOf, sampleAt } from '../peaks';
import { edit, findClip, formatTime, S, set, useStore, type MenuItem } from '../store';
import { Icon, openMenu } from './controls';

const RULER = 26, MARKS = 18, TOP = RULER + MARKS, EDGE = 7;
const AUTO = { volume: { min: -48, max: 12 }, pan: { min: -1, max: 1 } };
type Hit =
  | { kind: 'ruler' } | { kind: 'marks' } | { kind: 'marker'; marker: Marker } | { kind: 'none' } | { kind: 'lane'; track: Track }
  | { kind: 'clip'; clip: Clip; track: Track; part: 'body' | 'left' | 'right' | 'fadeIn' | 'fadeOut' } | { kind: 'auto'; track: Track; index: number; y: number };

const rgba = (hex: string, a: number) => `rgb(${parseInt(hex.slice(1, 3), 16)} ${parseInt(hex.slice(3, 5), 16)} ${parseInt(hex.slice(5, 7), 16)} / ${a})`;
/** Spacing in seconds that keeps ruler labels about 90 px apart. */
const tickStep = (secPerPx: number) => { const want = secPerPx * 90, p = 10 ** Math.floor(Math.log10(want)); if (want > 40) return [60, 120, 300, 600, 1800, 3600].find((s) => s >= want) ?? 7200; for (const m of [1, 2, 5, 10]) if (m * p >= want) return m * p; return p; };

export function snapTargets(p: Project, skip: Set<string>): number[] {
  const out = [0, playhead(), ...p.markers.map((m) => m.frame), p.loop.start, p.loop.end];
  for (const t of p.tracks) for (const c of t.clips) if (!skip.has(c.id)) out.push(c.start, c.start + c.length);
  return out;
}
const snapTo = (frame: number, targets: number[], p: Project, fpp: number): number => {
  if (!S().snap) return frame; let best = frame, dist = 8 * fpp; const all = [...targets];
  if (p.tempo.bpm > 0 && !p.markers.some((m) => m.kind === 'beat')) { const b = (60 * p.sampleRate) / p.tempo.bpm; all.push(p.tempo.offset + Math.round((frame - p.tempo.offset) / b) * b); }
  for (const t of all) { const d = Math.abs(t - frame); if (d < dist) { dist = d; best = t; } } return best;
};

export function Timeline() {
  const project = useStore((s) => s.project), selTrack = useStore((s) => s.selTrack), lanes = useStore((s) => s.lanes), tool = useStore((s) => s.tool);
  const wrap = useRef<HTMLDivElement>(null), base = useRef<HTMLCanvasElement>(null), over = useRef<HTMLCanvasElement>(null), hbar = useRef<HTMLDivElement>(null);
  const [scrollY, setScrollY] = useState(0), size = useRef({ w: 1000, h: 300 }), y = useRef(0), dirty = useRef(true), hover = useRef<number | null>(null); y.current = scrollY;
  const [dropping, setDropping] = useState(false), [rename, setRename] = useState<Marker | null>(null);
  const total = project.tracks.reduce((s, t) => s + t.height, 0);

  const hit = useCallback((px: number, py: number): Hit => {
    const { project: p, view: v, lanes: ln } = S(), x = (f: number) => (f - v.start) / v.fpp;
    if (py < RULER) return { kind: 'ruler' };
    if (py < TOP) { const m = [...p.markers].reverse().find((k) => Math.abs(x(k.frame) - px) < 6); return m ? { kind: 'marker', marker: m } : { kind: 'marks' }; }
    let ty = TOP - y.current;
    for (const t of p.tracks) {
      if (py >= ty && py < ty + t.height) {
        const lane = ln[t.id];
        if (lane) { const { min, max } = AUTO[lane], pts = t.automation[lane], yy = (val: number) => ty + 6 + (1 - (val - min) / (max - min)) * (t.height - 12); const index = pts.findIndex((q) => Math.hypot(x(q.frame) - px, yy(q.value) - py) < 8); return { kind: 'auto', track: t, index, y: ty }; }
        for (const c of [...t.clips].reverse()) {
          const a = x(c.start), b = x(c.start + c.length); if (px < a - 3 || px > b + 3) continue;
          const wide = b - a > 34, fi = a + c.fadeIn / v.fpp, fo = b - c.fadeOut / v.fpp;
          if (wide && py < ty + 14) { if (Math.abs(px - fi) < 7 || (px < a + 9 && !c.fadeIn)) return { kind: 'clip', clip: c, track: t, part: 'fadeIn' }; if (Math.abs(px - fo) < 7 || (px > b - 9 && !c.fadeOut)) return { kind: 'clip', clip: c, track: t, part: 'fadeOut' }; }
          const part = wide && px < a + EDGE ? 'left' : wide && px > b - EDGE ? 'right' : 'body'; return { kind: 'clip', clip: c, track: t, part };
        }
        return { kind: 'lane', track: t };
      }
      ty += t.height;
    }
    return { kind: 'none' };
  }, []);

  const draw = useCallback(() => {
    const cv = base.current; if (!cv) return; const g = cv.getContext('2d')!, { w, h } = size.current, { project: p, view: v, selClips, selTrack: st, range, lanes: ln } = S(), sr = p.sampleRate, x = (f: number) => (f - v.start) / v.fpp;
    g.setTransform(devicePixelRatio, 0, 0, devicePixelRatio, 0, 0); g.fillStyle = '#15181a'; g.fillRect(0, 0, w, h); g.font = "12px 'IBM Plex Sans Condensed'"; g.textBaseline = 'middle';
    const end = v.start + w * v.fpp, step = tickStep(v.fpp / sr);
    const verticals = () => {
      g.fillStyle = '#20262a';
      if (p.tempo.bpm > 0 && !p.markers.some((m) => m.kind === 'beat')) { let b = (60 * sr) / p.tempo.bpm; while (b / v.fpp < 14) b *= 4; for (let f = p.tempo.offset + Math.ceil((v.start - p.tempo.offset) / b) * b; f < end; f += b) g.fillRect(Math.round(x(f)), TOP, 1, h); } else for (let s = Math.ceil(v.start / sr / step) * step; s * sr < end; s += step) g.fillRect(Math.round(x(s * sr)), TOP, 1, h);
    };
    verticals();
    let ty = TOP - y.current; const out: [number, number] = [0, 0];
    for (const t of p.tracks) {
      const H = t.height; if (ty + H < TOP) { ty += H; continue; } if (ty > h) break;
      if (t.id === st) { g.fillStyle = 'rgb(255 255 255 / 0.022)'; g.fillRect(0, ty, w, H); }
      for (const c of t.clips) {
        const a = x(c.start), b = x(c.start + c.length); if (b < 0 || a > w) continue;
        const l = Math.max(0, a), r = Math.min(w, b), sel = selClips.includes(c.id), top = ty + 2, ch = H - 5;
        g.fillStyle = rgba(t.color, t.mute ? 0.1 : sel ? 0.3 : 0.18); g.fillRect(l, top, Math.max(1, r - l), ch);
        const pk = peaksFor(c.source), stereo = c.source.channels === 2 && ch > 70, rows = stereo ? 2 : 1, bodyTop = top + 15, bh = (ch - 17) / rows, gain = 10 ** (c.gainDb / 20);
        g.save(); g.beginPath(); g.rect(l, top, Math.max(1, r - l), ch); g.clip(); g.fillStyle = g.strokeStyle = rgba(t.color, t.mute ? 0.35 : 0.95);
        if (pk) for (let row = 0; row < rows; row++) {
          const mid = bodyTop + bh * (row + 0.5), amp = (bh / 2) * gain, lim = bh / 2;
          if (v.fpp < 0.5) {
            // Individual samples are visible: draw the actual points.
            g.beginPath(); const f0 = Math.max(0, Math.floor(v.start - c.start)), f1 = Math.min(c.length - 1, Math.ceil(end - c.start)); let pen = false;
            for (let f = f0; f <= f1; f++) { const s = sampleAt(c.source, row, c.offset + f); if (s === null) { pen = false; continue; } const X = x(c.start + f), Y = mid - Math.max(-lim, Math.min(lim, s * clipGainAt(c, f) * amp)); if (pen) g.lineTo(X, Y); else g.moveTo(X, Y); pen = true; if (v.fpp < 0.15) g.fillRect(X - 2, Y - 2, 4, 4); }
            g.stroke();
          } else for (let px = Math.floor(l); px < r; px++) {
            const f = v.start + px * v.fpp - c.start; if (f + v.fpp < 0 || f >= c.length) continue;
            if (!rangeOf(c.source, pk, row, c.offset + Math.max(0, f), c.offset + Math.min(c.length, f + v.fpp), out)) continue;
            const e = c.fadeIn || c.fadeOut ? clipGainAt(c, Math.max(0, f)) : 1, hi = Math.min(lim, out[1] * amp * e), lo = Math.max(-lim, out[0] * amp * e); g.fillRect(px, mid - hi, 1, Math.max(1, hi - lo));
          }
        } else { g.globalAlpha = 0.6; g.fillText('Drawing waveform…', l + 8, top + ch / 2); g.globalAlpha = 1; }
        if (c.spectralEdits.length) { g.fillStyle = '#d6ae5c'; for (const s of c.spectralEdits) g.fillRect(x(c.start - c.offset + s.start / c.speed), top + ch - 3, Math.max(2, (s.end - s.start) / c.speed / v.fpp), 2); }
        g.fillStyle = rgba(t.color, t.mute ? 0.25 : 0.5); g.fillRect(l, top, r - l, 14); g.fillStyle = '#f3ecdc';
        const label = `${c.name}${c.speed !== 1 ? `  ${c.speed}×` : ''}${c.semitones ? `  ${c.semitones > 0 ? '+' : ''}${c.semitones} st` : ''}${c.gainDb ? `  ${c.gainDb > 0 ? '+' : ''}${c.gainDb.toFixed(1)} dB` : ''}`; g.fillText(label, l + 12, top + 7.5, Math.max(1, r - l - 24));
        g.strokeStyle = 'rgb(243 236 220 / 0.75)'; g.fillStyle = 'rgb(14 16 17 / 0.35)'; g.lineWidth = 1;
        for (const [len, x0, dir] of [[c.fadeIn, a, 1], [c.fadeOut, b, -1]] as const) { const q = len / v.fpp; if (q > 1) { g.beginPath(); g.moveTo(x0, top + ch); for (let i = 0; i <= 16; i++) { const f = dir === 1 ? (i / 16) * len : c.length - (i / 16) * len; g.lineTo(x0 + dir * (i / 16) * q, top + ch - (ch - 1) * clipGainAt(c, Math.min(c.length - 1, Math.max(0, f)))); } g.stroke(); g.lineTo(x0, top); g.fill(); } if (sel) { g.fillStyle = '#e6dfcf'; g.fillRect(x0 + dir * q - (dir === 1 ? 0 : 6), top, 6, 6); g.fillStyle = 'rgb(14 16 17 / 0.35)'; } }
        g.restore(); if (sel) { g.strokeStyle = '#d6ae5c'; g.lineWidth = 1.5; g.strokeRect(a + 0.75, top + 0.75, b - a - 1.5, ch - 1.5); g.lineWidth = 1; } else { g.fillStyle = '#0e1011'; g.fillRect(a, top, 1, ch); g.fillRect(b - 1, top, 1, ch); }
      }
      const lane = ln[t.id];
      if (lane) {
        const { min, max } = AUTO[lane], pts = t.automation[lane], yy = (val: number) => ty + 6 + (1 - (val - min) / (max - min)) * (H - 12);
        g.fillStyle = 'rgb(21 24 26 / 0.55)'; g.fillRect(0, ty, w, H); g.strokeStyle = '#d6ae5c'; g.lineWidth = 1.5; g.beginPath(); g.moveTo(0, yy(automationAt(pts, v.start))); for (const q of pts) if (q.frame >= v.start && q.frame <= end) g.lineTo(x(q.frame), yy(q.value)); g.lineTo(w, yy(automationAt(pts, end))); g.stroke(); g.lineWidth = 1; g.fillStyle = '#e6dfcf';
        for (const q of pts) { g.beginPath(); g.arc(x(q.frame), yy(q.value), 4, 0, 7); g.fill(); }
        if (!pts.length) { g.fillStyle = '#92958f'; g.fillText(`Click to add a ${lane} point`, 12, ty + H - 12); }
      }
      g.fillStyle = '#0e1011'; g.fillRect(0, ty + H - 1, w, 1); ty += H;
    }
    if (range) { g.fillStyle = 'rgb(230 223 207 / 0.09)'; g.fillRect(x(range.start), RULER, (range.end - range.start) / v.fpp, h); g.fillStyle = 'rgb(230 223 207 / 0.5)'; g.fillRect(x(range.start), RULER, 1, h); g.fillRect(x(range.end), RULER, 1, h); }
    g.fillStyle = '#282d31'; g.fillRect(0, 0, w, RULER); g.fillStyle = '#1e2225'; g.fillRect(0, RULER, w, MARKS);
    if (p.loop.end > p.loop.start) { g.fillStyle = p.loop.enabled ? '#d6ae5c' : '#4d5559'; g.fillRect(x(p.loop.start), RULER - 4, (p.loop.end - p.loop.start) / v.fpp, 4); }
    g.fillStyle = '#92958f'; for (let s = Math.ceil(v.start / sr / step) * step; s * sr < end; s += step) { const X = Math.round(x(s * sr)); g.fillRect(X, 14, 1, 8); g.fillText(formatTime(Math.round(s * sr), sr, step >= 1 ? 0 : Math.min(5, Math.ceil(-Math.log10(step)))), X + 4, 11); }
    for (const m of p.markers) { const X = x(m.frame); if (X < -80 || X > w + 6) continue; const beat = m.kind === 'beat'; g.fillStyle = beat ? '#6d8f9c' : m.kind === 'sync' ? '#78ad84' : '#d6ae5c'; if (beat) g.fillRect(X, RULER + 5, 1, MARKS - 5); else { g.fillRect(X, RULER, 1.5, h); g.beginPath(); g.moveTo(X, RULER + 2); g.lineTo(X + 9, RULER + 6); g.lineTo(X, RULER + 11); g.fill(); if (m.label) g.fillText(m.label, X + 12, RULER + 9); } }
    g.fillStyle = '#0e1011'; g.fillRect(0, TOP - 1, w, 1);
    if (hbar.current) { const len = Math.max(projectEnd(p) * 1.1, end), bar = hbar.current.firstElementChild as HTMLElement; bar.style.left = `${(v.start / len) * 100}%`; bar.style.width = `${Math.min(100, ((w * v.fpp) / len) * 100)}%`; }
  }, []);

  useEffect(() => {
    const mark = () => { dirty.current = true; }, off = [useStore.subscribe(mark), onPeaks(mark), onSeek(mark)];
    const ro = new ResizeObserver(() => { const b = wrap.current!.getBoundingClientRect(); size.current = { w: b.width, h: b.height }; A.viewWidth.px = b.width; for (const c of [base.current!, over.current!]) { c.width = b.width * devicePixelRatio; c.height = b.height * devicePixelRatio; c.style.width = `${b.width}px`; c.style.height = `${b.height}px`; } mark(); }); ro.observe(wrap.current!);
    void document.fonts.ready.then(mark);
    let raf = 0; const loop = () => {
      raf = requestAnimationFrame(loop); const { view: v, follow } = S(), f = playhead(), { w, h } = size.current;
      if (live.playing && follow && !dragging.current) { const px = (f - v.start) / v.fpp; if (px > w * 0.92 || px < 0) set({ view: { ...v, start: Math.max(0, f - w * 0.08 * v.fpp) } }); }
      if (dirty.current) { dirty.current = false; draw(); }
      const g = over.current!.getContext('2d')!; g.setTransform(devicePixelRatio, 0, 0, devicePixelRatio, 0, 0); g.clearRect(0, 0, w, h); const X = (f - S().view.start) / S().view.fpp;
      if (hover.current !== null && S().tool === 'split') { g.fillStyle = 'rgb(214 174 92 / 0.8)'; g.fillRect(hover.current, TOP, 1, h); }
      if (X >= -6 && X <= w + 6) { g.fillStyle = '#f3ecdc'; g.fillRect(Math.round(X), 0, 1, h); g.beginPath(); g.moveTo(X - 5, 0); g.lineTo(X + 6, 0); g.lineTo(X + 0.5, 9); g.fill(); }
    }; raf = requestAnimationFrame(loop);
    return () => { off.forEach((o) => o()); ro.disconnect(); cancelAnimationFrame(raf); };
  }, [draw]);
  useEffect(() => { dirty.current = true; }, [scrollY]);
  useEffect(() => { const max = Math.max(0, total + 60 - (size.current.h - TOP)); if (scrollY > max) setScrollY(max); }, [total, scrollY]);

  const dragging = useRef(false);
  const local = (e: { clientX: number; clientY: number }) => { const b = wrap.current!.getBoundingClientRect(); return { px: e.clientX - b.left, py: e.clientY - b.top }; };
  const frameAt = (px: number) => Math.max(0, S().view.start + px * S().view.fpp);

  /** Follows the pointer until release; `key` groups everything into one undo step. */
  const drag = (e: React.PointerEvent, move: (m: { px: number; py: number; dx: number; dy: number; e: PointerEvent }, key: string) => void, up?: (moved: boolean) => void) => {
    const el = wrap.current!, s = local(e), key = `drag${uid()}`; let moved = false; el.setPointerCapture(e.pointerId); dragging.current = true;
    const go = (m: PointerEvent) => { const q = local(m), dx = q.px - s.px, dy = q.py - s.py; if (!moved && Math.hypot(dx, dy) < 3) return; moved = true; move({ ...q, dx, dy, e: m }, key); };
    const done = () => { dragging.current = false; el.removeEventListener('pointermove', go); el.removeEventListener('pointerup', done); el.removeEventListener('pointercancel', done); up?.(moved); };
    el.addEventListener('pointermove', go); el.addEventListener('pointerup', done); el.addEventListener('pointercancel', done);
  };
  const selectRange = (e: React.PointerEvent, click: () => void) => {
    const p = S().project, t = snapTargets(p, new Set()), a = snapTo(frameAt(local(e).px), t, p, S().view.fpp);
    drag(e, ({ px }) => { const b = snapTo(frameAt(px), t, p, S().view.fpp); set({ range: Math.abs(b - a) < 1 ? null : { start: Math.round(Math.min(a, b)), end: Math.round(Math.max(a, b)) } }); }, (m) => { if (!m) click(); });
  };

  const down = (e: React.PointerEvent) => {
    if (e.button === 1) { const v = S().view, y0 = scrollY; drag(e, ({ dx, dy }) => { set({ view: { ...v, start: Math.max(0, v.start - dx * v.fpp) } }); setScrollY(Math.max(0, y0 - dy)); }); return; }
    if (e.button !== 0) return; const { px, py } = local(e), h = hit(px, py), p = S().project, fpp = S().view.fpp;
    if (h.kind === 'ruler' || h.kind === 'marks') { selectRange(e, () => { seek(frameAt(px)); set({ range: null }); }); return; }
    if (h.kind === 'marker') { const m0 = h.marker, t = snapTargets(p, new Set()).filter((f) => f !== m0.frame); drag(e, ({ dx }, key) => A.editMarker(m0.id, (m) => { m.frame = Math.max(0, Math.round(snapTo(m0.frame + dx * fpp, t, p, fpp))); }, key), (moved) => { if (!moved) seek(m0.frame); }); return; }
    if (h.kind === 'none') { selectRange(e, () => { seek(frameAt(px)); set({ selClips: [], range: null }); }); return; }
    if (S().selTrack !== h.track.id) set({ selTrack: h.track.id });
    if (h.kind === 'auto') { automation(e, h); return; }
    if (h.kind === 'lane') { selectRange(e, () => { seek(frameAt(px)); set({ selClips: [], range: null }); }); return; }
    const { clip, part } = h;
    if (S().tool === 'split') { A.splitAt(frameAt(px), clip.id); return; }
    let ids = S().selClips; const many = e.shiftKey || e.ctrlKey;
    if (many) ids = ids.includes(clip.id) ? ids.filter((i) => i !== clip.id) : [...ids, clip.id]; else if (!ids.includes(clip.id)) ids = [clip.id]; set({ selClips: ids }); if (!ids.includes(clip.id)) return;
    if (part === 'body') { moveClips(e, clip, ids, many); return; }
    const t = snapTargets(p, new Set([clip.id])), c0 = clip, end = c0.start + c0.length;
    drag(e, ({ px: q }, key) => {
      const f = Math.round(snapTo(frameAt(q), t, p, fpp));
      A.editClip(clip.id, (c) => {
        if (part === 'left' || part === 'right') { Object.assign(c, { start: c0.start, offset: c0.offset, length: c0.length, fadeIn: c0.fadeIn, fadeOut: c0.fadeOut }); A.trim(c, part === 'left' ? Math.min(f, end - 32) : c0.start, part === 'right' ? Math.max(f, c0.start + 32) : end); } else if (part === 'fadeIn') c.fadeIn = Math.max(0, Math.min(c.length - c.fadeOut, f - c.start)); else c.fadeOut = Math.max(0, Math.min(c.length - c.fadeIn, end - f));
      }, key);
    });
  };
  const moveClips = (e: React.PointerEvent, lead: Clip, ids: string[], many: boolean) => {
    let from = S().project, list = ids, start = lead.start, first = true; const fpp = S().view.fpp;
    let t = snapTargets(from, new Set(ids));
    drag(e, ({ dx, py, e: m }, key) => {
      if (first) { first = false; if (m.altKey) { const map = new Map(ids.map((i) => [i, uid()])); edit((p) => { for (const tr of p.tracks) for (const c of [...tr.clips]) if (map.has(c.id)) tr.clips.push({ ...(JSON.parse(JSON.stringify(c)) as Clip), id: map.get(c.id)! }); }, key); from = S().project; list = [...map.values()]; set({ selClips: list }); t = snapTargets(from, new Set(list)); } }
      const all = from.tracks.flatMap((tr, i) => tr.clips.filter((c) => list.includes(c.id)).map((c) => ({ c, i }))), min = Math.min(...all.map((a) => a.c.start));
      const want = start + dx * fpp, a = snapTo(want, t, from, fpp), b = snapTo(want + lead.length, t, from, fpp) - lead.length, s = Math.abs(a - want) > 0 && (Math.abs(b - want) === 0 || Math.abs(a - want) <= Math.abs(b - want)) ? a : b;
      const d = Math.max(-min, Math.round(s - start)); let ty = TOP - y.current, at = from.tracks.length - 1; for (let i = 0; i < from.tracks.length; i++) { if (py < ty + from.tracks[i].height) { at = i; break; } ty += from.tracks[i].height; }
      const home = from.tracks.findIndex((tr) => tr.clips.some((c) => c.id === list[ids.indexOf(lead.id)])), lo = Math.min(...all.map((q) => q.i)), hi = Math.max(...all.map((q) => q.i)), di = Math.max(-lo, Math.min(from.tracks.length - 1 - hi, at - home));
      edit((p) => { for (const tr of p.tracks) tr.clips = tr.clips.filter((c) => !list.includes(c.id)); for (const { c, i } of all) p.tracks[i + di].clips.push({ ...c, start: c.start + d }); }, key);
    }, (moved) => { if (!moved && !many) set({ selClips: [lead.id] }); });
  };
  const automation = (e: React.PointerEvent, h: Extract<Hit, { kind: 'auto' }>) => {
    const lane = S().lanes[h.track.id], { min, max } = AUTO[lane], id = h.track.id, val = (py: number) => { const v = max - ((py - h.y - 6) / (h.track.height - 12)) * (max - min), q = lane === 'volume' ? Math.round(v * 10) / 10 : Math.round(v * 100) / 100; return Math.min(max, Math.max(min, Math.abs(q) < (max - min) / 60 ? 0 : q)); };
    const { px, py } = local(e), at = Math.round(frameAt(px)); let frame = h.index >= 0 ? h.track.automation[lane][h.index].frame : at;
    if (h.index < 0) A.editTrack(id, (t) => { t.automation[lane].push({ frame: at, value: val(py) }); t.automation[lane].sort((a, b) => a.frame - b.frame); });
    drag(e, ({ px: qx, py: qy }, key) => { const old = frame, others = S().project.tracks.find((t) => t.id === id)!.automation[lane]; let next = Math.round(frameAt(qx)); while (others.some((q) => q.frame === next && q.frame !== old)) next++; A.editTrack(id, (t) => { const q = t.automation[lane].find((z) => z.frame === old); if (q) { q.frame = next; q.value = val(qy); } t.automation[lane].sort((a, b) => a.frame - b.frame); }, key); frame = next; });
  };

  const cursor = (e: React.PointerEvent) => {
    const { px, py } = local(e); hover.current = px; if (dragging.current) return; const h = hit(px, py);
    wrap.current!.style.cursor = h.kind === 'clip' ? (tool === 'split' ? 'col-resize' : h.part === 'body' ? 'grab' : h.part === 'left' || h.part === 'right' ? 'ew-resize' : 'pointer') : h.kind === 'auto' ? (h.index >= 0 ? 'move' : 'crosshair') : h.kind === 'marker' ? 'pointer' : 'text';
  };
  useEffect(() => {
    const el = wrap.current!, wheel = (e: WheelEvent) => {
      e.preventDefault(); const { px } = local(e), v = S().view;
      if (e.ctrlKey) A.zoom(Math.exp(e.deltaY * 0.0022), px); else if (e.altKey) { const f = Math.exp(-e.deltaY * 0.001); edit((p) => { for (const t of p.tracks) t.height = Math.max(46, Math.min(400, t.height * f)); }, 'heights'); } else if (e.shiftKey || Math.abs(e.deltaX) > Math.abs(e.deltaY)) set({ view: { ...v, start: Math.max(0, v.start + (e.deltaX || e.deltaY) * v.fpp) } }); else setScrollY((s) => { const all = S().project.tracks.reduce((a, t) => a + t.height, 0); return Math.max(0, Math.min(Math.max(0, all + 60 - (size.current.h - TOP)), s + e.deltaY)); });
    }; el.addEventListener('wheel', wheel, { passive: false }); return () => el.removeEventListener('wheel', wheel);
  }, []);

  const context = (e: React.MouseEvent) => {
    const { px, py } = local(e), h = hit(px, py), f = frameAt(px);
    if (h.kind === 'clip') {
      if (!S().selClips.includes(h.clip.id)) set({ selClips: [h.clip.id] }); set({ selTrack: h.track.id }); const c = h.clip, m = S().project.media[c.mediaId];
      openMenu(e, [
        { label: 'Split here', key: 'S', run: () => A.splitAt(f, c.id) }, { label: 'Duplicate', key: 'Ctrl+D', run: A.duplicateClips }, { label: 'Crop to time selection', disabled: !S().range, run: A.cropToRange }, { label: 'Delete', key: 'Del', danger: true, run: A.deleteSelection }, { label: '', sep: true },
        { label: 'Fade in to here', run: () => A.editClip(c.id, (x) => { x.fadeIn = Math.round(Math.min(f - x.start, x.length - x.fadeOut)); }) }, { label: 'Fade out from here', run: () => A.editClip(c.id, (x) => { x.fadeOut = Math.round(Math.min(x.start + x.length - f, x.length - x.fadeIn)); }) }, { label: 'Clear fades', disabled: !c.fadeIn && !c.fadeOut, run: () => A.editClip(c.id, (x) => { x.fadeIn = x.fadeOut = 0; }) }, { label: '', sep: true },
        { label: 'Match loudness to −18 LUFS', run: () => void A.normalizeClip(c.id, -18) }, { label: 'Align to another clip…', run: () => set({ dialog: 'align', dialogArg: c.id }) }, { label: 'Detect beats', run: () => void A.detectBeats(c.id) }, { label: 'Separate into stems…', disabled: !m, run: () => set({ dialog: 'separate', dialogArg: c.mediaId }) },
      ]);
    } else if (h.kind === 'marker') { const k = h.marker, kind = (v: Marker['kind'], label: string): MenuItem => ({ label, checked: k.kind === v, run: () => A.editMarker(k.id, (x) => { x.kind = v; }) }); openMenu(e, [{ label: 'Rename…', run: () => setRename(k) }, kind('beat', 'Beat'), kind('transition', 'Transition'), kind('sync', 'Sync point'), { label: '', sep: true }, { label: 'Delete marker', danger: true, run: () => A.removeMarker(k.id) }, { label: 'Delete all beat markers', danger: true, run: () => edit((p) => { p.markers = p.markers.filter((x) => x.kind !== 'beat'); }) }]); } else if (h.kind === 'auto') {
      const lane = S().lanes[h.track.id]; openMenu(e, [{ label: 'Delete point', disabled: h.index < 0, danger: true, run: () => A.editTrack(h.track.id, (t) => { t.automation[lane].splice(h.index, 1); }) }, { label: `Clear ${lane} automation`, danger: true, disabled: !h.track.automation[lane].length, run: () => A.editTrack(h.track.id, (t) => { t.automation[lane] = []; }) }]);
    } else openMenu(e, [
      { label: 'Add transition marker', key: 'M', run: () => A.addMarker('transition', f) }, { label: 'Add sync marker', run: () => A.addMarker('sync', f) }, { label: 'Add beat marker', key: 'B', run: () => A.addMarker('beat', f) }, { label: '', sep: true },
      { label: 'Loop time selection', key: 'L', disabled: !S().range, run: A.loopRange }, { label: 'Clear audio in time selection', disabled: !S().range, danger: true, run: A.clearRange }, { label: 'Zoom to time selection', key: 'Z', disabled: !S().range, run: A.zoomToRange }, { label: '', sep: true }, { label: 'Add track', key: 'Ctrl+T', run: A.addTrack },
    ]);
  };
  const drop = (e: React.DragEvent) => {
    e.preventDefault(); setDropping(false); const { px, py } = local(e), h = hit(Math.max(0, px), py), trackId = 'track' in h ? h.track.id : undefined, frame = Math.round(snapTo(frameAt(px), snapTargets(S().project, new Set()), S().project, S().view.fpp));
    const id = e.dataTransfer.getData('theka/media'); if (id) A.placeMedia(id, frame, trackId); else void A.importFiles([...e.dataTransfer.files].map((f) => window.theka.pathFor(f)), { frame: S().project.tracks.length ? frame : 0, trackId });
  };
  const barDrag = (e: React.PointerEvent) => { const el = hbar.current!, v = S().view, x0 = e.clientX, len = Math.max(projectEnd(S().project) * 1.1, v.start + size.current.w * v.fpp); el.setPointerCapture(e.pointerId); const go = (m: PointerEvent) => set({ view: { ...S().view, start: Math.max(0, v.start + ((m.clientX - x0) / el.clientWidth) * len) } }), up = () => { el.removeEventListener('pointermove', go); el.removeEventListener('pointerup', up); }; el.addEventListener('pointermove', go); el.addEventListener('pointerup', up); };

  let ty = -scrollY;
  return (
    <div className={`timeline ${dropping ? 'dropping' : ''}`}>
      <div className="heads">
        <div className="corner"><h2 className="grow">Tracks</h2><button className="icon quiet" aria-label="Add track" title="Add track (Ctrl+T)" onClick={A.addTrack}><Icon n="plus" /></button></div>
        <div style={{ position: 'relative' }}>{project.tracks.map((t) => { const top = ty; ty += t.height; return <Head key={t.id} t={t} top={top} sel={t.id === selTrack} lane={lanes[t.id]} />; })}</div>
      </div>
      <div className="canvas-wrap" ref={wrap} role="application" aria-label="Timeline" onPointerDown={down} onPointerMove={cursor} onPointerLeave={() => { hover.current = null; }} onContextMenu={context} onDragOver={(e) => { e.preventDefault(); setDropping(true); }} onDragLeave={() => setDropping(false)} onDrop={drop}
        onDoubleClick={(e) => { const { px, py } = local(e), h = hit(px, py); if (h.kind === 'marker') setRename(h.marker); else if (h.kind === 'marks') A.addMarker('transition', frameAt(px)); else if (h.kind === 'clip') { const f = findClip(S().project, h.clip.id); if (f) set({ range: { start: f.clip.start, end: f.clip.start + f.clip.length } }); } }}>
        <canvas ref={base} /><canvas ref={over} style={{ pointerEvents: 'none' }} />
        {!project.tracks.length && <div className="drop"><div><h2>Drop the song and your tabla take here</h2><p className="dim">Each file gets its own track. Video files work too; Theka takes the audio out of them.</p><div className="row"><button className="primary" onPointerDown={(e) => e.stopPropagation()} onClick={async () => A.importFiles(await window.theka.dialog('media'), { frame: 0 })}>Import files</button><button onPointerDown={(e) => e.stopPropagation()} onClick={() => A.openProject()}>Open project</button></div></div></div>}
        {rename && <input type="text" autoFocus defaultValue={rename.label} aria-label="Marker name" placeholder="Marker name" style={{ position: 'absolute', left: Math.max(0, (rename.frame - S().view.start) / S().view.fpp), top: RULER, height: MARKS, minHeight: 0, width: 150, zIndex: 4 }} onPointerDown={(e) => e.stopPropagation()} onBlur={(e) => { const v = e.target.value; A.editMarker(rename.id, (m) => { m.label = v; }); setRename(null); }} onKeyDown={(e) => { e.stopPropagation(); if (e.key === 'Enter') e.currentTarget.blur(); if (e.key === 'Escape') setRename(null); }} />}
      </div>
      <div /><div className="hbar" ref={hbar} onPointerDown={barDrag}><div /></div>
    </div>
  );
}

function Head({ t, top, sel, lane }: { t: Track; top: number; sel: boolean; lane?: 'volume' | 'pan' }) {
  const [name, setName] = useState(false);
  const cycle = () => set((s) => { const l = { ...s.lanes }; if (!lane) l[t.id] = 'volume'; else if (lane === 'volume') l[t.id] = 'pan'; else delete l[t.id]; return { lanes: l }; });
  const menu = (e: React.MouseEvent) => openMenu(e, [
    { label: 'Rename', run: () => setName(true) }, { label: 'Duplicate track', run: () => A.duplicateTrack(t.id) }, { label: 'Move up', run: () => A.moveTrack(t.id, -1) }, { label: 'Move down', run: () => A.moveTrack(t.id, 1) }, { label: '', sep: true },
    { label: 'Import into this track…', run: async () => A.importFiles(await window.theka.dialog('media'), { frame: playhead(), trackId: t.id }) }, { label: 'Show spectrogram', run: () => set((s) => ({ selTrack: t.id, spec: { ...s.spec, mode: 'track' } })) }, { label: '', sep: true }, { label: 'Delete track', danger: true, run: () => A.removeTrack(t.id) },
  ]);
  return (
    <div className={`head ${sel ? 'sel' : ''}`} style={{ top, height: t.height, '--c': t.color } as React.CSSProperties} onPointerDown={() => set({ selTrack: t.id })} onContextMenu={menu}>
      <div className="row"><div className="title grow clip-text" onDoubleClick={() => setName(true)}>{name ? <input type="text" autoFocus defaultValue={t.name} aria-label="Track name" onBlur={(e) => { const v = e.target.value.trim(); if (v) A.editTrack(t.id, (x) => { x.name = v; }); setName(false); }} onKeyDown={(e) => { e.stopPropagation(); if (e.key === 'Enter' || e.key === 'Escape') e.currentTarget.blur(); }} /> : t.name}</div><button className="icon quiet" style={{ height: 20 }} aria-label={`${t.name} menu`} onClick={menu}><Icon n="more" /></button></div>
      <div className="row">
        <button className={`tag mute ${t.mute ? 'on' : ''}`} aria-pressed={t.mute} aria-label="Mute" title="Mute" onClick={() => A.editTrack(t.id, (x) => { x.mute = !x.mute; })}>M</button>
        <button className={`tag ${t.solo ? 'on' : ''}`} aria-pressed={t.solo} aria-label="Solo" title="Solo" onClick={() => A.editTrack(t.id, (x) => { x.solo = !x.solo; })}>S</button>
        <button className={`tag ${lane ? 'on' : ''}`} style={{ width: 'auto', padding: '0 6px' }} title="Show volume, then pan automation" onClick={cycle}>{lane === 'pan' ? 'Pan' : lane === 'volume' ? 'Vol' : 'Auto'}</button><span className="grow" /><TrackMeter id={t.id} />
      </div>
      {t.height > 74 && <div className="dim clip-text" style={{ fontSize: 12 }}>{t.volumeDb.toFixed(1)} dB{t.pan ? `, pan ${Math.round(Math.abs(t.pan) * 100)}${t.pan < 0 ? 'L' : 'R'}` : ''}{t.effects.length ? `, ${t.effects.length} effect${t.effects.length > 1 ? 's' : ''}` : ''}</div>}
      <div className="grip" onPointerDown={(e) => { e.stopPropagation(); const el = e.currentTarget, y0 = e.clientY, h0 = t.height, key = `drag${uid()}`; el.setPointerCapture(e.pointerId); const go = (m: PointerEvent) => A.editTrack(t.id, (x) => { x.height = Math.max(46, Math.min(400, h0 + m.clientY - y0)); }, key), up = () => { el.removeEventListener('pointermove', go); el.removeEventListener('pointerup', up); }; el.addEventListener('pointermove', go); el.addEventListener('pointerup', up); }} />
    </div>
  );
}
function TrackMeter({ id }: { id: string }) {
  const ref = useRef<HTMLDivElement>(null);
  useEffect(() => { let raf = 0, shown = -60; const f = () => { raf = requestAnimationFrame(f); const m = live.meters[id], v = m && performance.now() - live.stamp < 200 ? gainToDb(Math.max(m[0], m[1])) : -90; shown = Math.max(v, shown - 1.2); if (ref.current) { ref.current.style.width = `${Math.max(0, Math.min(1, (shown + 60) / 60)) * 100}%`; ref.current.style.background = shown > 0 ? '#d9604a' : shown > -9 ? '#d6ae5c' : '#78ad84'; } }; f(); return () => cancelAnimationFrame(raf); }, [id]);
  return <div style={{ width: 62, height: 4, background: 'var(--well)' }}><div ref={ref} style={{ height: '100%', width: 0 }} /></div>;
}
