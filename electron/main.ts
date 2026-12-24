import { app, BrowserWindow, dialog, ipcMain, Menu, protocol, shell } from 'electron';
import { spawn, type ChildProcess } from 'node:child_process';
import { randomBytes } from 'node:crypto';
import { existsSync, mkdirSync, readdirSync, unlinkSync } from 'node:fs';
import { open, readFile } from 'node:fs/promises';
import { homedir } from 'node:os';
import { extname, join, normalize, resolve, sep } from 'node:path';
import { createInterface } from 'node:readline';
import { Worker } from 'node:worker_threads';
import type { BackendInfo, DialogKind, RenderRequest } from '../shared/ipc';

const HOME = process.env.THEKA_HOME ?? join(homedir(), '.theka');
const BOUNCES = join(HOME, 'cache', 'bounces');
const ROOT = join(__dirname, '..');
const APP_DIR = join(ROOT, 'renderer');
mkdirSync(BOUNCES, { recursive: true });
app.setPath('userData', join(HOME, 'electron'));

protocol.registerSchemesAsPrivileged([{ scheme: 'thk', privileges: { standard: true, secure: true, supportFetchAPI: true, stream: true } }]);
if (!app.requestSingleInstanceLock()) app.quit();

let win: BrowserWindow | null = null;
let closing = false;

/* ---------- processing service ---------- */
let child: ChildProcess | null = null;
let restarts = 0;
let info: Promise<BackendInfo>;

function startBackend(): Promise<BackendInfo> {
  const python = process.env.THEKA_PYTHON ?? join(HOME, 'venv', 'Scripts', 'python.exe');
  if (!existsSync(python)) return Promise.reject(new Error('The processing service is not installed. Run "npm run setup" in the project folder, then start Theka again.'));
  const token = randomBytes(24).toString('hex');
  const p = (child = spawn(python, ['-m', 'theka'], {
    cwd: join(app.getAppPath(), 'backend'), windowsHide: true, stdio: ['pipe', 'pipe', 'pipe'],
    env: { ...process.env, THEKA_TOKEN: token, THEKA_HOME: HOME, PYTHONIOENCODING: 'utf-8' },
  }));
  let log = '';
  p.stderr!.on('data', (d: Buffer) => { log = (log + d).slice(-4000); process.stderr.write(d); });
  return new Promise((ok, fail) => {
    createInterface({ input: p.stdout! }).on('line', (l) => {
      try { const m = JSON.parse(l); if (m.ready) { ok({ port: m.port, token }); return; } } catch { /* ordinary output */ }
      process.stdout.write(`${l}\n`);
    });
    p.on('error', fail);
    p.on('exit', (code) => {
      fail(new Error(`The processing service stopped (code ${code}). ${log.trim().split('\n').pop() ?? ''}`));
      if (closing || child !== p) return;
      if (restarts++ < 3) { boot(); } else win?.webContents.send('backend', { ok: false, error: 'The processing service keeps stopping. Playback and editing still work; restart Theka to use import, export and analysis.' });
    });
  });
}
function boot(): void {
  info = startBackend();
  info.then((i) => win?.webContents.send('backend', { ok: true, info: i }), (e: Error) => win?.webContents.send('backend', { ok: false, error: e.message }));
}

/* ---------- app and PCM protocol ---------- */
const MIME: Record<string, string> = { '.html': 'text/html', '.js': 'text/javascript', '.css': 'text/css', '.woff2': 'font/woff2', '.woff': 'font/woff', '.svg': 'image/svg+xml', '.png': 'image/png', '.jpg': 'image/jpeg', '.jpeg': 'image/jpeg', '.webp': 'image/webp' };
const CSP = "default-src 'self'; script-src 'self'; worker-src 'self'; style-src 'self' 'unsafe-inline'; img-src 'self' data: blob:; font-src 'self' data:; connect-src 'self' http://127.0.0.1:* ws://127.0.0.1:*";
const inside = (dir: string, p: string) => resolve(p).toLowerCase().startsWith(resolve(dir).toLowerCase() + sep);

async function serve(req: Request): Promise<Response> {
  const url = new URL(req.url);
  if (url.pathname === '/pcm') {
    const path = url.searchParams.get('path') ?? '', start = Number(url.searchParams.get('start')), bytes = Number(url.searchParams.get('bytes'));
    // Only cache files are readable this way, never arbitrary paths.
    if (!inside(HOME, path) || extname(path) !== '.f32') return new Response(null, { status: 403 });
    if (!(start >= 0) || !(bytes > 0 && bytes <= 1 << 26)) return new Response(null, { status: 400 });
    let f;
    try {
      f = await open(path, 'r');
      const buf = Buffer.allocUnsafe(bytes), { bytesRead } = await f.read(buf, 0, bytes, start);
      return new Response(buf.subarray(0, bytesRead), { headers: { 'content-type': 'application/octet-stream' } });
    } catch { return new Response(null, { status: 404 }); } finally { await f?.close(); }
  }
  if (url.pathname === '/image') {
    const p = url.searchParams.get('path') ?? '', type = MIME[extname(p).toLowerCase()];
    if (!type?.startsWith('image/') || !existsSync(p)) return new Response(null, { status: 404 });
    return new Response(await readFile(p), { headers: { 'content-type': type } });
  }
  const file = normalize(join(APP_DIR, url.pathname === '/' ? 'index.html' : decodeURIComponent(url.pathname)));
  if (!inside(APP_DIR, file) || !existsSync(file)) return new Response(null, { status: 404 });
  return new Response(await readFile(file), { headers: { 'content-type': MIME[extname(file)] ?? 'application/octet-stream', 'content-security-policy': CSP } });
}

/* ---------- offline renders ---------- */
const renders = new Map<string, Int32Array>();
ipcMain.handle('render', (e, id: string, req: RenderRequest) => new Promise((ok, fail) => {
  if (!/^[\w-]+$/.test(id)) { fail(new Error('Bad render id')); return; }
  const flag = new SharedArrayBuffer(4); renders.set(id, new Int32Array(flag));
  const w = new Worker(join(__dirname, 'renderWorker.cjs'), { workerData: { req, out: join(BOUNCES, `${id}.f32`), flag } });
  w.on('message', (m) => {
    if (m.progress !== undefined) { if (!e.sender.isDestroyed()) e.sender.send('render:progress', id, m.progress); } else if (m.error) fail(new Error(m.error)); else ok(m.result);
  });
  w.on('error', fail);
  w.on('exit', () => { renders.delete(id); fail(new Error('Render stopped')); });
}));
// Renders made only for display are dropped as soon as they are replaced.
ipcMain.on('render:drop', (_, path: string) => { if (inside(BOUNCES, path)) try { unlinkSync(path); } catch { /* already gone */ } });
ipcMain.on('render:cancel', (_, id: string) => { const f = renders.get(id); if (f) Atomics.store(f, 0, 1); });

/* ---------- window and dialogs ---------- */
const MEDIA = ['mp3', 'wav', 'flac', 'aac', 'm4a', 'ogg', 'opus', 'mp4', 'mov', 'mkv', 'avi', 'webm'];
ipcMain.handle('backend', () => info);
ipcMain.handle('dialog', async (_, kind: DialogKind, o: { name?: string; ext?: string } = {}) => {
  if (!win) return [];
  if (kind === 'saveProject' || kind === 'export') {
    const ext = kind === 'saveProject' ? 'theka' : (o.ext ?? 'wav');
    const r = await dialog.showSaveDialog(win, { defaultPath: join(app.getPath('music'), `${o.name ?? 'Untitled'}.${ext}`), filters: [{ name: kind === 'saveProject' ? 'Theka project' : ext.toUpperCase(), extensions: [ext] }] });
    return r.canceled || !r.filePath ? [] : [r.filePath];
  }
  const filters = kind === 'media' ? [{ name: 'Audio and video', extensions: MEDIA }] : kind === 'image' ? [{ name: 'Images', extensions: ['jpg', 'jpeg', 'png', 'webp'] }] : kind === 'project' ? [{ name: 'Theka project', extensions: ['theka'] }] : [];
  const r = await dialog.showOpenDialog(win, { filters, properties: kind === 'folder' ? ['openDirectory', 'createDirectory'] : kind === 'media' ? ['openFile', 'multiSelections'] : ['openFile'] });
  return r.canceled ? [] : r.filePaths;
});
ipcMain.on('reveal', (_, p: string) => shell.showItemInFolder(p));
ipcMain.on('title', (_, t: string) => win?.setTitle(t));
ipcMain.on('close-confirmed', () => { closing = true; win?.close(); });

const projectArg = (argv: string[]) => argv.find((a) => a.toLowerCase().endsWith('.theka') && existsSync(a));
app.on('second-instance', (_, argv) => { const p = projectArg(argv); if (p) win?.webContents.send('open-file', p); if (win?.isMinimized()) win.restore(); win?.focus(); });

void app.whenReady().then(() => {
  // Bounces are temporary by definition; anything left is from a run that ended early.
  for (const f of readdirSync(BOUNCES)) if (f.endsWith('.f32')) try { unlinkSync(join(BOUNCES, f)); } catch { /* in use */ }
  protocol.handle('thk', serve);
  Menu.setApplicationMenu(null);
  boot();
  win = new BrowserWindow({
    width: 1600, height: 960, minWidth: 1080, minHeight: 640, backgroundColor: '#17191a', show: false, title: 'Theka',
    webPreferences: { preload: join(__dirname, 'preload.cjs'), contextIsolation: true, sandbox: true, nodeIntegration: false, backgroundThrottling: false },
  });
  win.once('ready-to-show', () => { if (!process.env.THEKA_E2E) win?.maximize(); win?.show(); });
  win.webContents.setWindowOpenHandler(() => ({ action: 'deny' }));
  win.webContents.on('will-navigate', (e) => e.preventDefault());
  win.webContents.on('before-input-event', (_, i) => { if (i.type === 'keyDown' && i.key === 'F12') win?.webContents.toggleDevTools(); });
  win.webContents.on('did-finish-load', () => { const p = projectArg(process.argv); if (p) win?.webContents.send('open-file', p); });
  win.on('close', (e) => { if (!closing && !win!.webContents.isCrashed()) { e.preventDefault(); win!.webContents.send('close-request'); } });
  win.webContents.on('render-process-gone', (_, d) => {
    if (closing || d.reason === 'clean-exit') return;
    // Autosave holds the session, so reloading offers it back.
    win?.reload();
  });
  void win.loadURL(`thk://app/${process.env.THEKA_E2E ? '?e2e' : ''}`);
});
app.on('window-all-closed', () => app.quit());
app.on('quit', () => { closing = true; child?.stdin?.end(); });
