import { useEffect, useState } from 'react';
import * as A from '../actions';
import { cancelJob } from '../api';
import { seek, togglePlay } from '../audio';
import { isDirty, redo, S, set, undo, useStore } from '../store';
import { Icon, Menu, openMenu, Splitter } from './controls';
import { Dialogs } from './Dialogs';
import { Inspector } from './Inspector';
import { MediaPanel } from './MediaPanel';
import { Mixer, Transport } from './Mixer';
import { Spectrogram } from './Spectrogram';
import { Timeline } from './Timeline';

const load = () => { try { return { left: 240, right: 372, spec: 232, bottom: 236, ...JSON.parse(localStorage.getItem('layout') ?? '{}') } as Record<'left' | 'right' | 'spec' | 'bottom', number>; } catch { return { left: 240, right: 372, spec: 232, bottom: 236 }; } };

export const KEYS: [string, string, (() => void)?][] = [
  ['Space', 'Play or pause', togglePlay], ['Home', 'Go to start', () => seek(0)], ['S', 'Split at playhead', () => A.splitAt()], ['Del', 'Delete selected clips, or audio in the selection', A.deleteSelection], ['Ctrl+D', 'Duplicate clips', A.duplicateClips],
  ['L', 'Loop the selection on or off', A.loopRange], ['M', 'Add transition marker', () => A.addMarker()], ['B', 'Add beat marker (tap along)', () => A.addMarker('beat')], ['A', 'Switch between original and processed', () => set((s) => ({ original: !s.original }))],
  ['V', 'Select tool', () => set({ tool: 'select' })], ['C', 'Split tool', () => set({ tool: 'split' })], ['N', 'Snapping on or off', () => set((s) => ({ snap: !s.snap }))], ['+', 'Zoom in', () => A.zoom(0.6)], ['-', 'Zoom out', () => A.zoom(1 / 0.6)], ['Z', 'Zoom to selection', A.zoomToRange], ['Shift+Z', 'Show the whole project', A.fitView],
  ['Ctrl+Z', 'Undo', undo], ['Ctrl+Shift+Z', 'Redo', redo], ['Ctrl+Y', 'Redo', redo], ['Ctrl+I', 'Import', async () => A.importFiles(await window.theka.dialog('media'))], ['Ctrl+T', 'Add track', A.addTrack], ['Ctrl+N', 'New project', A.newDocument], ['Ctrl+O', 'Open project', () => A.openProject()], ['Ctrl+S', 'Save', () => A.saveProject()], ['Ctrl+Shift+S', 'Save as', () => A.saveProject(true)], ['Ctrl+E', 'Export', () => set({ dialog: 'export', dialogArg: null })], ['Ctrl+A', 'Select all clips', () => set((s) => ({ selClips: s.project.tracks.flatMap((t) => t.clips.map((c) => c.id)) }))], ['Esc', 'Clear selection', () => set({ selClips: [], range: null, spectral: null })], ['?', 'Keyboard shortcuts', () => set({ dialog: 'shortcuts' })],
];
export const MOUSE: [string, string][] = [['Wheel', 'Scroll tracks'], ['Shift+wheel', 'Scroll in time'], ['Ctrl+wheel', 'Zoom at the pointer'], ['Alt+wheel', 'Track height'], ['Alt+drag clip', 'Copy the clip'], ['Shift+drag a control', 'Fine adjustment'], ['Double-click a control', 'Reset to default'], ['Middle drag', 'Pan the timeline'], ['Wheel on spectrogram', 'Zoom frequency'], ['Drag on spectrogram', 'Select a region']];

function onKey(e: KeyboardEvent): void {
  const el = e.target as HTMLElement; if (S().dialog || S().menu || el.closest('input, select, textarea')) return;
  const k = e.key === ' ' ? 'Space' : e.key === 'Delete' || e.key === 'Backspace' ? 'Del' : e.key === 'Escape' ? 'Esc' : e.key === '=' ? '+' : e.key.length === 1 ? e.key.toUpperCase() : e.key;
  const plain = k === '?' || k === '+', name = `${e.ctrlKey ? 'Ctrl+' : ''}${e.shiftKey && !plain ? 'Shift+' : ''}${k}`; if (e.altKey) return;
  const hit = KEYS.find((x) => x[0] === name); if (!hit) return;
  e.preventDefault(); if (e.repeat && !['+', '-', 'Ctrl+Z', 'Ctrl+Y'].includes(name)) return; hit[2]!();
}

export function App() {
  const s = useStore(), [size, setSize] = useState(load), dirty = isDirty(s);
  useEffect(() => { window.addEventListener('keydown', onKey); const stop = (e: DragEvent) => e.preventDefault(); window.addEventListener('dragover', stop); window.addEventListener('drop', stop); return () => { window.removeEventListener('keydown', onKey); window.removeEventListener('dragover', stop); window.removeEventListener('drop', stop); }; }, []);
  useEffect(() => { try { localStorage.setItem('layout', JSON.stringify(size)); } catch { /* not essential */ } }, [size]);
  useEffect(() => { window.theka.setTitle(`${dirty ? '• ' : ''}${s.project.name} – Theka`); }, [dirty, s.project.name]);
  const put = (k: keyof typeof size) => (v: number) => setSize((o) => ({ ...o, [k]: v }));
  const file = async (e: React.MouseEvent) => {
    const at = { clientX: e.currentTarget.getBoundingClientRect().left, clientY: e.currentTarget.getBoundingClientRect().bottom + 2, preventDefault() {} }, recent = await A.recentProjects().catch(() => []);
    openMenu(at, [{ label: 'New project', key: 'Ctrl+N', run: A.newDocument }, { label: 'Open project…', key: 'Ctrl+O', run: () => A.openProject() }, ...(recent.length ? [{ label: '', sep: true }, ...recent.slice(0, 6).map((r) => ({ label: r.name, run: () => void A.openProject(r.path) }))] : []), { label: '', sep: true }, { label: 'Save', key: 'Ctrl+S', run: () => void A.saveProject() }, { label: 'Save as…', key: 'Ctrl+Shift+S', run: () => void A.saveProject(true) }, { label: 'Copy media next to project', disabled: !Object.keys(s.project.media).length, run: () => void A.collectMedia() }, { label: '', sep: true }, { label: 'Import audio or video…', key: 'Ctrl+I', run: async () => A.importFiles(await window.theka.dialog('media')) }, { label: 'Export…', key: 'Ctrl+E', run: () => set({ dialog: 'export', dialogArg: null }) }, { label: '', sep: true }, { label: 'Keyboard shortcuts', key: '?', run: () => set({ dialog: 'shortcuts' }) }]);
  };
  const running = Object.values(s.jobs).filter((j) => j.state === 'running' || j.state === 'queued'), sel = s.selClips.length > 0;
  return (
    <div className="app">
      <div className="toolbar">
        <button onClick={file}>File</button><span className="name clip-text" title={s.path ?? 'Not saved yet'}>{s.project.name}{dirty ? ' •' : ''}</span><span className="gap" />
        <button className="icon quiet" aria-label="Undo" title="Undo (Ctrl+Z)" disabled={!s.past.length} onClick={undo}><Icon n="undo" /></button><button className="icon quiet" aria-label="Redo" title="Redo (Ctrl+Y)" disabled={!s.future.length} onClick={redo}><Icon n="redo" /></button><span className="gap" />
        <button className={`icon ${s.tool === 'select' ? 'on' : 'quiet'}`} aria-label="Select tool" aria-pressed={s.tool === 'select'} title="Select tool (V)" onClick={() => set({ tool: 'select' })}><Icon n="arrow" /></button><button className={`icon ${s.tool === 'split' ? 'on' : 'quiet'}`} aria-label="Split tool" aria-pressed={s.tool === 'split'} title="Split tool (C)" onClick={() => set({ tool: 'split' })}><Icon n="split" /></button><button className={`quiet ${s.snap ? 'on' : ''}`} aria-pressed={s.snap} title="Snap to markers, clip edges and beats (N)" onClick={() => set({ snap: !s.snap })}>Snap</button><button className={`quiet ${s.follow ? 'on' : ''}`} aria-pressed={s.follow} title="Keep the playhead in view" onClick={() => set({ follow: !s.follow })}>Follow</button><span className="gap" />
        <button className="quiet" disabled={!sel} onClick={() => A.splitAt()}>Split</button><button className="quiet" disabled={!sel} onClick={A.duplicateClips}>Duplicate</button><button className="quiet" disabled={!sel || !s.range} onClick={A.cropToRange}>Crop</button><button className="quiet" disabled={s.selClips.length !== 1} onClick={() => set({ dialog: 'align', dialogArg: s.selClips[0] })}>Align…</button><button className="quiet" disabled={s.selClips.length !== 1} onClick={() => void A.detectBeats(s.selClips[0])}>Find beats</button>
        <span className="grow" /><button className="quiet" title="Show everything (Shift+Z)" onClick={A.fitView}>Fit</button><button className="icon quiet" aria-label="Zoom out" onClick={() => A.zoom(1 / 0.6)}>−</button><button className="icon quiet" aria-label="Zoom in" onClick={() => A.zoom(0.6)}><Icon n="plus" /></button><span className="gap" /><button className="primary" disabled={!Object.keys(s.project.media).length} onClick={() => set({ dialog: 'export', dialogArg: null })}>Export</button>
      </div>
      <div className="main">
        <div className="side" style={{ width: size.left }}><MediaPanel /></div><Splitter dir="v" label="Media panel width" value={size.left} min={160} max={480} onChange={put('left')} />
        <div className="center"><Timeline /><Splitter dir="h" label="Spectrogram height" value={size.spec} min={0} max={620} flip onChange={put('spec')} /><Spectrogram height={size.spec} /></div>
        <Splitter dir="v" label="Inspector width" value={size.right} min={300} max={620} flip onChange={put('right')} /><div className="side" style={{ width: size.right }}><Inspector /></div>
      </div>
      <div className="bottom" style={{ height: size.bottom }}><Splitter dir="h" label="Mixer height" value={size.bottom} min={43} max={520} flip onChange={put('bottom')} /><Transport /><Mixer /></div>
      <div className="status">
        {running.map((j) => <div className="job" key={j.id}><span className="clip-text">{j.message || j.label}{j.message ? `: ${j.label.replace(/^(Separate|Render) /, '')}` : ''}</span><div className="bar" role="progressbar" aria-valuenow={Math.round(j.progress * 100)}><i style={{ width: `${j.progress * 100}%` }} /></div><button className="icon quiet" style={{ width: 16, height: 16, minHeight: 0 }} aria-label={`Cancel ${j.label}`} title="Cancel" onClick={() => cancelJob(j.id)}><Icon n="x" /></button></div>)}
        {!running.length && <span>{s.service.ok ? 'Ready' : (s.service.error ?? 'Starting the processing service…')}</span>}<span className="grow" />{s.savedAt && <span>{dirty ? 'Recovery copy' : 'Saved'} {new Date(s.savedAt).toLocaleTimeString([], { hour: '2-digit', minute: '2-digit' })}</span>}
      </div>
      <Menu /><Dialogs /><div className="toasts" role="status">{s.toasts.map((t) => <div key={t.id} className={`toast ${t.kind}`}><span>{t.text}</span>{t.action && <button onClick={() => { t.action!.run(); set((x) => ({ toasts: x.toasts.filter((q) => q.id !== t.id) })); }}>{t.action.label}</button>}</div>)}</div>
    </div>
  );
}
