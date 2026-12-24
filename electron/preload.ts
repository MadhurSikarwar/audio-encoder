import { contextBridge, ipcRenderer, webUtils } from 'electron';
import type { ThekaBridge } from '../shared/ipc';

const bridge: ThekaBridge = {
  backend: () => ipcRenderer.invoke('backend'),
  onBackend: (fn) => void ipcRenderer.on('backend', (_, s) => fn(s)),
  dialog: (kind, opts) => ipcRenderer.invoke('dialog', kind, opts),
  pathFor: (f) => webUtils.getPathForFile(f),
  render: (id, req) => ipcRenderer.invoke('render', id, req),
  cancelRender: (id) => ipcRenderer.send('render:cancel', id),
  dropRender: (path) => ipcRenderer.send('render:drop', path),
  onRenderProgress: (fn) => void ipcRenderer.on('render:progress', (_, id, p) => fn(id, p)),
  reveal: (p) => ipcRenderer.send('reveal', p),
  setTitle: (t) => ipcRenderer.send('title', t),
  onCloseRequest: (fn) => void ipcRenderer.on('close-request', fn),
  confirmClose: () => ipcRenderer.send('close-confirmed'),
  onOpenFile: (fn) => void ipcRenderer.on('open-file', (_, p) => fn(p)),
};
contextBridge.exposeInMainWorld('theka', bridge);
