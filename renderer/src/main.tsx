import { createRoot } from 'react-dom/client';
import * as actions from './actions';
import { connect, get, initRenders } from './api';
import { initAudio, live } from './audio';
import { set, useStore } from './store';
import './styles.css';
import { App } from './ui/App';

initRenders(); initAudio(); actions.initAutosave();
connect(
  (j) => set((s) => { const jobs = { ...s.jobs, [j.id]: j }; if (j.state !== 'running' && j.state !== 'queued') delete jobs[j.id]; return { jobs }; }),
  (ok, error) => { set({ service: { ok, error } }); if (ok && !useStore.getState().path && !useStore.getState().project.tracks.length) get<unknown[]>('/autosave').then((a) => { if (a.length) set({ dialog: 'recover' }); }).catch(() => {}); },
);
window.theka.onCloseRequest(() => void actions.requestClose());
window.theka.onOpenFile((p) => void actions.openProject(p));
// Lets the end-to-end test read state; the test still drives everything through the interface.
if (location.search === '?e2e') Object.assign(window, { e2e: { S: useStore.getState, live } });
createRoot(document.getElementById('root')!).render(<App />);
