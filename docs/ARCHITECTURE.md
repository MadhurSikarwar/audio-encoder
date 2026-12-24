# How Yosegi works

Yosegi is one native C++20 program built with JUCE 9. There is no browser, web server or network connection. Two other programs are started when needed: FFmpeg, to read and write files, and a Python script that runs the Demucs network.

## Layers

`src/core` knows nothing about windows and is tested on its own. `src/app` is the interface.

- **Model** (`Model.h`): the project as plain values. Positions are whole frames at the project's sample rate. Tracks are shared and never changed once published, so undo keeps old projects at almost no cost.
- **Engine** (`Engine.h`): turns a project into a plan, the order in which strips run, and hands it to the audio thread through one atomic pointer. The audio thread never waits for another thread.
- **Render** (`Render.h`): the same engine without a sound card, for export and analysis. What you hear is what you export.
- **Session** (`Session.h`): the open project, undo, jobs, and every action the interface offers.

## Signal path

```
clips -> input gain -> effects -> fader and pan -> bus or master -> effects -> fader -> meters -> output
                               \-> sends, before or after the fader /
```

- Every effect reports its delay. Each input of a strip is delayed to match the slowest, including sidechains, so parallel paths stay aligned to the sample.
- Bypassing an effect fades to a copy with the same delay, so nothing clicks or shifts. "Original" does this for all effects at once.
- Audio is read from cached 32-bit float files mapped into memory. A second thread touches the coming seconds so the audio thread does not wait for the disk.

## Audio files

Each imported file is decoded once to the project's rate and cached by its content. Speed, pitch, reversal and spectral edits are rendered to further cached files, so playback never does heavy work. The cache lives in `%USERPROFILE%\.yosegi` and is rebuilt from the originals if it is deleted.

- **Time stretching** splits the sound into sustained and percussive layers. Attacks are copied unchanged to their new time, and the sustained layer runs through a phase-locked vocoder between them.
- **Spectral editing** adds only the difference inside the chosen region, so audio outside its time range stays bit-identical.
- **Export** converts from floating point once: sample rate, then dither, then the encoder. A loudness target is reached by measuring, limiting and measuring again.

## Recording

A take starts at the timeline frame that was leaving the engine, minus the sound card's output and input delay. The window tests check this with a simulated card that plays into its own microphone.

## Threads

| Thread | Work |
|---|---|
| Message | Interface, and all changes to the project |
| Audio | `Audio::render`, called by the sound card |
| Read-ahead | Keeps upcoming audio in memory |
| Jobs | Import, rendering, analysis and export. Separation has its own lane, one at a time |
