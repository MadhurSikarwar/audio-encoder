# VST3 plugins: what protects Yosegi from them, and how they move out of it

A plugin is somebody else's program that runs inside a host. This page says what Yosegi does today when one is faulty, what it does not do yet, and how the rest is to be built.

## Today

| Moment | What happens | Where the plugin runs |
| --- | --- | --- |
| Searching for plugins | A second, hidden Yosegi looks at each file, up to four at once, with 60 seconds for each. One that crashes or does not answer is left out and named. | Outside |
| First start with given settings | The hidden Yosegi starts the plugin, gives it the settings, plays a second of noise and a note, resets it and asks for its settings. Only what survives that is started in Yosegi. | Outside |
| Adding one from the menu | The same trial, unless this version of the plugin has passed it before. The window waits for it, as it does for the start itself. | Outside |
| Opening a project | All its plugins are tried out like that before the project appears, with the settings from the project. Settings that came out of a running plugin on this computer need no trial. | Outside |
| Real start | Guarded: a fault ends in a message. | Inside |
| Playing, recording, exporting | Every call is guarded. A plugin that fails is never called again. The engine takes the path it uses for a switched off effect, which has the same delay, so nothing shifts. | Inside |
| A plugin that hangs | After four seconds it is said. The window goes on, the project can be saved with the settings the plugin had last, and Yosegi can be closed. There is no sound until then. | Inside |
| Settings and window | Guarded. Of a plugin that has failed, the last good settings are saved. | Inside |

The hidden Yosegi is `Yosegi.exe --look-at-plugin QUESTION.xml`. It runs in a job object, so everything it starts ends with it.

### What that does not cover

- **A plugin can still damage memory that is not its own** and go on without a fault. Yosegi then fails later, somewhere else. The recovery copy, written every five seconds after a change, is what is left.
- After a fault Yosegi goes on with whatever the plugin left behind. That is good enough to save the project, and the message says to start again.
- A stack overflow is not caught, and neither is a plugin that ends the process on purpose.
- A plugin that hangs holds the thread of the sound card.
- **None of this is a sandbox.** Inside or outside, a plugin has the rights of the user. That is why Yosegi only runs plugins that somebody let it find on this computer, and never a file that a project points at.

The tests are in the group `faulty` of `yosegi_window_tests`. The test plugin crashes while it is loaded, given settings and played, and hangs, when it is told to.

## The aim: every plugin in a process of its own

### Shape

```
Yosegi.exe                                   Yosegi.exe --plugin-host
  audio thread ── Remote (a Processor) ─┐      sound thread ── plugin.processBlock
                                        ├─ shared memory: sound, notes, curves, state of each block
                                        ├─ two events: "asked" and "done"
  message thread ── control pipe ───────┘      message thread ── start, settings, window
  watch thread ── process handle, times
```

- **One process for each plugin** by default. A setting can put all of one maker into one process, for those that share a licence dialog or much memory.
- `Remote` is another `Processor`, made by `Plugins::create`. The engine does not change. That is what makes the move possible in small steps.

### Sound

- A block of shared memory per plugin, made by Yosegi without a name and handed over as an inherited handle. It holds a version, sizes, two channels in and out for up to `kBlock` frames, 1024 notes, 256 changes of parameters, a counter of what was asked and one of what is done.
- The audio thread writes the block, raises the counter, sets `asked` and waits for `done`. The host does the reverse. Both threads register with MMCSS as "Pro Audio".
- Nothing is allocated or locked on the way. Counters and sizes that come from the other side are checked against their limits, because a faulty plugin can write anywhere in its own process.

**Waiting is affordable.** `scripts/bench/plugin-roundtrip.cpp`, measured on 2026-12-26 on the development computer (12 threads, Windows 11), one block of 128 frames every 2.67 ms, 7499 blocks:

| | median | 99 % | 99.9 % | longest |
| --- | --- | --- | --- | --- |
| Quiet computer | 0.042 ms | 0.133 ms | 0.266 ms | 0.436 ms |
| 12 busy threads | 0.016 ms | 0.043 ms | 0.064 ms | 0.265 ms |

So a plugin costs 2 to 5 % of a block more in most cases. Several plugins in a row on one track are better served in one trip, which is step 5. Where a block has to be handed over anyway, a pipeline with one block of delay (2.67 ms) is the alternative. It is not the default, because it adds delay to monitoring.

### Time limits

| | Playing | Exporting |
| --- | --- | --- |
| A block is late after | half the time of the device's block | 10 s |
| What is heard then | the delayed dry sound, without a click | nothing: the export stops with the name of the plugin |
| The plugin is given up after | 50 late blocks in a row, or when its process ends | its process ends |

An answer that comes late is recognised by its counter and dropped.

### When it dies

1. The watch thread waits on the process handle and learns of it at once, also while nothing plays.
2. The audio thread sees a flag and plays the dry sound with the same delay. The delay that the engine knows does not change.
3. The message thread starts the process again with the last good settings, at most three times in ten minutes. After that it stays off until somebody presses "Start again".
4. The last good settings are fetched whenever the plugin says that something has changed, at most once a second, and before each save.

### Delay

The host says how many samples of delay the plugin has when it starts, and again when that changes. Yosegi then builds a new plan, as it does today, which fades from one to the other.

### Windows

The window of a plugin already is a window of its own and not a part of Yosegi's. The host process opens it. Yosegi passes its own window as the owner, so that the plugin stays in front of it. Keys that the plugin does not use go back over the control pipe.

### Control pipe

Messages with a length before them, at most 64 MB (the limit for settings today), read on a thread of their own and never on the audio thread: `start`, `started {delay, channels, parameters}`, `settings`, `changed`, `open window`, `close window`, `rate`, `end`. Every question has a time limit. A message that breaks the rules ends the process.

### Security

The process starts in a job object with a limit for memory, without the right to start others, and with only the handles it needs. Taking rights away from it (a low integrity level or an AppContainer) breaks the licence checks and sample folders of many plugins, so it stays an option for later and is not promised.

## Steps

Each step is of use by itself and can be taken back.

1. **Done.** Search and trial outside, guards inside, tests with a plugin that fails.
2. `Remote` and the host, for effects, behind a setting that is off. Done when a mix with it is the same to the last bit as without it, the race test has no reports, and the 99.9 % time of a block with ten plugins stays under a quarter of the block.
3. Windows, settings, delay and curves over the control pipe. Done when all tests of the group `plugins` pass both ways.
4. Death and restart, with the tests of the group `faulty` for both ways. Then on by default, with the old way as the setting.
5. Instruments, several plugins in one trip, and one process for each maker.
6. The old way goes, and with it the guards.

What would stop it: a plugin that needs its host's process (some with their own shared engine) runs the old way through a list of exceptions. The benchmark has to be repeated on a slow laptop on battery before step 4, because nothing here shows how that behaves.
