# Theka: architecture

Theka (a *theka* is the basic stroke pattern of a tal) is a local-first desktop application for
producing tabla covers: multitrack editor, spectral analyser, mixer, stem separator and encoder.

## 1. System architecture

```
┌────────────────────────── Electron ───────────────────────────────┐
│ Renderer (React)                                                  │
│   project store ──snapshot──► AudioWorklet ◄──PCM chunks── Stream │
│   timeline / spectrogram / EQ / mixer   (mix engine)       Worker │
│        │ IPC                                                  │   │
│ Main process ── thk://pcm range reads ◄───────────────────────┘   │
│   │         └── render worker thread (same mix engine, offline)   │
└───┼───────────────────────────────────────────────────────────────┘
    │ spawn + token              ▲ HTTP + WebSocket (127.0.0.1 only)
    ▼                            │
  Python service: FFmpeg import/export, STFT, spectral repair, time-stretch,
                  sync/beat analysis, SQLite, project files
    └── separation subprocess: PyTorch + Demucs (CUDA or CPU)
```

Four execution domains, ordered by how much a delay hurts:

| Domain | Work | Why it is isolated |
|---|---|---|
| AudioWorklet thread | mixing, effects, metering | 2.7 ms deadline; never waits for disk, Python or React |
| Stream worker | moves PCM chunks from disk to the worklet | UI jank cannot starve playback |
| Render worker thread | bounces for export, track/master spectrograms, loudness | long CPU work outside the UI |
| Python + separation subprocess | decode, encode, STFT, stretch, Demucs | killable; a crash cannot take the editor down |

**One mix engine.** `engine/` is dependency-free TypeScript running unchanged in the AudioWorklet
(preview) and in a Node worker thread (export). What you hear is what is exported, and the unit tests
exercise the same code the speakers do. Doing the mix in Python would need a second implementation of
every effect, plus a garbage-collected interpreter lock on the audio path.

## 2. Technology justification

| Choice | Reason | Alternative rejected |
|---|---|---|
| Electron + React + TypeScript | Requested; worklet, WebGL2 and Node threads in one runtime | – |
| TypeScript DSP in AudioWorklet | Shared with offline render, testable in Node | Python/sounddevice: GIL jitter. WebAudio built-in nodes: not sample-identical offline, no PDC |
| `thk://` protocol for PCM | Range reads straight from cache files, bypassing Python | HTTP via Python: playback would stall during heavy jobs |
| FastAPI + WebSocket | Requested; typed endpoints, streaming job progress | – |
| FFmpeg subprocesses | Broadest codec support; killable for cancel | – |
| Rubber Band (via pedalboard) offline mode | Two-pass stretch keeps percussive transients and exact length | phase vocoder smears tabla strokes |
| soxr VHQ | Transparent sample-rate conversion | linear/polyphase defaults |
| Demucs v4 (`htdemucs`, `_ft`, `_6s`) | Actual learned separation; 6-stem model adds guitar and piano | EQ filtering: cannot isolate overlapping instruments |
| SQLite + JSON project file | Index/caches/presets in DB; portable, diffable project | binary project format |

GTX 1660 Ti note: separation runs in FP32. 16-series cards are known to give NaNs in half precision.

## 3. Directory structure

```
shared/      data model, effect definitions, presets (used by every TS part)
engine/      DSP + mix graph + loudness + offline render, worklet entry, tests
electron/    main process, preload bridge, render worker thread
renderer/    React UI: timeline, spectrogram (WebGL2), EQ, mixer, inspector, dialogs
backend/     Python package `theka` and its tests
scripts/     setup, build, end-to-end test
docs/        this document
```

Runtime data lives in `%USERPROFILE%\.theka`, outside the synced project folder:
`venv/`, `cache/` (decoded PCM, peaks, spectrograms, rendered variants), `stems/`, `autosave/`, `theka.db`.

## 4. Signal pipeline

```
original file (never modified)
  └─ FFmpeg decode, soxr if rate differs ─► base PCM (float32, project rate)
       └─ spectral edits (STFT region gain) ─► speed / pitch ─► clip source PCM
            └─ clip: offset, gain, fades
 track:  Σ clips ─► input gain ─► effect chain ─► latency compensation ─► volume/pan (+automation) ─► mute/solo
 master: Σ tracks ─► effect chain ─► master volume ─► meters (peak, RMS, LUFS, true peak) ─► output
 export: same graph offline ─► optional loudness gain + true-peak limiter ─► soxr ─► TPDF dither ─► encoder
```

* **Timeline positions are integer frames** at the project rate. Nothing is stored in seconds.
* **Non-destructive**: spectral edits, speed and pitch form a *recipe* on the clip. The result is a cache
  entry keyed by the recipe hash; deleting the cache loses nothing.
* **Spectral edits** compute `y = x + ISTFT((G−1)·STFT(x))`, so samples outside the region are untouched.
* **Latency compensation**: every processor reports its latency; shorter tracks are delayed to match and
  offline renders drop the total. Bypass is a latency-matched crossfade, so toggling never shifts timing.
* **Buffer underrun policy**: if any chunk is missing, the whole transport waits. Tracks never drift apart.
* **A/B**: "A" crossfades every effect to its delayed dry signal and plays the unedited clip source.

## 5. Data model

See `shared/model.ts`. In short:

```
Project  { id, name, sampleRate, media{}, tracks[], master, markers[], loop, tempo, exportSettings }
Media    { id, name, originalPath, hash, kind: audio|video|stem, source: SourceRef, format info, stem? }
Track    { id, name, color, inputGainDb, volumeDb, pan, mute, solo, effects[], clips[], automation{volume,pan} }
Clip     { id, mediaId, start, offset, length, gainDb, fadeIn, fadeOut, speed, preservePitch, semitones,
           spectralEdits[], source: SourceRef, dry: SourceRef }
Effect   { id, type, bypass, params{}, bands?[], profile?[] }
SourceRef{ path, frames, channels }
```

SQLite tables: `media` (content hash → decoded PCM), `variants` (recipe hash → PCM), `stems`,
`presets`, `recent_projects`, `autosaves`.

## 6. Roadmap and exit criteria

| Phase | Scope | Verified by |
|---|---|---|
| 1 | Mix engine, effects, PDC, loudness | Null, frequency-response and latency tests; LUFS vs. FFmpeg |
| 2 | Import, peaks, export, projects, job system | Round-trip decode of every format; cancel tests |
| 3 | Electron shell, streaming playback, timeline, mixer | Driving the real app |
| 4 | Spectrogram, EQ graph, spectral edits | Tone placement and region attenuation measured on real output |
| 5 | Demucs separation | Real model run on CUDA and CPU, stem sum vs. mix |
| 6 | Tabla tools, presets, sync, autosave, recovery | End-to-end script |
