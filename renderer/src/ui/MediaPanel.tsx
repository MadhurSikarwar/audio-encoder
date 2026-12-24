import { useState } from 'react';
import type { MediaAsset } from '../../../shared/model';
import * as A from '../actions';
import { previewMedia, stop } from '../audio';
import { fail, formatTime, set, useStore } from '../store';
import { Icon, openMenu } from './controls';

const CODEC: Record<string, string> = { pcm_s16le: 'WAV', pcm_s24le: 'WAV', pcm_f32le: 'WAV', pcm_s32le: 'WAV' };

export function MediaPanel() {
  const media = useStore((s) => s.project.media), sr = useStore((s) => s.project.sampleRate), preview = useStore((s) => s.preview), [sel, setSel] = useState<string | null>(null), [over, setOver] = useState(false);
  const all = Object.values(media), roots = all.filter((m) => !m.stem || !media[m.stem.parentId]);
  const menu = (e: React.MouseEvent, m: MediaAsset) => { setSel(m.id); openMenu(e, [
    { label: 'Add to timeline at playhead', run: () => A.placeMedia(m.id) }, { label: 'Separate into stems…', disabled: m.kind === 'stem', run: () => set({ dialog: 'separate', dialogArg: m.id }) }, { label: 'Export this file…', run: () => set({ dialog: 'export', dialogArg: m.id }) },
    { label: 'Save original audio without re-encoding…', disabled: m.kind === 'stem', run: () => void A.extractOriginal(m) }, { label: 'Show original in folder', run: () => window.theka.reveal(m.originalPath) }, { label: '', sep: true }, { label: 'Remove from project', danger: true, run: () => A.removeMedia(m.id) },
  ]); };
  const row = (m: MediaAsset) => {
    const i = m.info, bits = m.kind === 'stem' ? '' : i.bitDepth ? `, ${i.bitDepth}-bit` : i.bitRate ? `, ${Math.round(i.bitRate / 1000)} kbps` : '', meta = m.kind === 'stem' ? `Stem, ${formatTime(m.source.frames, sr, 0)}` : `${m.kind === 'video' ? 'Video, ' : ''}${CODEC[i.codec] ?? i.codec.toUpperCase()}, ${i.sampleRate / 1000} kHz${bits}, ${i.channels === 1 ? 'mono' : i.channels === 2 ? 'stereo' : `${i.channels} ch`}`;
    return <div key={m.id} className={`media ${m.stem ? 'stem' : ''} ${sel === m.id ? 'sel' : ''}`} draggable tabIndex={0} title={m.originalPath} onDragStart={(e) => { e.dataTransfer.setData('theka/media', m.id); e.dataTransfer.effectAllowed = 'copy'; }} onClick={() => setSel(m.id)} onDoubleClick={() => A.placeMedia(m.id)} onContextMenu={(e) => menu(e, m)} onKeyDown={(e) => { if (e.key === 'Enter' && e.target === e.currentTarget) A.placeMedia(m.id); }}>
      <button className={`icon ${preview === m.id ? 'on' : 'quiet'}`} aria-label={preview === m.id ? `Stop ${m.name}` : `Listen to ${m.name}`} onClick={(e) => { e.stopPropagation(); if (preview === m.id) stop(); else previewMedia(m).catch(fail); }}><Icon n={preview === m.id ? 'stop' : 'play'} /></button>
      <div className="name clip-text">{m.stem ? m.stem.name[0].toUpperCase() + m.stem.name.slice(1) : m.name}</div><span className="dim">{m.stem ? '' : formatTime(m.source.frames, sr, 0)}</span><div className="meta clip-text">{meta}</div></div>;
  };
  return <>
    <div className="panel-head"><h2 className="grow">Media</h2><button onClick={async () => A.importFiles(await window.theka.dialog('media'))}>Import</button></div>
    <div className={`scroll ${over ? 'dropping' : ''}`} onDragOver={(e) => { if (e.dataTransfer.types.includes('Files')) { e.preventDefault(); setOver(true); } }} onDragLeave={() => setOver(false)} onDrop={(e) => { e.preventDefault(); setOver(false); void A.importFiles([...e.dataTransfer.files].map((f) => window.theka.pathFor(f))); }}>
      {roots.map((m) => <div key={m.id}>{row(m)}{all.filter((s) => s.stem?.parentId === m.id).map(row)}</div>)}
      {!all.length && <div className="empty">Songs, takes and separated stems appear here. Double-click one to put it on the timeline.</div>}
    </div>
  </>;
}
