import { build as esbuild } from 'esbuild';
import { build as vite } from 'vite';

const common = { bundle: true, sourcemap: 'linked', logLevel: 'warning', legalComments: 'none' };
await Promise.all([
  vite({ logLevel: 'warn' }).then(() => esbuild({
    // Audio-thread code is bundled separately: worklets cannot load Vite's module graph.
    ...common, entryPoints: { worklet: 'engine/src/worklet.ts', streamer: 'engine/src/streamer.ts' }, outdir: 'dist/renderer/audio', format: 'iife', target: 'chrome140', minify: true,
  })),
  esbuild({ ...common, entryPoints: { main: 'electron/main.ts', preload: 'electron/preload.ts', renderWorker: 'electron/renderWorker.ts' }, outdir: 'dist/electron', outExtension: { '.js': '.cjs' }, format: 'cjs', platform: 'node', target: 'node22', external: ['electron'] }),
]);
