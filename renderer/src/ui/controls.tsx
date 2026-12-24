import { useEffect, useRef, useState, type PointerEvent, type ReactNode } from 'react';
import { set, useStore, type MenuItem } from '../store';

interface Range { value: number; min: number; max: number; def?: number; log?: boolean; step?: number; label: string; onChange: (v: number) => void }
const clamp = (v: number, a: number, b: number) => Math.min(b, Math.max(a, v));
const toPos = (r: Range) => (r.log ? Math.log(Math.max(r.value, r.min) / r.min) / Math.log(r.max / r.min) : (r.value - r.min) / (r.max - r.min));
const fromPos = (r: Range, p: number) => { const v = r.log ? r.min * (r.max / r.min) ** clamp(p, 0, 1) : r.min + clamp(p, 0, 1) * (r.max - r.min), s = r.step ?? 0.01; return clamp(Number((Math.round(v / s) * s).toFixed(6)), r.min, r.max); };

/** Shared drag, wheel, keyboard and double-click behaviour for every continuous control. */
function useDrag(r: Range, axis: 'x' | 'y', length: number | (() => number), absolute = false) {
  const now = useRef(r); now.current = r;
  const move = (p: number) => { const v = fromPos(now.current, p); if (v !== now.current.value) now.current.onChange(v); };
  return {
    role: 'slider', tabIndex: 0, 'aria-label': r.label, 'aria-valuemin': r.min, 'aria-valuemax': r.max, 'aria-valuenow': r.value,
    onPointerDown(e: PointerEvent<HTMLElement>) {
      if (e.button) return; const el = e.currentTarget; el.setPointerCapture(e.pointerId); const box = el.getBoundingClientRect(), len = typeof length === 'function' ? length() : length;
      let pos = absolute && axis === 'x' ? (e.clientX - box.left) / box.width : toPos(now.current); if (absolute) move(pos);
      const go = (m: globalThis.PointerEvent) => { pos += ((axis === 'x' ? m.movementX : -m.movementY) / len) * (m.shiftKey ? 0.15 : 1); move(pos); };
      const up = () => { el.removeEventListener('pointermove', go); el.removeEventListener('pointerup', up); el.removeEventListener('pointercancel', up); };
      el.addEventListener('pointermove', go); el.addEventListener('pointerup', up); el.addEventListener('pointercancel', up);
    },
    onDoubleClick() { if (r.def !== undefined) r.onChange(r.def); },
    onKeyDown(e: React.KeyboardEvent) {
      const d = { ArrowUp: 1, ArrowRight: 1, ArrowDown: -1, ArrowLeft: -1, PageUp: 10, PageDown: -10 }[e.key]; if (!d) return; e.preventDefault(); e.stopPropagation(); move(toPos(now.current) + d * 0.01);
    },
  };
}

export function Slider(r: Range) {
  const ref = useRef<HTMLDivElement>(null), p = clamp(toPos(r), 0, 1), zero = r.min < 0 && r.max > 0 && !r.log ? -r.min / (r.max - r.min) : 0;
  return <div ref={ref} className="slider" {...useDrag(r, 'x', () => ref.current!.clientWidth, true)}><i style={{ left: `${Math.min(p, zero) * 100}%`, width: `${Math.abs(p - zero) * 100}%` }} /><b style={{ left: `${p * 100}%` }} /></div>;
}

/** A tabla head from above: iron centre, skin ring, brass arc for the value. */
export function Knob(r: Range & { size?: number }) {
  const s = r.size ?? 34, p = clamp(toPos(r), 0, 1), c = s / 2, R = c - 2, A = (t: number) => (-225 + 270 * t) * (Math.PI / 180), z = r.min < 0 && r.max > 0 ? 0.5 : 0;
  const pt = (t: number, q: number) => `${c + q * Math.cos(A(t))} ${c + q * Math.sin(A(t))}`, a = Math.min(p, z), b = Math.max(p, z);
  return (
    <svg className="knob" width={s} height={s} style={{ cursor: 'ns-resize', touchAction: 'none', flex: 'none' }} {...(useDrag(r, 'y', 160) as object)}>
      <path d={`M${pt(0, R)} A${R} ${R} 0 1 1 ${pt(1, R)}`} fill="none" stroke="#454e53" strokeWidth="2" />
      {b - a > 0.004 && <path d={`M${pt(a, R)} A${R} ${R} 0 ${b - a > 0.667 ? 1 : 0} 1 ${pt(b, R)}`} fill="none" stroke="var(--brass)" strokeWidth="2.5" />}
      <circle cx={c} cy={c} r={R - 3.5} fill="#cbbfa5" /><circle cx={c} cy={c} r={(R - 3.5) * 0.62} fill="#17191a" />
      <line x1={c + (R - 4) * 0.62 * Math.cos(A(p))} y1={c + (R - 4) * 0.62 * Math.sin(A(p))} x2={c + (R - 3.5) * Math.cos(A(p))} y2={c + (R - 3.5) * Math.sin(A(p))} stroke="#17191a" strokeWidth="2" />
    </svg>
  );
}

export function Num({ value, onChange, min = -Infinity, max = Infinity, digits = 1, unit = '', label }: { value: number; onChange: (v: number) => void; min?: number; max?: number; digits?: number; unit?: string; label: string }) {
  const [text, setText] = useState<string | null>(null), shown = `${Number(value.toFixed(digits))}${unit ? ` ${unit}` : ''}`;
  const commit = () => { if (text !== null) { let v = parseFloat(text.replace(',', '.')); if (/k(hz)?\s*$/i.test(text)) v *= 1000; if (Number.isFinite(v)) onChange(clamp(v, min, max)); setText(null); } };
  return <input className="num" aria-label={label} value={text ?? shown} onFocus={(e) => { setText(String(Number(value.toFixed(digits)))); const t = e.currentTarget; requestAnimationFrame(() => t.select()); }} onChange={(e) => setText(e.target.value)} onBlur={commit} onKeyDown={(e) => { e.stopPropagation(); if (e.key === 'Enter') { commit(); e.currentTarget.blur(); } if (e.key === 'Escape') { setText(null); const t = e.currentTarget; requestAnimationFrame(() => t.blur()); } }} />;
}
export function Param(r: Range & { unit?: string }) {
  const digits = (r.step ?? 0.01) >= 1 ? 0 : (r.step ?? 0.01) >= 0.1 ? 1 : 2;
  return <div className="param"><span>{r.label}</span><Slider {...r} /><Num label={r.label} value={r.value} min={r.min} max={r.max} digits={digits} unit={r.unit} onChange={r.onChange} /></div>;
}

export function Splitter({ dir, value, min, max, flip, onChange, label }: { dir: 'v' | 'h'; value: number; min: number; max: number; flip?: boolean; onChange: (v: number) => void; label: string }) {
  const step = (d: number) => onChange(clamp(value + d, min, max));
  return <div className={`split ${dir}`} role="separator" tabIndex={0} aria-label={label} aria-orientation={dir === 'v' ? 'vertical' : 'horizontal'} aria-valuenow={Math.round(value)}
    onKeyDown={(e) => { const d = { ArrowLeft: -1, ArrowUp: -1, ArrowRight: 1, ArrowDown: 1 }[e.key]; if (d) { e.preventDefault(); e.stopPropagation(); step(d * 16 * (flip ? -1 : 1)); } }}
    onPointerDown={(e) => {
      const el = e.currentTarget, from = dir === 'v' ? e.clientX : e.clientY; el.setPointerCapture(e.pointerId); el.classList.add('drag');
      const go = (m: globalThis.PointerEvent) => onChange(clamp(value + ((dir === 'v' ? m.clientX : m.clientY) - from) * (flip ? -1 : 1), min, max));
      const up = () => { el.classList.remove('drag'); el.removeEventListener('pointermove', go); el.removeEventListener('pointerup', up); }; el.addEventListener('pointermove', go); el.addEventListener('pointerup', up);
    }} />;
}

export const openMenu = (e: { clientX: number; clientY: number; preventDefault(): void }, items: MenuItem[]): void => { e.preventDefault(); set({ menu: { x: e.clientX, y: e.clientY, items } }); };
export function Menu() {
  const menu = useStore((s) => s.menu), ref = useRef<HTMLDivElement>(null), [pos, setPos] = useState({ x: 0, y: 0 });
  useEffect(() => {
    if (!menu || !ref.current) return; const b = ref.current.getBoundingClientRect(); setPos({ x: Math.max(4, Math.min(menu.x, innerWidth - b.width - 6)), y: Math.max(4, Math.min(menu.y, innerHeight - b.height - 6)) }); ref.current.querySelector('button')?.focus();
    const close = (e: Event) => { if (!ref.current?.contains(e.target as Node)) set({ menu: null }); }; window.addEventListener('pointerdown', close, true); window.addEventListener('blur', close); return () => { window.removeEventListener('pointerdown', close, true); window.removeEventListener('blur', close); };
  }, [menu]);
  if (!menu) return null;
  const key = (e: React.KeyboardEvent) => {
    e.stopPropagation(); if (e.key === 'Escape') set({ menu: null }); const d = e.key === 'ArrowDown' ? 1 : e.key === 'ArrowUp' ? -1 : 0; if (!d) return; e.preventDefault();
    const b = [...ref.current!.querySelectorAll<HTMLButtonElement>('button:not(:disabled)')], i = b.indexOf(document.activeElement as HTMLButtonElement); b[(i + d + b.length) % b.length]?.focus();
  };
  return <div className="menu" role="menu" ref={ref} style={{ left: pos.x, top: pos.y }} onKeyDown={key}>{menu.items.map((m, i) => (m.sep ? <hr key={i} /> : <button key={i} role="menuitem" disabled={m.disabled} className={m.danger ? 'danger' : ''} onClick={() => { set({ menu: null }); m.run?.(); }}><span>{m.checked ? '✓ ' : ''}{m.label}</span><span>{m.key}</span></button>))}</div>;
}

export function Dialog({ title, children, footer, small, onClose }: { title: string; children: ReactNode; footer?: ReactNode; small?: boolean; onClose: () => void }) {
  const ref = useRef<HTMLDivElement>(null);
  useEffect(() => { const old = document.activeElement as HTMLElement | null; ref.current?.querySelector<HTMLElement>('input, select, button.primary, button')?.focus(); return () => old?.focus?.(); }, []);
  const key = (e: React.KeyboardEvent) => {
    e.stopPropagation(); if (e.key === 'Escape') onClose(); if (e.key !== 'Tab') return;
    const f = [...ref.current!.querySelectorAll<HTMLElement>('button:not(:disabled), input:not(:disabled), select, [tabindex="0"]')], first = f[0], last = f[f.length - 1]; if (e.shiftKey && document.activeElement === first) { e.preventDefault(); last.focus(); } else if (!e.shiftKey && document.activeElement === last) { e.preventDefault(); first.focus(); }
  };
  return <div className="veil" onPointerDown={(e) => { if (e.target === e.currentTarget) onClose(); }}><div className={`dialog ${small ? 'small' : ''}`} role="dialog" aria-modal="true" aria-label={title} ref={ref} onKeyDown={key}><header><h2 className="grow">{title}</h2><button className="icon quiet" aria-label="Close" onClick={onClose}><Icon n="x" /></button></header><div className="body">{children}</div>{footer && <footer>{footer}</footer>}</div></div>;
}

const PATHS: Record<string, string> = {
  play: 'M4 2.5v11l9-5.5z', pause: 'M4 3h3v10H4zM9 3h3v10H9z', stop: 'M3.5 3.5h9v9h-9z', start: 'M3 3h2v10H3zM13 3v10L6 8z', loop: 'M4 5h7V3l3.5 3L11 9V7H5v2H3V6zM12 11H5v2l-3.5-3L5 7v2h6V7h2v3z',
  undo: 'M6 3v3h4a3.5 3.5 0 0 1 0 8H6v-2h4a1.5 1.5 0 0 0 0-4H6v3L1.5 7z', redo: 'M10 3v3H6a3.5 3.5 0 0 0 0 8h4v-2H6a1.5 1.5 0 0 1 0-4h4v3l4.500-4z', x: 'M3.5 4.600 4.600 3.500 8 6.900l3.400-3.400 1.100 1.100L9.100 8l3.400 3.400-1.100 1.100L8 9.100l-3.400 3.400-1.100-1.100L6.900 8z',
  plus: 'M7 3h2v4h4v2H9v4H7V9H3V7h4z', split: 'M7.300 1h1.400v14H7.300zM1 5h4.500v6H1zM10.500 5H15v6h-4.500z', arrow: 'M4 2l8 6.500-3.800.4 2 4-1.700.8-2-4L4 12z', more: 'M3 7h2v2H3zM7 7h2v2H7zM11 7h2v2h-2z',
};
export const Icon = ({ n }: { n: string }) => <svg width="16" height="16" viewBox="0 0 16 16" fill="currentColor" aria-hidden="true"><path d={PATHS[n]} /></svg>;
