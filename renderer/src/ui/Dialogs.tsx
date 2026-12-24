import { useEffect, useMemo, useState } from 'react';
import { defaultExportSettings, type ExportSettings } from '../../../shared/model';
import * as A from '../actions';
import { cancelJob, del, get, post, type SeparationInfo } from '../api';
import { edit, fail, findClip, formatTime, set, toast, useStore } from '../store';
import { KEYS, MOUSE } from './App';
import { Dialog, Num, Param } from './controls';

const close = () => set({ dialog: null, dialogArg: null });
const FORMATS: [ExportSettings['format'], string][] = [['wav', 'WAV'], ['flac', 'FLAC'], ['mp3', 'MP3'], ['aac', 'AAC (M4A)'], ['opus', 'Opus'], ['mp4', 'Video (MP4)']];
// Mirrors what the encoders accept; the service checks again before encoding.
const RATES: Record<ExportSettings['format'], number[]> = { wav: [44100, 48000, 88200, 96000, 192000], flac: [44100, 48000, 88200, 96000, 192000], mp3: [44100, 48000], aac: [44100, 48000, 88200, 96000], opus: [48000], mp4: [44100, 48000] };
const isLossy = (f: ExportSettings['format']) => f !== 'wav' && f !== 'flac';
const MP3_VBR = [245, 225, 190, 175, 165, 130, 115, 100, 85, 65];
const TAGS: [string, string][] = [['title', 'Title'], ['artist', 'Artist'], ['album', 'Album'], ['composer', 'Composer'], ['genre', 'Genre'], ['date', 'Year'], ['comment', 'Comment']];
type Built = { id: string; name: string; data: Partial<ExportSettings> };
const BUILTIN: Built[] = [
  { id: 'x1', name: 'Master file, WAV 24-bit', data: { format: 'wav', bitDepth: 24, dither: true, normalize: false } },
  { id: 'x2', name: 'YouTube video, -14 LUFS', data: { format: 'mp4', sampleRate: 48000, mode: 'cbr', bitrate: 320, normalize: true, targetLufs: -14, ceilingDb: -1 } },
  { id: 'x3', name: 'Streaming upload, FLAC -14 LUFS', data: { format: 'flac', bitDepth: 24, normalize: true, targetLufs: -14, ceilingDb: -1 } },
  { id: 'x4', name: 'Share as MP3 320', data: { format: 'mp3', sampleRate: 44100, mode: 'cbr', bitrate: 320, normalize: false } },
  { id: 'x5', name: 'Small file, Opus 128', data: { format: 'opus', sampleRate: 48000, mode: 'vbr', bitrate: 128, normalize: false } },
];

/** Bytes, or null when the encoder decides and no honest figure exists. */
function estimate(s: ExportSettings, seconds: number): number | null {
  if (s.format === 'wav') return seconds * s.sampleRate * s.channels * (s.bitDepth / 8); if (s.format === 'flac') return seconds * s.sampleRate * s.channels * (s.bitDepth / 8) * 0.62;
  if (s.mode === 'vbr' && s.format !== 'opus') return s.format === 'mp3' ? (seconds * MP3_VBR[Math.round(s.quality)] * 1000) / 8 * (s.channels === 1 ? 0.6 : 1) : null;
  return (seconds * s.bitrate * 1000) / 8;
}
const size = (b: number) => (b >= 1e9 ? `${(b / 1e9).toFixed(2)} GB` : b >= 1e6 ? `${(b / 1e6).toFixed(1)} MB` : `${Math.max(1, Math.round(b / 1e3))} KB`);

function Export({ arg }: { arg: string | null }) {
  const p = useStore((s) => s.project), range = useStore((s) => s.range), jobs = useStore((s) => s.jobs), fileMedia = arg && !arg.startsWith('track:') ? p.media[arg] : null;
  const [s, setS] = useState<ExportSettings>(() => ({ ...defaultExportSettings(), ...p.exportSettings, metadata: { ...p.exportSettings.metadata } })), [kind, setKind] = useState<'mix' | 'range' | 'tracks' | 'media'>(fileMedia ? 'media' : arg ? 'tracks' : 'mix'), [ids, setIds] = useState<string[]>(arg?.startsWith('track:') ? [arg.slice(6)] : p.tracks.map((t) => t.id)), [video, setVideo] = useState('1920x1080');
  const [mine, setMine] = useState<Built[]>([]), [preset, setPreset] = useState(''), [saveAs, setSaveAs] = useState<string | null>(null), [busy, setBusy] = useState(false), [done, setDone] = useState<A.Exported[] | null>(null), [error, setError] = useState<string | null>(null);
  const reload = () => get<Built[]>('/presets/export').then(setMine).catch(() => {}); useEffect(() => { void reload(); }, []);
  const family = fileMedia ? Object.values(p.media).filter((m) => m.id === fileMedia.id || m.stem?.parentId === (fileMedia.stem?.parentId ?? fileMedia.id)) : [], [files, setFiles] = useState<string[]>(fileMedia ? [fileMedia.id] : []);
  const up = (x: Partial<ExportSettings>) => { setPreset(''); setDone(null); setS((o) => fix({ ...o, ...x })); };
  const fix = (n: ExportSettings): ExportSettings => { if (!RATES[n.format].includes(n.sampleRate)) n.sampleRate = RATES[n.format].includes(p.sampleRate) ? p.sampleRate : 48000; if (n.format === 'flac' && n.bitDepth === 32) n.bitDepth = 24; const top = n.format === 'mp3' ? 320 : 256 * n.channels; if (isLossy(n.format)) n.bitrate = Math.min(top, Math.max(32, n.bitrate)); return n; };
  const scope: A.ExportScope = kind === 'tracks' ? { kind, ids } : kind === 'media' ? { kind, ids: files } : { kind }, r = A.exportRange(scope, s.tail), seconds = kind === 'media' ? files.reduce((a, id) => a + p.media[id].source.frames, 0) / p.sampleRate : ((r.end - r.start) / p.sampleRate) * (kind === 'tracks' ? ids.length : 1), est = estimate(s, seconds);
  const lossySources = isLossy(s.format) && (kind === 'media' ? files.map((f) => p.media[f]) : Object.values(p.media)).some((m) => m.info.bitRate && !/pcm|flac|alac/.test(m.info.codec)), nothing = seconds <= 0 || (kind === 'tracks' && !ids.length) || (kind === 'media' && !files.length), needCover = s.format === 'mp4' && !s.coverPath;
  const active = Object.values(jobs).find((j) => (j.kind === 'render' || j.kind === 'encode') && (j.state === 'running' || j.state === 'queued'));
  const choose = (id: string) => { const q = [...BUILTIN, ...mine].find((x) => x.id === id); if (q) { setDone(null); setS((o) => fix({ ...o, ...q.data })); } setPreset(id); };
  const run = async () => {
    setBusy(true); setError(null); setDone(null);
    try { edit((d) => { d.exportSettings = s; }, 'export'); const out = await A.runExport(scope, s, video); if (out.length) setDone(out); } catch (e) { if ((e as Error).message !== 'Cancelled') setError((e as Error).message); } finally { setBusy(false); }
  };
  const savePreset = async () => { const { metadata: _, coverPath: __, ...data } = s; try { await post('/presets', { kind: 'export', name: saveAs!.trim(), data }); setSaveAs(null); await reload(); toast('Saved export preset'); } catch (e) { fail(e); } };
  const toggle = (list: string[], id: string) => (list.includes(id) ? list.filter((x) => x !== id) : [...list, id]), rates = isLossy(s.format) && s.format !== 'mp3' ? [64, 96, 128, 160, 192, 256, 320, 384, 512].filter((b) => b <= 256 * s.channels) : [96, 128, 160, 192, 224, 256, 320];
  return (
    <Dialog title="Export" onClose={() => { if (!busy) close(); }} footer={<><div className="grow dim">{active ? <div className="row"><span className="clip-text">{active.message || active.label}</span><div className="bar grow"><i style={{ width: `${active.progress * 100}%` }} /></div><span>{Math.round(active.progress * 100)}%</span></div> : <span>{formatTime(seconds * p.sampleRate, p.sampleRate, 0)} of audio, {est === null ? 'size depends on the music' : `${s.format === 'wav' ? '' : 'about '}${size(est)}`}{s.format === 'mp4' ? ' plus the picture' : ''}</span>}</div>{busy ? <button disabled={!active} onClick={() => { if (active) cancelJob(active.id); }}>Cancel export</button> : <button onClick={close}>Close</button>}<button className="primary" disabled={busy || nothing || needCover} onClick={() => void run()}>{busy ? 'Exporting…' : 'Export…'}</button></>}>
      <div className="row"><span className="dim">Preset</span><select aria-label="Export preset" className="grow" value={preset} onChange={(e) => choose(e.target.value)}><option value="">Custom settings</option>{BUILTIN.map((b) => <option key={b.id} value={b.id}>{b.name}</option>)}{mine.length > 0 && <optgroup label="Saved">{mine.map((b) => <option key={b.id} value={b.id}>{b.name}</option>)}</optgroup>}</select>{mine.some((m) => m.id === preset) && <button onClick={() => void del(`/presets/${preset}`).then(() => { setPreset(''); void reload(); }, fail)}>Delete preset</button>}{saveAs === null ? <button onClick={() => setSaveAs('My export')}>Save as preset…</button> : <><input type="text" aria-label="Preset name" value={saveAs} onChange={(e) => setSaveAs(e.target.value)} /><button disabled={!saveAs.trim()} onClick={() => void savePreset()}>Save</button></>}</div>
      <div className="cols"><div className="stack">
        <h3>What to export</h3>
        {fileMedia ? <>{family.map((m) => <label className="check" key={m.id}><input type="checkbox" checked={files.includes(m.id)} onChange={() => setFiles(toggle(files, m.id))} />{m.name}</label>)}<p className="dim">Files are exported on their own, without track effects.</p></> : <>
          <div className="seg">{([['mix', 'Full mix'], ['range', 'Time selection'], ['tracks', 'Separate tracks']] as const).map(([k, l]) => <button key={k} className={kind === k ? 'on' : ''} aria-pressed={kind === k} disabled={k === 'range' && !range} title={k === 'range' && !range ? 'Drag across the ruler to select a time range first' : undefined} onClick={() => { setKind(k); setDone(null); }}>{l}</button>)}</div>
          {kind === 'tracks' && p.tracks.map((t) => <label className="check" key={t.id}><input type="checkbox" checked={ids.includes(t.id)} onChange={() => setIds(toggle(ids, t.id))} />{t.name}</label>)}{kind === 'tracks' && <p className="dim">Each file has the track's own effects, volume and pan, but not the master chain.</p>}
          {kind !== 'range' && <div className="field"><span>Reverb tail</span><Num label="Reverb tail" value={s.tail} min={0} max={30} unit="s" onChange={(v) => up({ tail: v })} /></div>}</>}
        <h3 style={{ marginTop: 8 }}>Format</h3>
        <label className="field"><span>File type</span><select value={s.format} onChange={(e) => up({ format: e.target.value as ExportSettings['format'] })}>{FORMATS.map(([v, l]) => <option key={v} value={v}>{l}</option>)}</select></label>
        <label className="field"><span>Sample rate</span><select value={s.sampleRate} onChange={(e) => up({ sampleRate: Number(e.target.value) })}>{RATES[s.format].map((v) => <option key={v} value={v}>{v / 1000} kHz{v === p.sampleRate ? ' (project)' : ''}</option>)}</select></label>
        <label className="field"><span>Channels</span><select value={s.channels} onChange={(e) => up({ channels: Number(e.target.value) as 1 | 2 })}><option value={2}>Stereo</option><option value={1}>Mono</option></select></label>
        {!isLossy(s.format) ? <><label className="field"><span>Bit depth</span><select value={s.bitDepth} onChange={(e) => up({ bitDepth: Number(e.target.value) as ExportSettings['bitDepth'] })}><option value={16}>16-bit</option><option value={24}>24-bit</option>{s.format === 'wav' && <option value={32}>32-bit float</option>}</select></label>{s.bitDepth !== 32 && <label className="check"><input type="checkbox" checked={s.dither} onChange={(e) => up({ dither: e.target.checked })} />Dither to {s.bitDepth}-bit</label>}</> : <>
          <label className="field"><span>Rate control</span><select value={s.mode} onChange={(e) => up({ mode: e.target.value as ExportSettings['mode'] })}><option value="cbr">Constant bitrate</option><option value="vbr">Variable bitrate</option></select></label>
          {s.mode === 'cbr' || s.format === 'opus' ? <label className="field"><span>Bitrate</span><select value={s.bitrate} onChange={(e) => up({ bitrate: Number(e.target.value) })}>{[...new Set([...rates, s.bitrate])].sort((a, b) => a - b).map((b) => <option key={b} value={b}>{b} kbps</option>)}</select></label> : <label className="field"><span>Quality</span><select value={s.quality} onChange={(e) => up({ quality: Number(e.target.value) })}>{MP3_VBR.map((_, i) => <option key={i} value={i}>{i}{i === 0 ? ' (best)' : i === 9 ? ' (smallest)' : ''}</option>)}</select></label>}</>}
        {s.format === 'mp4' && <label className="field"><span>Video size</span><select value={video} onChange={(e) => setVideo(e.target.value)}><option value="1920x1080">1920 × 1080</option><option value="3840x2160">3840 × 2160</option><option value="1080x1080">1080 × 1080, square</option><option value="1080x1920">1080 × 1920, vertical</option></select></label>}
        {lossySources && <p className="dim">Some recordings are already compressed. They were decoded once and will be encoded once more here. Use WAV or FLAC to avoid another loss.</p>}
      </div><div className="stack">
        <h3>Loudness</h3><label className="check"><input type="checkbox" checked={s.normalize} onChange={(e) => up({ normalize: e.target.checked })} />Set integrated loudness</label>
        {s.normalize && <><div className="field"><span>Target</span><Num label="Loudness target" value={s.targetLufs} min={-40} max={-6} unit="LUFS" onChange={(v) => up({ targetLufs: v })} /></div><div className="field"><span>Peak ceiling</span><Num label="Peak ceiling" value={s.ceilingDb} min={-9} max={0} unit="dBTP" onChange={(v) => up({ ceilingDb: v })} /></div></>}
        <h3 style={{ marginTop: 8 }}>Tags and artwork</h3>{TAGS.map(([k, l]) => <label className="field" key={k}><span>{l}</span><input type="text" value={s.metadata[k] ?? ''} placeholder={k === 'title' ? p.name : ''} onChange={(e) => up({ metadata: { ...s.metadata, [k]: e.target.value } })} /></label>)}
        <div className="row" style={{ alignItems: 'end' }}>{s.coverPath ? <img className="cover" src={`/image?path=${encodeURIComponent(s.coverPath)}`} alt="Cover" /> : <div className="cover">No cover</div>}<button onClick={async () => { const [c] = await window.theka.dialog('image'); if (c) up({ coverPath: c }); }}>Choose cover…</button>{s.coverPath && <button className="quiet" onClick={() => up({ coverPath: null })}>Remove</button>}</div>
        {needCover && <p className="dim">A video needs a cover image.</p>}{s.format === 'wav' && s.coverPath && <p className="dim">WAV files cannot hold artwork, so it is left out.</p>}
      </div></div>
      {error && <p style={{ color: 'var(--red)' }}>{error}</p>}
      {done?.map((d) => <div className="option" key={d.path} style={{ gridTemplateColumns: '1fr auto' }}><span className="clip-text" title={d.path}>{d.path}</span><button onClick={() => window.theka.reveal(d.path)}>Show in folder</button><small style={{ gridColumn: 1 }}>{[size(d.bytes), d.codec.toUpperCase(), `${d.sampleRate / 1000} kHz`, d.bitDepth ? `${d.bitDepth}-bit` : d.bitRate ? `${Math.round(d.bitRate / 1000)} kbps` : '', d.lufs !== null && Number.isFinite(d.lufs) ? `${d.lufs.toFixed(1)} LUFS` : '', d.truePeak !== null && Number.isFinite(d.truePeak) ? `peak ${d.truePeak.toFixed(1)} dBTP` : ''].filter(Boolean).join(', ')}{d.clipped > 0 && <span style={{ color: 'var(--red)' }}>. {d.clipped} samples clipped; lower the master or set a loudness target.</span>}</small></div>)}
    </Dialog>
  );
}

function Separate({ arg }: { arg: string }) {
  const m = useStore((s) => s.project.media[arg]), used = useStore((s) => s.project.tracks.some((t) => t.clips.some((c) => c.mediaId === arg))), [info, setInfo] = useState<SeparationInfo | null>(null), [error, setError] = useState<string | null>(null);
  const [model, setModel] = useState('htdemucs_ft'), [device, setDevice] = useState<'auto' | 'cuda' | 'cpu'>('auto'), [shifts, setShifts] = useState(1), [drumsDb, setDrums] = useState(-12), [place, setPlace] = useState(true);
  useEffect(() => { get<SeparationInfo>('/separation').then(setInfo, (e: Error) => setError(e.message)); }, []); if (!m) return null; const ok = info?.available;
  return <Dialog title={`Separate ${m.name}`} onClose={close} footer={<><button onClick={close}>Cancel</button><button className="primary" disabled={!ok} onClick={() => { close(); void A.separateMedia({ mediaId: arg, model, device, shifts, drumsDb, place }); }}>Separate</button></>}>
    {error && <p style={{ color: 'var(--red)' }}>{error}</p>}{!info && !error && <p className="dim">Checking the GPU and models…</p>}{info && !ok && <p style={{ color: 'var(--red)' }}>PyTorch and Demucs are not installed. Run “npm run setup” in the project folder.</p>}
    {ok && <><div className="stack">{Object.entries(info.models).map(([id, x]) => <label key={id} className={`option ${model === id ? 'on' : ''}`}><input type="radio" name="model" checked={model === id} onChange={() => setModel(id)} /><span>{x.label}: {x.stems.join(', ')}</span><small>{x.note}</small></label>)}</div>
      <div className="stack"><label className="field"><span>Run on</span><select value={device} onChange={(e) => setDevice(e.target.value as typeof device)}><option value="auto">{info.gpu ? `Graphics card, ${info.gpu.name}` : 'Processor (no CUDA graphics card found)'}</option>{info.gpu && <option value="cpu">Processor</option>}</select></label>
        <label className="field"><span>Passes</span><select value={shifts} onChange={(e) => setShifts(Number(e.target.value))}><option value={1}>1, fastest</option><option value={2}>2 averaged, takes twice as long</option><option value={4}>4 averaged, takes four times as long</option></select></label>
        <label className="check"><input type="checkbox" checked={place} onChange={(e) => setPlace(e.target.checked)} />{used ? 'Put stems on new tracks in place of the song' : 'Put stems on new tracks'}</label>
        {place && <Param label="Drums level" value={drumsDb} min={-60} max={0} def={-12} step={0.5} unit="dB" onChange={setDrums} />}<p className="dim">Lower drums leave room for your tabla. The drums stem holds all percussion the model hears, so some of it may stay in “other”. You can change every level later.</p></div></>}
  </Dialog>;
}

function Align({ arg }: { arg: string }) {
  const p = useStore((s) => s.project), me = findClip(p, arg), others = useMemo(() => p.tracks.flatMap((t) => t.clips.filter((c) => c.id !== arg).map((c) => ({ id: c.id, label: t.name === c.name ? c.name : `${c.name} (${t.name})` }))), [p, arg]), [ref, setRef] = useState(others[0]?.id ?? '');
  return <Dialog small title={`Align ${me?.clip.name ?? 'clip'}`} onClose={close} footer={<><button onClick={close}>Cancel</button><button className="primary" disabled={!ref} onClick={() => { close(); void A.alignClip(arg, ref); }}>Align</button></>}>
    {others.length ? <label className="field"><span>Match to</span><select value={ref} onChange={(e) => setRef(e.target.value)}>{others.map((o) => <option key={o.id} value={o.id}>{o.label}</option>)}</select></label> : <p>Put the song on the timeline first, then align your tabla take to it.</p>}
    <p className="dim">Works best when the song can be heard in the take, for example from a speaker or a camera microphone. Otherwise the two are matched by rhythm, which can land a beat early or late.</p></Dialog>;
}

function Recover() {
  const [list, setList] = useState<{ project_id: string; name: string; saved: number; project_path: string | null }[]>([]), load = () => get<typeof list>('/autosave').then((l) => { setList(l); if (!l.length) close(); }, fail); useEffect(() => { void load(); }, []);
  return <Dialog small title="Recover unsaved work" onClose={close} footer={<button onClick={close}>Decide later</button>}><p>Theka closed before these projects were saved.</p>{list.map((a) => <div className="row" key={a.project_id}><div className="grow clip-text"><div>{a.name}</div><span className="dim">{new Date(a.saved * 1000).toLocaleString()}</span></div><button onClick={() => void del(`/autosave/${a.project_id}`).then(load, fail)}>Discard</button><button className="primary" onClick={() => void A.recover(a.project_id)}>Recover</button></div>)}</Dialog>;
}

export function Dialogs() {
  const d = useStore((s) => s.dialog), arg = useStore((s) => s.dialogArg), name = useStore((s) => s.project.name);
  if (d === 'export') return <Export key={arg} arg={arg} />; if (d === 'separate' && arg) return <Separate arg={arg} />; if (d === 'align' && arg) return <Align arg={arg} />; if (d === 'recover') return <Recover />;
  if (d === 'shortcuts') return <Dialog title="Keyboard and mouse" onClose={close}><div className="cols">{[KEYS.map(([k, l]) => [k, l]), MOUSE].map((list, i) => <div className="keys" key={i} style={{ alignContent: 'start' }}>{list.map(([k, l]) => <div key={k + l} style={{ display: 'contents' }}><kbd>{k}</kbd><span>{l}</span></div>)}</div>)}</div></Dialog>;
  if (d === 'confirmClose') return <Dialog small title={`Save changes to ${name}?`} onClose={() => void A.answerDiscard('cancel')} footer={<><button onClick={() => void A.answerDiscard('discard')}>Don't save</button><span className="grow" /><button onClick={() => void A.answerDiscard('cancel')}>Cancel</button><button className="primary" onClick={() => void A.answerDiscard('save')}>Save</button></>}><p>Your changes will be lost if you don't save them.</p></Dialog>;
  return null;
}
