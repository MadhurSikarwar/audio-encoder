// Drives the built app through its real interface: import, edit, spectrogram, effects, separation, export, save, recover.
import { execFileSync, spawnSync } from 'node:child_process';
import { existsSync, mkdirSync, rmSync, statSync, writeFileSync } from 'node:fs';
import { homedir, tmpdir } from 'node:os';
import { join, resolve } from 'node:path';
import { _electron } from 'playwright-core';
import electronPath from 'electron';

const work = join(tmpdir(), `theka-e2e-${process.argv[2]?.split(',')[0] ?? 'all'}`), out = resolve('e2e-output'), SR = 48000, T = 12, only = process.argv[2];
rmSync(work, { recursive: true, force: true }); mkdirSync(join(work, 'out'), { recursive: true }); mkdirSync(out, { recursive: true });

/* ---------- test recordings ---------- */
function wav(path, ch, fill, rate = SR, secs = T) {
  const n = rate * secs, b = Buffer.alloc(44 + n * ch * 2); b.write('RIFF'); b.writeUInt32LE(36 + n * ch * 2, 4); b.write('WAVEfmt ', 8); b.writeUInt32LE(16, 16); b.writeUInt16LE(1, 20); b.writeUInt16LE(ch, 22); b.writeUInt32LE(rate, 24); b.writeUInt32LE(rate * ch * 2, 28); b.writeUInt16LE(ch * 2, 32); b.writeUInt16LE(16, 34); b.write('data', 36); b.writeUInt32LE(n * ch * 2, 40);
  for (let i = 0; i < n; i++) for (let c = 0; c < ch; c++) b.writeInt16LE(Math.max(-32768, Math.min(32767, Math.round(fill(i / rate, c) * 32767))), 44 + (i * ch + c) * 2);
  writeFileSync(path, b); return path;
}
const beat = 0.5, kick = (t) => { const u = t % beat; return Math.sin(2 * Math.PI * (50 * u + 6 * (1 - Math.exp(-u * 30)))) * Math.exp(-u * 12); }, noise = () => Math.random() * 2 - 1;
const chord = (t, c) => [220, 277.2, 329.6].reduce((s, f, i) => s + Math.sin(2 * Math.PI * f * t + c * i) / 3, 0);
const strokes = [[0, 1], [0.25, 0], [0.5, 1], [0.625, 0], [0.75, 0], [1, 1], [1.25, 0], [1.5, 0], [1.75, 1]];
const tabla = (t) => { let s = 0; for (const [at, low] of strokes) { const u = (t % 2) - at; if (u < 0 || u > 0.45) continue; s += low ? Math.sin(2 * Math.PI * (82 * u + 3 * u * u)) * Math.exp(-u * 9) * 0.6 : (Math.sin(2 * Math.PI * 440 * u) * 0.35 + Math.sin(2 * Math.PI * 880 * u) * 0.2) * Math.exp(-u * 14) + noise() * 0.25 * Math.exp(-u * 160); } return s * 0.8; };
const song = wav(join(work, 'Song.wav'), 2, (t, c) => chord(t, c) * 0.28 + kick(t) * 0.4 + (t % beat > 0.25 ? noise() * 0.06 * Math.exp(-(t % 0.25) * 40) : 0));
const take = wav(join(work, 'Tabla take.wav'), 1, (t) => tabla(t) + Math.sin(2 * Math.PI * 3000 * t) * (t > 4 && t < 6 ? 0.1 : 0) + noise() * 0.002);
const ff = (...a) => execFileSync('ffmpeg', ['-v', 'error', '-y', ...a]);
ff('-f', 'lavfi', '-i', 'color=c=0x7d3b2f:s=800x800', '-frames:v', '1', join(work, 'cover.png'));
ff('-f', 'lavfi', '-i', 'testsrc=s=320x240:r=10:d=4', '-i', song, '-t', '4', '-c:v', 'libx264', '-c:a', 'aac', '-b:a', '192k', join(work, 'Phone video.mp4'));
const probe = (f) => JSON.parse(execFileSync('ffprobe', ['-v', 'error', '-show_format', '-show_streams', '-of', 'json', f]));
const loud = (f) => { const r = spawnSync('ffmpeg', ['-hide_banner', '-i', f, '-af', 'ebur128=peak=true', '-f', 'null', '-'], { encoding: 'utf8' }).stderr, s = r.slice(r.lastIndexOf('Summary')); return { i: Number(/I:\s+(-?[\d.]+)/.exec(s)[1]), tp: Number(/Peak:\s+(-?[\d.]+)/.exec(s)[1]) }; };

/* ---------- harness ---------- */
let app, page, failed = 0, passed = 0; const t0 = Date.now(), errors = [];
const check = (name, ok, info = '') => { ok ? passed++ : failed++; console.log(`${ok ? 'ok  ' : 'FAIL'} ${name}${info !== '' ? `  [${info}]` : ''}`); };
const shot = (n) => page.screenshot({ path: join(out, `${n}.png`) });
const S = (fn, arg) => page.evaluate(`(${fn})(window.e2e.S(), ${JSON.stringify(arg ?? null)}, window.e2e.live)`);
const until = async (name, fn, ms = 20000, arg) => { const end = Date.now() + ms; let v; while (Date.now() < end) { v = await S(fn, arg).catch(() => null); if (v) return v; await page.waitForTimeout(60); } check(name, false, 'timed out'); await shot(`timeout-${name.replace(/\W+/g, '-')}`); throw new Error(`Timed out: ${name}`); };
const stub = (o) => app.evaluate(({ dialog }, d) => { if (d.open) dialog.showOpenDialog = async () => ({ canceled: false, filePaths: d.open }); if (d.save) dialog.showSaveDialog = async () => ({ canceled: false, filePath: d.save }); }, o);
const btn = (name, exact = true) => page.getByRole('button', { name, exact }), idle = () => until('jobs finish', (s) => Object.keys(s.jobs).length === 0, 90000);
async function launch() {
  app = await _electron.launch({ executablePath: electronPath, args: ['.'], env: { ...process.env, THEKA_E2E: '1', THEKA_HOME: join(work, 'home'), THEKA_PYTHON: process.env.THEKA_PYTHON ?? join(homedir(), '.theka', 'venv', 'Scripts', 'python.exe') } });
  page = await app.firstWindow(); page.on('console', (m) => { if (m.type() === 'error') errors.push(m.text()); }); page.on('pageerror', (e) => errors.push(e.stack ?? e.message));
  await page.waitForSelector('.app'); await until('service starts', (s) => s.service.ok, 40000);
}
const steps = [];
const step = (name, fn) => steps.push([name, fn]);

/* ---------- steps ---------- */
step('import', async () => {
  await stub({ open: [song, take, join(work, 'Phone video.mp4')] }); await btn('Import').click(); await until('three files imported', (s) => Object.keys(s.project.media).length === 3); await idle();
  for (const n of ['Song', 'Tabla take']) await page.locator('.media', { hasText: n }).first().dblclick();
  await until('clips placed', (s) => s.project.tracks.length === 2); await btn('Fit').click(); await page.waitForTimeout(500);
  const m = await S((s) => Object.values(s.project.media).map((x) => [x.name, x.kind, x.info.sampleRate, x.source.frames])); check('video audio extracted', m.some((x) => x[1] === 'video' && Math.abs(x[3] - 4 * SR) < 3000), JSON.stringify(m));
});

/** Screen position of a timeline frame on a track, `frac` of the way down it. */
const at = async (sec, track, frac = 0.5) => { const box = await page.locator('.timeline .canvas-wrap').boundingBox(), p = await S((s, a) => ({ x: (a.sec * s.project.sampleRate - s.view.start) / s.view.fpp, y: a.track < 0 ? 0 : s.project.tracks.slice(0, a.track).reduce((n, t) => n + t.height, 0), h: s.project.tracks[a.track]?.height ?? 0 }), { sec, track }); return { x: box.x + p.x, y: track < 0 ? box.y + 12 : box.y + 44 + p.y + p.h * frac }; };
const spot = async (sec, hz) => { const box = await page.locator('.spectro .canvas-wrap').boundingBox(), p = await S((s, a) => ({ x: (a.sec * s.project.sampleRate - s.view.start) / s.view.fpp, y: 1 - Math.log(a.hz / s.spec.low) / Math.log(s.spec.high / s.spec.low) }), { sec, hz }); return { x: box.x + p.x, y: box.y + p.y * box.height }; };
const drag = async (a, b, mods = []) => { for (const m of mods) await page.keyboard.down(m); await page.mouse.move(a.x, a.y); await page.mouse.down(); await page.mouse.move((a.x + b.x) / 2, (a.y + b.y) / 2, { steps: 4 }); await page.mouse.move(b.x, b.y, { steps: 4 }); await page.mouse.up(); for (const m of mods) await page.keyboard.up(m); };
const level = async (sec, hz) => { const p = await spot(sec, hz); await page.mouse.move(p.x, p.y); await page.waitForTimeout(60); return Number(/(-?[\d.]+) dB/.exec(await page.locator('.readout').textContent())?.[1] ?? NaN); };
const click = async (p, o) => page.mouse.click(p.x, p.y, o), key = (k) => page.keyboard.press(k), clip = (i, t) => S((s, a) => s.project.tracks[a.t].clips[a.i], { i, t }), field = async (label, v) => { const f = page.getByLabel(label, { exact: true }).last(); await f.fill(String(v)); await f.press('Enter'); };
/** Loudest peak seen on the master while playing for a while. */
const listen = async (ms = 900) => page.evaluate(async (t) => { const { live } = window.e2e, end = performance.now() + t; let m = 0; while (performance.now() < end) { m = Math.max(m, live.master[0], live.master[1]); await new Promise((r) => setTimeout(r, 15)); } return m; }, ms);

step('playback', async () => {
  await key('Home'); await key('Space'); await until('playback starts', (s) => s.playing); await page.waitForTimeout(1500); const a = await S((s, _, l) => ({ pos: l.pos, m: l.master[0], i: l.integrated, t: Object.values(l.meters).map((x) => x[0]) }));
  check('playhead follows real time', a.pos > 0.9 * SR && a.pos < 2.2 * SR, (a.pos / SR).toFixed(2)); check('both tracks and master show level', a.m > 0.05 && a.t.length === 2 && a.t.every((x) => x > 0.01), a.t.map((x) => x.toFixed(2)).join()); check('loudness is measured', a.i > -40 && a.i < 0, a.i?.toFixed(1)); await shot('playing');
  await btn('Mute Song').first().click(); await btn('Mute Tabla take').first().click(); await page.waitForTimeout(400); check('muting everything is silent', (await listen(400)) < 1e-3); await key('Control+z'); await key('Control+z');
  await key('Space'); await until('playback stops', (s) => !s.playing); const r = await at(6, -1); await click(r); check('clicking the ruler seeks', Math.abs((await S((s, _, l) => l.pos)) - 6 * SR) < 0.05 * SR);
});

step('editing', async () => {
  const start = async (i, t) => (await clip(i, t)).start / SR; await btn('Snap').click();
  await drag(await at(2, 1), await at(3, 1)); check('drag moves a clip', Math.abs((await start(0, 1)) - 1) < 0.05, await start(0, 1)); await key('Control+z'); check('undo restores it exactly', (await start(0, 1)) === 0); await key('Control+y'); await key('Control+z');
  const len = (await clip(0, 1)).length; await drag(await at(0.02, 1), await at(1, 1)); let c = await clip(0, 1); check('trimming the left edge keeps sync', Math.abs(c.start - SR) < 0.06 * SR && c.offset === c.start && c.length === len - c.offset, `${c.start},${c.offset}`); await key('Control+z');
  await click(await at(5, 1)); await click(await at(4, -1)); await key('s'); c = await S((s) => s.project.tracks[1].clips.map((x) => [x.start, x.length, x.offset])); check('split is sample accurate', c.length === 2 && c[0][1] + c[1][1] === len && c[1][0] === c[0][1] && c[1][2] === c[1][0], JSON.stringify(c));
  await click(await at(6, 1)); await key('Control+d'); check('duplicate goes after the original', (await S((s) => s.project.tracks[1].clips.length)) === 3); await key('Delete'); check('delete removes it', (await S((s) => s.project.tracks[1].clips.length)) === 2); await key('Control+z'); await key('Control+z'); await key('Control+z'); check('three undos return to one clip', (await S((s) => s.project.tracks[1].clips.length)) === 1);
  await click(await at(5, 1)); await drag(await at(3, -1), await at(8, -1)); await btn('Crop').click(); c = await clip(0, 1); check('crop keeps the selection', Math.abs(c.length - 5 * SR) < 0.1 * SR && c.offset === c.start); await key('Control+z');
  const g = await S((s) => 3 * s.view.fpp / s.project.sampleRate); await drag(await at(g, 1, 0.06), await at(1, 1, 0.06)); c = await clip(0, 1); check('fade handle sets a fade', Math.abs(c.fadeIn - SR) < 0.1 * SR, c.fadeIn / SR); await key('Control+z');
  await key('m'); await click(await at(2, -1)); await key('b'); check('markers are added', (await S((s) => s.project.markers.map((m) => m.kind).join())) === 'transition,beat'); await drag(await at(1, -1), await at(2, -1)); await key('l'); check('loop region set from selection', await S((s) => s.project.loop.enabled && Math.abs(s.project.loop.end - s.project.loop.start - 48000) < 4000));
  await key('Space'); await page.waitForTimeout(2600); const pos = await S((s, _, l) => l.pos / 48000); check('playback stays in the loop', pos >= 0.9 && pos <= 2.1, pos.toFixed(2)); await key('Space'); await key('l');
  await click(await at(5, 1)); await btn('Find beats').click(); const bpm = await until('tempo found', (s) => s.project.tempo.bpm); check('tempo is a multiple of the stroke pulse', [60, 80, 120, 160, 240].some((b) => Math.abs(bpm - b) < 3), bpm);
  await S((s) => 0); await page.mouse.move((await at(5, 1)).x, (await at(5, 1)).y); await page.keyboard.down('Control'); for (let i = 0; i < 60; i++) await page.mouse.wheel(0, -120); await page.keyboard.up('Control'); await page.waitForTimeout(400); const f = await S((s) => s.view.fpp); check('zooms in to single samples', f < 0.1, f); await shot('samples'); await btn('Fit').click();
  await btn('Snap').click();
});

step('spectrogram', async () => {
  await click(await at(5, 1)); await page.waitForTimeout(900); const tone = await level(5.2, 3000), off = await level(8.2, 3000); check('3 kHz tone reads its true level', Math.abs(tone + 20) < 1.5, tone); check('and is absent elsewhere', off < -40, off); await shot('spectrogram-clip');
  await drag(await spot(3.8, 3700), await spot(6.2, 2500)); check('drag selects a region', await S((s) => !!s.spectral && s.spectral.low > 2000 && s.spectral.high < 4200)); await shot('spectrogram-region'); await btn('Remove').click(); await until('edit rendered', (s) => s.project.tracks[1].clips[0].spectralEdits.length === 1); await page.waitForTimeout(900);
  const after = await level(5.2, 3000), low = await level(5.02, 90); check('removing the region removes the tone', after < tone - 35, after); check('bass strokes are untouched', low > -30, low); await key('a'); await page.waitForTimeout(700); const dry = await level(5.2, 3000); check('A/B brings the original back', Math.abs(dry - tone) < 1.5, dry); await key('a');
  for (const m of ['Track', 'Master']) { await page.locator('.spectro .seg').getByRole('button', { name: m }).click(); await page.waitForTimeout(300); await idle(); await page.waitForTimeout(700); const v = await level(1.02, 90); check(`${m.toLowerCase()} spectrogram shows audio`, v > -40, v); await shot(`spectrogram-${m.toLowerCase()}`); }
  await page.locator('.spectro .seg').getByRole('button', { name: 'Live' }).click(); await key('Home'); await key('Space'); await page.waitForTimeout(2500); await shot('spectrogram-live'); await key('Space'); await page.locator('.spectro .seg').getByRole('button', { name: 'Clip' }).click();
});

step('effects', async () => {
  await click(await at(5, 1)); await btn('Presets').click(); await page.getByRole('menuitem', { name: 'Balanced tabla cover' }).click(); check('preset fills the chain', (await S((s) => s.project.tracks[1].effects.map((e) => e.type).join())) === 'eq,bayan,dayan,compressor,reverb');
  const eq = page.getByRole('img', { name: /^EQ response/ }), b = await eq.boundingBox(), band = await S((s) => s.project.tracks[1].effects[0].bands[2]), X = (f) => b.x + (Math.log(f / 20) / Math.log(1000)) * b.width, Y = (g) => b.y + b.height / 2 - (g / 24) * (b.height / 2 - 8);
  await drag({ x: X(band.freq), y: Y(band.gain) }, { x: X(1000), y: Y(9) }); const n = await S((s) => s.project.tracks[1].effects[0].bands[2]); check('dragging an EQ point changes it', Math.abs(n.freq - 1000) < 40 && Math.abs(n.gain - 9) < 0.6, `${n.freq} Hz ${n.gain} dB`); await key('Control+z'); check('the whole drag is one undo step', (await S((s) => s.project.tracks[1].effects[0].bands[2].freq)) === band.freq);
  await btn('Solo Tabla take').first().click(); await key('Home'); await key('Space'); await page.waitForTimeout(700); const wet = await listen(1500); await shot('effects'); await btn('Bypass all').click(); await page.waitForTimeout(600); const dry = await listen(1500); check('effects change the sound live', Math.abs(20 * Math.log10(wet / dry)) > 0.3, `${wet.toFixed(3)} / ${dry.toFixed(3)}`); await key('Space'); await btn('Turn all on').click(); await btn('Solo Tabla take').first().click();
  await btn('Add effect').click(); await page.getByRole('menuitem', { name: 'Noise reduction' }).click(); await btn('Learn from quiet parts').click(); await until('noise learned', (s) => s.project.tracks[1].effects.at(-1).profile?.length > 100);
  await btn('Presets').click(); await page.getByRole('menuitem', { name: 'Save this chain…' }).click(); await field('Preset name', 'My tabla'); await page.waitForTimeout(400); await btn('Presets').click(); check('saved preset is listed', await page.getByRole('menuitem', { name: 'My tabla', exact: true }).waitFor({ timeout: 4000 }).then(() => true, () => false)); await key('Escape');
});

step('clip', async () => {
  await click(await at(5, 1)); await page.getByRole('tab', { name: 'Clip' }).click(); const len = (await clip(0, 1)).length; await field('Speed', 80); await until('speed rendered', (s) => s.project.tracks[1].clips[0].speed === 0.8); const c = await clip(0, 1); check('slower clip is longer', Math.abs(c.length / len - 1.25) < 0.002, (c.length / len).toFixed(4)); await field('Pitch', -1.5); await until('pitch rendered', (s) => s.project.tracks[1].clips[0].semitones === -1.5); await btn('Match loudness').click(); check('loudness match sets clip gain', await until('gain set', (s) => s.project.tracks[1].clips[0].gainDb), (await clip(0, 1)).gainDb); await shot('clip-panel'); for (let i = 0; i < 3; i++) await key('Control+z'); check('undo returns to the original speed', (await clip(0, 1)).length === len);
  await page.getByRole('tab', { name: 'Track' }).click(); await shot('track-panel'); await page.getByRole('tab', { name: 'Effects' }).click();
});

step('align', async () => {
  await click(await at(5, 1)); await btn('Align…').click(); await shot('align-dialog'); await btn('Align').click(); check('align reports how it matched', true, await until('align result', (s) => s.toasts.map((t) => t.text).find((t) => t.startsWith('Matched')))); if (await S((s) => s.project.tracks[1].clips[0].start !== 0)) await key('Control+z');
});

step('separate', async () => {
  await page.locator('.media', { hasText: 'Song' }).first().click({ button: 'right' }); await page.getByRole('menuitem', { name: 'Separate into stems…' }).click(); await page.waitForSelector('input[name=model]', { timeout: 30000 }); await page.getByRole('radio').first().check(); await page.waitForTimeout(150); await shot('separate-dialog'); await btn('Separate').click();
  await until('stems arrive', (s) => Object.values(s.project.media).filter((m) => m.kind === 'stem').length === 4, 120000); const t = await S((s) => s.project.tracks.map((x) => [x.name, x.volumeDb, x.mute])); check('stems are on tracks, drums lowered, song muted', t.length === 6 && t.find((x) => x[0] === 'Drums')[1] === -12 && t.find((x) => x[0] === 'Song')[2], JSON.stringify(t));
});

step('export', async () => {
  const go = async (file, set) => { await stub({ save: join(work, 'out', file) }); await btn('Export').first().click(); await set(); const d = page.getByRole('dialog'); await d.getByRole('button', { name: 'Export…' }).click(); await d.locator('.option').first().waitFor({ timeout: 60000 }).catch(() => {}); await shot(`export-${file}`); await d.getByRole('button', { name: 'Close' }).last().click(); const f = join(work, 'out', file); if (!existsSync(f)) { check(`${file} written`, false); return null; } return { f, p: probe(f), l: loud(f) }; };
  const pick = (l, v) => page.getByRole('dialog').getByLabel(l, { exact: true }).selectOption(v);
  let r = await go('mix.wav', async () => { await pick('Export preset', 'x1'); await page.getByLabel('Set integrated loudness').check(); await field('Artist', 'Test artist'); }); if (r) check('WAV 24-bit at -14 LUFS', r.p.streams[0].codec_name === 'pcm_s24le' && Math.abs(r.l.i + 14) < 0.6 && r.l.tp <= -0.8, JSON.stringify(r.l));
  r = await go('mix.mp3', async () => { await pick('Export preset', 'x4'); await stub({ open: [join(work, 'cover.png')] }); await btn('Choose cover…').click(); }); if (r) check('MP3 320 with tags and artwork', r.p.format.bit_rate > 300000 && r.p.format.tags.artist === 'Test artist' && r.p.streams.some((s) => s.codec_name === 'mjpeg'), r.p.format.bit_rate);
  r = await go('mix.mp4', async () => pick('Export preset', 'x2')); if (r) check('video with cover', r.p.streams.some((s) => s.codec_name === 'h264' && s.width === 1920) && r.p.streams.some((s) => s.codec_name === 'aac'), r.p.format.duration);
  for (const [f, id, codec] of [['mix.flac', 'x3', 'flac'], ['mix.opus', 'x5', 'opus']]) { r = await go(f, () => pick('Export preset', id)); if (r) check(`${codec} file`, r.p.streams[0].codec_name === codec, statSync(r.f).size); }
});

step('project', async () => {
  const file = join(work, 'out', 'Cover.theka'); await stub({ save: file, open: [file] }); await key('Control+s'); await until('saved', (s) => s.path && s.project === s.savedRef); const strip = (s) => JSON.stringify([s.project.tracks, s.project.markers, s.project.master, s.project.tempo]), before = await S(strip); await key('Control+n'); await until('new project', (s) => !s.project.tracks.length); await key('Control+o'); await until('reopened', (s) => s.project.tracks.length >= 2); check('everything is restored', (await S(strip)) === before);
  await btn('Mute Tabla take').first().click(); await until('autosaved', (s) => s.savedAt && s.project !== s.savedRef, 15000); await page.waitForTimeout(500); await app.evaluate(({ app: a }) => a.exit(0)).catch(() => {}); await launch(); await until('recovery offered', (s) => s.dialog === 'recover'); await shot('recover'); await btn('Recover').click(); await until('recovered', (s) => s.project.tracks.length >= 2); check('unsaved change survives a crash', await S((s) => s.project.tracks.find((t) => t.name === 'Tabla take').mute === true));
});

try {
  await launch(); console.log(`started in ${((Date.now() - t0) / 1000).toFixed(1)} s`); await shot('00-empty');
  for (const [name, fn] of steps) { if (only && name !== 'import' && !only.split(',').includes(name)) continue; const a = Date.now(); console.log(`- ${name}`); await fn(); await shot(name); console.log(`  ${((Date.now() - a) / 1000).toFixed(1)} s`); }
} catch (e) { failed++; console.log(`FAIL ${e.stack}`); if (page) await shot('failure').catch(() => {}); }
check('no errors in the app console', errors.length === 0, errors.slice(0, 5).join(' | '));
await app?.evaluate(({ app: a }) => a.exit(0)).catch(() => {});
console.log(`${passed} passed, ${failed} failed, ${((Date.now() - t0) / 1000).toFixed(0)} s`); process.exit(failed ? 1 : 0);
