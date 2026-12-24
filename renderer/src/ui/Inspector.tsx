import { useEffect, useRef, useState } from 'react';
import { builtinChains, EFFECT_ORDER, EFFECTS, type ChainPreset } from '../../../shared/effects';
import type { Clip, Effect, FadeCurve, Track } from '../../../shared/model';
import { TRACK_COLORS } from '../../../shared/model';
import * as A from '../actions';
import { del, get, post } from '../api';
import { live, seek } from '../audio';
import { chainOf, fail, findClip, formatTime, set, toast, useStore } from '../store';
import { Dialog, Icon, Num, openMenu, Param, Slider } from './controls';
import { EqGraph } from './EqGraph';

/** Gain reduction, drawn right to left like the compressor pulling the level down. */
function Reduction({ id }: { id: string }) {
  const ref = useRef<HTMLElement>(null);
  useEffect(() => { let raf = 0, v = 0; const f = () => { raf = requestAnimationFrame(f); const g = performance.now() - live.stamp < 200 ? Math.abs(live.reduction[id] ?? 0) : 0; v = Math.max(g, v * 0.9); if (ref.current) ref.current.style.width = `${Math.min(100, (v / 24) * 100)}%`; }; f(); return () => cancelAnimationFrame(raf); }, [id]);
  return <div className="gr" title="Gain reduction, 24 dB full scale"><i ref={ref} /></div>;
}

function FxCard({ target, e, index }: { target: string; e: Effect; index: number }) {
  const spec = EFFECTS[e.type], [open, setOpen] = useState(true), [over, setOver] = useState(false), [grab, setGrab] = useState(false), range = useStore((s) => !!s.range);
  const put = (k: string, v: number) => A.editEffect(target, e.id, (x) => { x.params[k] = v; }, k);
  return (
    <section className={`fx ${e.bypass ? 'off' : ''} ${over ? 'over' : ''}`} aria-label={spec.label} draggable={grab} onDragStart={(d) => { d.dataTransfer.setData('theka/fx', e.id); d.dataTransfer.effectAllowed = 'move'; }} onDragEnd={() => setGrab(false)}
      onDragOver={(d) => { if (d.dataTransfer.types.includes('theka/fx')) { d.preventDefault(); setOver(true); } }} onDragLeave={() => setOver(false)} onDrop={(d) => { setOver(false); const id = d.dataTransfer.getData('theka/fx'); if (id && id !== e.id) A.moveEffect(target, id, index); }}>
      <header>
        <button className={`power ${e.bypass ? '' : 'on'}`} aria-pressed={!e.bypass} aria-label={`${spec.label} on`} title={e.bypass ? 'Bypassed' : 'Active'} onClick={() => A.editEffect(target, e.id, (x) => { x.bypass = !x.bypass; })} />
        <span className="grab" title="Drag to reorder" onPointerDown={() => setGrab(true)} onPointerUp={() => setGrab(false)}>⠿</span>
        <h3 className="grow" onDoubleClick={() => setOpen(!open)}>{spec.label}</h3>
        {(e.type === 'compressor' || e.type === 'limiter' || e.type === 'gate') && <Reduction id={e.id} />}
        <button className="quiet" style={{ padding: '0 6px' }} aria-expanded={open} onClick={() => setOpen(!open)}>{open ? 'Hide' : 'Show'}</button>
        <button className="icon quiet" aria-label={`${spec.label} menu`} onClick={(m) => openMenu(m, [{ label: 'Move up', disabled: !index, run: () => A.moveEffect(target, e.id, index - 1) }, { label: 'Move down', run: () => A.moveEffect(target, e.id, index + 1) }, { label: 'Reset values', run: () => A.editEffect(target, e.id, (x) => { for (const p of spec.params) x.params[p.key] = p.def; }) }, { label: '', sep: true }, { label: 'Remove', danger: true, run: () => A.removeEffect(target, e.id) }])}><Icon n="more" /></button>
      </header>
      {open && <div className="body">
        {e.type === 'eq' && <EqGraph target={target} effect={e} />}
        {e.type === 'denoise' && <div className="row" style={{ marginBottom: 4 }}>{target === 'master' ? <span className="dim">Noise can only be learned on a track. Move this effect there.</span> : <><button onClick={() => void A.learnNoise(target, e.id)}>{range ? 'Learn from selection' : 'Learn from quiet parts'}</button><span className="dim">{e.profile ? 'Profile learned' : 'No profile yet, so this does nothing'}</span></>}</div>}
        {spec.params.map((p) => p.options ? <div className="param" key={p.key}><span>{p.label}</span><div className="seg">{p.options.map((o) => <button key={o.value} className={e.params[p.key] === o.value ? 'on' : ''} aria-pressed={e.params[p.key] === o.value} onClick={() => put(p.key, o.value)}>{o.label}</button>)}</div></div> : <Param {...p} key={p.key} value={e.params[p.key] ?? p.def} onChange={(v) => put(p.key, v)} />)}
      </div>}
    </section>
  );
}

function Chain({ target }: { target: string }) {
  const chain = useStore((s) => chainOf(s.project, target)), name = useStore((s) => (target === 'master' ? 'Master' : (s.project.tracks.find((t) => t.id === target)?.name ?? ''))), [saving, setSaving] = useState<string | null>(null);
  if (!chain) return null;
  const load = (p: ChainPreset) => { A.loadChain(target, p.effects); toast(`Loaded ${p.name}`); };
  const presets = async (e: React.MouseEvent) => {
    const r = e.currentTarget.getBoundingClientRect(), at = { clientX: r.left, clientY: r.bottom + 2, preventDefault() {} }, mine = await get<{ id: string; name: string; data: Effect[] }[]>('/presets/chain').catch(() => []);
    openMenu(at, [...builtinChains().map((p) => ({ label: p.name, run: () => load(p) })), ...(mine.length ? [{ label: '', sep: true }, ...mine.map((p) => ({ label: p.name, run: () => load({ id: p.id, name: p.name, note: '', builtin: false, effects: p.data }) }))] : []), { label: '', sep: true }, { label: 'Save this chain…', disabled: !chain.length, run: () => setSaving(`${name} chain`) }, ...mine.map((p) => ({ label: `Delete ${p.name}`, danger: true, run: () => void del(`/presets/${p.id}`).then(() => toast(`Deleted ${p.name}`), fail) }))]);
  };
  const save = async () => { try { const n = saving!.trim(); await post('/presets', { kind: 'chain', name: n, data: chain }); setSaving(null); toast(`Saved ${n}`); } catch (e) { fail(e); } };
  const off = chain.length > 0 && chain.every((e) => e.bypass);
  return <>
    <div className="panel-head"><h2 className="grow clip-text">{name}</h2><button className="quiet" disabled={!chain.length} onClick={() => A.bypassAll(target, !off)}>{off ? 'Turn all on' : 'Bypass all'}</button><button onClick={presets}>Presets</button><button onClick={(e) => { const r = e.currentTarget.getBoundingClientRect(); openMenu({ clientX: r.left, clientY: r.bottom + 2, preventDefault() {} }, EFFECT_ORDER.map((t) => ({ label: EFFECTS[t].label, run: () => A.addEffect(target, t) }))); }}>Add effect</button></div>
    <div className="scroll" onDragOver={(d) => { if (d.dataTransfer.types.includes('theka/fx')) d.preventDefault(); }} onDrop={(d) => { if (d.target === d.currentTarget) { const id = d.dataTransfer.getData('theka/fx'); if (id) A.moveEffect(target, id, chain.length); } }}>
      {chain.map((e, i) => <FxCard key={e.id} target={target} e={e} index={i} />)}
      {!chain.length && <div className="empty">{target === 'master' ? 'No effects on the master. The Gentle master preset adds glue compression and a true-peak limiter.' : 'No effects on this track. For tabla, start from a preset and adjust from there.'}</div>}
    </div>
    {saving !== null && <Dialog small title="Save effect chain" onClose={() => setSaving(null)} footer={<><button onClick={() => setSaving(null)}>Cancel</button><button className="primary" disabled={!saving.trim()} onClick={() => void save()}>Save chain</button></>}><input type="text" aria-label="Preset name" value={saving} onChange={(e) => setSaving(e.target.value)} onKeyDown={(e) => { if (e.key === 'Enter' && saving.trim()) void save(); }} /></Dialog>}
  </>;
}

function TrackProps({ t }: { t: Track }) {
  const ed = (fn: (x: Track) => void, key?: string) => A.editTrack(t.id, fn, key);
  return <div className="scroll"><div className="section">
    <div className="field"><span>Name</span><input type="text" value={t.name} aria-label="Track name" onChange={(e) => ed((x) => { x.name = e.target.value; }, 'name')} /></div>
    <div className="field"><span>Colour</span><div className="row" style={{ gap: 4 }}>{TRACK_COLORS.map((c) => <button key={c} aria-label={`Colour ${c}`} aria-pressed={c === t.color} onClick={() => ed((x) => { x.color = c; })} style={{ width: 20, height: 20, minHeight: 0, padding: 0, background: c, borderColor: c === t.color ? 'var(--skin)' : 'transparent' }} />)}</div></div></div>
    <div className="section">
      <Param label="Input gain" value={t.inputGainDb} min={-24} max={24} def={0} step={0.1} unit="dB" onChange={(v) => ed((x) => { x.inputGainDb = v; }, 'in')} />
      <Param label="Volume" value={t.volumeDb} min={-60} max={12} def={0} step={0.1} unit="dB" onChange={(v) => ed((x) => { x.volumeDb = v; }, 'vol')} />
      <Param label="Pan" value={Math.round(t.pan * 100)} min={-100} max={100} def={0} step={1} onChange={(v) => ed((x) => { x.pan = v / 100; }, 'pan')} />
      <div className="row"><button className={t.mute ? 'on' : ''} aria-pressed={t.mute} onClick={() => ed((x) => { x.mute = !x.mute; })}>Mute</button><button className={t.solo ? 'on' : ''} aria-pressed={t.solo} onClick={() => ed((x) => { x.solo = !x.solo; })}>Solo</button></div></div>
    <div className="section"><h3>Automation</h3>{(['volume', 'pan'] as const).map((k) => <div className="row" key={k}><button className="grow" style={{ textAlign: 'left' }} onClick={() => set((s) => { const lanes = { ...s.lanes }; if (lanes[t.id] === k) delete lanes[t.id]; else lanes[t.id] = k; return { lanes }; })}>{k === 'volume' ? 'Volume' : 'Pan'} lane</button><span className="dim">{t.automation[k].length ? `${t.automation[k].length} points` : 'Not used'}</span><button className="quiet" disabled={!t.automation[k].length} onClick={() => ed((x) => { x.automation[k] = []; })}>Clear</button></div>)}<p className="dim">Show a lane, then click in it to add points and drag them to shape.</p></div>
    <div className="section"><div className="row"><button onClick={() => A.duplicateTrack(t.id)}>Duplicate track</button><button onClick={() => set({ dialog: 'export', dialogArg: `track:${t.id}` })}>Export track…</button><button onClick={() => A.removeTrack(t.id)}>Delete track</button></div></div>
  </div>;
}

/** Speed and pitch re-render the clip, so they commit when the control is released. */
function Commit({ label, value, min, max, def, step, unit, log, onCommit }: { label: string; value: number; min: number; max: number; def: number; step: number; unit: string; log?: boolean; onCommit: (v: number) => void }) {
  const [v, setV] = useState<number | null>(null), now = useRef<number | null>(null), shown = v ?? value;
  const go = (n: number | null) => { now.current = n; setV(n); };
  const done = () => { const n = now.current; if (n !== null) { if (n !== value) onCommit(n); go(null); } };
  return <div className="param" onPointerUp={() => setTimeout(done)} onKeyUp={done}><span>{label}</span><Slider label={label} value={shown} min={min} max={max} def={def} step={step} log={log} onChange={go} /><Num label={label} value={shown} min={min} max={max} digits={step < 0.1 ? 2 : 1} unit={unit} onChange={(n) => { if (n !== value) onCommit(n); }} /></div>;
}

function ClipProps({ c }: { c: Clip }) {
  const sr = useStore((s) => s.project.sampleRate), m = useStore((s) => s.project.media[c.mediaId]), [target, setTarget] = useState(-18), ms = (f: number) => (f / sr) * 1000, ed = (fn: (x: Clip) => void, key?: string) => A.editClip(c.id, fn, key);
  return <div className="scroll">
    <div className="section"><div className="field"><span>Name</span><input type="text" value={c.name} aria-label="Clip name" onChange={(e) => ed((x) => { x.name = e.target.value; }, 'cname')} /></div>
      <div className="field"><span>Start</span><Num label="Start" value={c.start / sr} min={0} digits={4} unit="s" onChange={(v) => ed((x) => { x.start = Math.round(v * sr); })} /></div><div className="dim">{formatTime(c.length, sr)} long, from {m?.name ?? 'missing file'}</div></div>
    <div className="section"><Param label="Gain" value={c.gainDb} min={-48} max={24} def={0} step={0.1} unit="dB" onChange={(v) => ed((x) => { x.gainDb = v; }, 'cgain')} />
      <div className="row"><button onClick={() => void A.normalizeClip(c.id, target)}>Match loudness</button><Num label="Loudness target" value={target} min={-40} max={-6} unit="LUFS" onChange={setTarget} /></div></div>
    <div className="section">
      <Param label="Fade in" value={ms(c.fadeIn)} min={0} max={Math.max(1, ms(c.length - c.fadeOut))} def={0} step={1} unit="ms" onChange={(v) => ed((x) => { x.fadeIn = Math.min(Math.round((v / 1000) * sr), x.length - x.fadeOut); }, 'fi')} />
      <Param label="Fade out" value={ms(c.fadeOut)} min={0} max={Math.max(1, ms(c.length - c.fadeIn))} def={0} step={1} unit="ms" onChange={(v) => ed((x) => { x.fadeOut = Math.min(Math.round((v / 1000) * sr), x.length - x.fadeIn); }, 'fo')} />
      <div className="param"><span>Curve</span><div className="seg" style={{ gridColumn: 'span 2' }}>{(['linear', 'equal', 'smooth'] as FadeCurve[]).map((k) => <button key={k} className={c.fadeCurve === k ? 'on' : ''} aria-pressed={c.fadeCurve === k} onClick={() => ed((x) => { x.fadeCurve = k; })}>{{ linear: 'Linear', equal: 'Equal power', smooth: 'Smooth' }[k]}</button>)}</div></div></div>
    <div className="section">
      <Commit label="Speed" value={Math.round(c.speed * 10000) / 100} min={25} max={400} def={100} step={0.01} log unit="%" onCommit={(v) => void A.changeRecipe(c.id, () => ({ speed: v / 100 }))} />
      <label className="check"><input type="checkbox" checked={c.preservePitch} onChange={(e) => void A.changeRecipe(c.id, () => ({ preservePitch: e.target.checked }))} />Keep pitch when speed changes</label>
      <Commit label="Pitch" value={c.semitones} min={-24} max={24} def={0} step={0.01} unit="st" onCommit={(v) => void A.changeRecipe(c.id, () => ({ semitones: v }))} />
      <p className="dim">Use pitch to match the tabla to the song's Sa. 1 st is one semitone, 0.01 is one cent.</p></div>
    <div className="section"><h3>Spectral edits</h3>
      {c.spectralEdits.map((e, i) => <div className="stack" key={e.id} style={{ gap: 0 }}><div className="row"><button className="quiet grow clip-text" style={{ textAlign: 'left', padding: '0 4px' }} title="Show on the spectrogram" onClick={() => { const k = 2 ** (c.semitones / 12) * (c.preservePitch ? 1 : c.speed), at = (f: number) => Math.round(f / c.speed) - c.offset + c.start; set((s) => ({ spec: { ...s.spec, mode: 'clip' }, spectral: { start: at(e.start), end: at(e.end), low: e.low * k, high: e.high * k } })); seek(at(e.start)); }}>{Math.round(e.low)}–{Math.round(e.high)} Hz at {formatTime(e.start, sr, 2)}</button><button className="icon quiet" aria-label={`Remove edit ${i + 1}`} onClick={() => void A.changeRecipe(c.id, (x) => ({ spectralEdits: x.spectralEdits.filter((q) => q.id !== e.id) }))}><Icon n="x" /></button></div><Commit label="Level" value={Math.max(-60, e.gainDb)} min={-60} max={24} def={0} step={0.1} unit="dB" onCommit={(v) => void A.changeRecipe(c.id, (x) => ({ spectralEdits: x.spectralEdits.map((q) => (q.id === e.id ? { ...q, gainDb: v <= -60 ? -96 : v } : q)) }))} /></div>)}
      {!c.spectralEdits.length && <p className="dim">Drag a rectangle on the spectrogram to lower, raise or remove a sound at one time and pitch range.</p>}</div>
  </div>;
}

export function Inspector() {
  const { project: p, selClips, selTrack } = useStore(), clip = findClip(p, selClips[0]), track = p.tracks.find((t) => t.id === selTrack), [tab, setTab] = useState<'fx' | 'track' | 'clip'>('fx');
  const target = selTrack === 'master' || track ? selTrack! : 'master', at = (tab === 'clip' && !clip) || (tab === 'track' && !track) ? 'fx' : tab;
  return <>
    <div className="tabs" role="tablist">{([['fx', 'Effects', true], ['track', 'Track', !!track], ['clip', 'Clip', !!clip]] as const).map(([k, l, ok]) => <button key={k} role="tab" aria-selected={at === k} className={at === k ? 'on' : ''} disabled={!ok} onClick={() => setTab(k)}>{l}</button>)}</div>
    {at === 'fx' && <Chain key={target} target={target} />}{at === 'track' && <TrackProps t={track!} />}{at === 'clip' && <ClipProps key={clip!.clip.id} c={clip!.clip} />}
  </>;
}
