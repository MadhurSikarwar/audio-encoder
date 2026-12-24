/// <reference lib="webworker" />
/** Dedicated worker between disk and the audio thread, so UI work cannot delay a chunk. */
interface Req { key: string; path: string; channels: number; start: number; frames: number }

self.onmessage = (e: MessageEvent<{ port: MessagePort }>) => {
  const port = e.data.port, queue: Req[] = []; let active = 0;
  const pump = () => {
    while (active < 6 && queue.length) { active++; void load(queue.shift()!).finally(() => { active--; pump(); }); }
  };
  const load = async (r: Req) => {
    try {
      const q = new URLSearchParams({ path: r.path, start: String(r.start * r.channels * 4), bytes: String(r.frames * r.channels * 4) });
      const res = await fetch(`/pcm?${q}`); if (!res.ok) throw new Error(String(res.status));
      const x = new Float32Array(await res.arrayBuffer()), n = x.length / r.channels, L = new Float32Array(n);
      let R = L;
      if (r.channels === 2) { R = new Float32Array(n); for (let i = 0; i < n; i++) { L[i] = x[2 * i]; R[i] = x[2 * i + 1]; } } else L.set(x);
      if (r.channels === 1) R = L.slice();
      port.postMessage({ key: r.key, L, R }, [L.buffer, R.buffer]);
    } catch { port.postMessage({ key: r.key }); }
  };
  port.onmessage = (m: MessageEvent<Req>) => { queue.push(m.data); pump(); };
};
