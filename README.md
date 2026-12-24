# Yosegi

A native Windows app for recording, editing, mixing and mastering audio. It is named after *yosegi*, the Japanese craft of fitting small pieces of different woods into one pattern.

It handles songs, vocals, drums, podcasts and instrument covers alike, and everything runs on your own computer.

## What it does

- **Import** MP3, WAV, FLAC, AAC, M4A, OGG, Opus, AIFF and WMA, and the sound of MP4, MOV, MKV, AVI and WebM videos.
- **Edit** on a multitrack timeline: trim, split, fades, speed, pitch, reverse, automation, markers, tempo and beat detection, and lining up two recordings of the same thing.
- **Record** on armed tracks. Takes land exactly where they were played.
- **Separate** a song into vocals, drums, bass, guitar, piano and the rest with the Demucs neural network, on an NVIDIA graphics card or the processor.
- **See** sound in a spectrogram, and lower, raise or remove any region of time and pitch.
- **Mix** with 17 effects, buses, sends, sidechains and your own VST3 plugins, all kept in time with each other. Compare with the original at any moment.
- **Master** with loudness, true-peak and spectrum metering.
- **Export** WAV, FLAC, MP3, AAC, Opus, or a video with a still picture, at a loudness you choose, with tags and artwork.

Projects are saved as `.yosegi` files. Your recordings are never changed, and a recovery copy is written every few seconds while you work.

## Build and run

You need Windows 10 or 11, [FFmpeg](https://ffmpeg.org) on PATH, and the Visual Studio 2022 C++ build tools. JUCE is downloaded during the first build.

```powershell
powershell -ExecutionPolicy Bypass -File scripts\setup.ps1
```

```powershell
scripts\build.cmd Yosegi
```

```powershell
powershell -ExecutionPolicy Bypass -File scripts\install.ps1
```

The last step copies the app to `Apps\Yosegi` in your user folder and adds shortcuts. `install.ps1 -Remove` undoes it.

## Tests

```powershell
scripts\build.cmd yosegi_tests yosegi_window_tests
```

`yosegi_tests` checks the engine: effects against their theory and FFmpeg's meters, timing to the sample, every import and export format, and separation. `yosegi_window_tests` drives the real interface with a simulated sound card, and leaves pictures in `window-output`.

## Where things are

| Folder | Contents |
|---|---|
| `src/core` | Engine, effects, audio files, analysis, export. No interface code. |
| `src/app` | The window: timeline, mixer, spectrogram, effects, dialogs |
| `helper` | The Python script that runs Demucs |
| `tests` | Engine tests, window tests and a small test plugin |
| `docs` | How it works inside |

## Licences

Yosegi uses [JUCE](https://juce.com) under the AGPLv3, so anyone who shares a built copy must also offer its source under compatible terms. Demucs is MIT-licensed, FFmpeg is a separate program, and the IBM Plex typeface is under the SIL Open Font License.
