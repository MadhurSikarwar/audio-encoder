# What happens to sound on its way through Yosegi

`yosegi_tests fidelity` sends sound through every way that Yosegi has and compares what comes out with what went in. This page says what is measured, what is allowed, and why. The numbers were measured on 2026-12-26.

## The material

- **Made here**, so that everybody gets the same: dayan-like strokes with a sharp attack and five partials (40 in 8 seconds), a bayan whose bass glides up, a tanpura with 28 partials on each string and a slightly wider right side, all three together, and a sweep from 20 Hz to 21 kHz.
- **Your own**: `YOSEGI_FIXTURES` names files or folders, separated by semicolons. Twenty seconds from the middle of each are used. They are only read, and nothing of them is kept. The table below includes eight recordings of the owner of this project: five raw or finished tabla videos, a mastered mix, a lehra and a backing track. They are not in the repository.

## The ruler

| Measure | How |
|---|---|
| Shift | Both sounds are moved against each other until their slopes differ least |
| Noise and SNR | What is left after subtracting one from the other. SNR counts only up to the frequency that is named |
| Bands | The loudness of each third of an octave from 30 Hz up. The one that differs most counts |
| Strokes | Each one is moved for itself until it fits best, to a part of a sample. Its peak is compared too |
| Balance and width | Left against right, and sides against middle |
| Loudness and true peak | The meter of BS.1770 that the program shows, and `FinePeak` |

## Results

The worst case of the synthetic material and the eight recordings:

| Way | Allowed | Measured |
|---|---|---|
| A mix without effects | the same bits | the same bits |
| Playing against exporting, with six effects, for blocks of 64, 480, 2048 and any size | −110 dBFS | the same bits |
| WAV, 32 bits | the same bits | the same bits |
| WAV and FLAC, 24 bits | noise of −140 dBFS | −144.5 dBFS |
| WAV, 16 bits | noise of −96 dBFS | −96.3 dBFS. That is what dither of this kind has to leave |
| 44.1 kHz and back | SNR 80 dB up to 19 kHz, strokes 0.01 ms | more than 100 dB, and 86.7 dB for the sweep. Strokes 0.000 ms, bands 0.001 dB |
| 96 kHz and back | SNR 90 dB up to 19 kHz, strokes 0.01 ms | more than 150 dB, strokes 0.000 ms |
| MP3 with 320, AAC and Opus with 256 kbit/s | shift 0, strokes 0.1 ms, loudness 0.1 LU, bands 0.5 dB | shift 0, strokes 0.010 ms, loudness 0.058 LU, bands 0.11 dB |
| A painted edit of −40 dB | nothing changes outside its time, 0.3 dB an octave away, no step at its ends above −50 dBFS | no sample changed, 0.00 dB, steps below −110 dBFS |
| A strict ceiling of −1 dBTP at −12 LUFS | −0.95 dBTP | −0.98 dBTP |
| Strokes after stretching to 0.8 and 1.25 times and shifting by +2 and −3 semitones | on average 1.5 ms, for the synthetic dayan | 0.42 ms. On the recordings 0.4 to 2.0 ms. A drone has no strokes to speak of |
| Loudness after the same | +0.5 to −1.5 LU, for a drone −2.5 | +0.30 to −1.35 LU, for the drone −2.28 |

What the numbers do not say: **whether something sounds good.** Noise below −140 dBFS cannot be heard, and that settles those rows. For lossy formats and for stretching it settles nothing. There the table only says that nothing comes early or late, gets louder, or moves to the side.

## Why the limits are what they are

- **Peaks above full scale.** Decoded AAC and MP3 files often go above 0 dBFS. A format with whole numbers has to cut that off. Yosegi counts these samples and says so with the result. The recordings are turned down before they are compared, because this is no question of fidelity.
- **The sweep at 44.1 kHz** passes the edge of the filter while it is being measured, so some of what is cut off counts as an error below the edge. The filter lets everything pass up to 20.1 kHz.
- **The peak of a stroke** may change by up to 1.5 dB when the rate changes, because an attack that reaches above 20 kHz loses that part. Its time does not change.
- **Opus** takes away everything below about 3 Hz. That moves deep tones by some samples without moving anything else, so time is measured with the slope of the sound, where the highs count.
- **Bands far below the loudest one** are left to the encoder: 30 dB for lossy formats, 60 dB for everything else.

## Two meters for the true peak

FFmpeg's meter looks at four points per sample and rounds to 0.1 dB. `FinePeak` looks at eight through a filter of 128 taps. On all material they differ by less than 1 dB, and FFmpeg never shows more than 0.15 dB above ours. The strict ceiling uses the higher of our two meters, with a tolerance of 0.05 dB. Another program may therefore show up to about 0.1 dB more than the ceiling, most of it from rounding.

## Known weakness: stretched sound is a little quieter

The sustained part of a stretched sound is put together from overlapping pieces. Where their phases do not agree, some level is lost: 0.1 to 1.35 LU on real recordings, 2.3 LU on a tanpura-like drone. The sides lose up to 1 dB more than the middle. This has always been so. The test keeps it from getting worse.

It could be made up for by measuring each octave of the result against the original and raising it slowly. That would change how stretched clips sound in existing projects, so it needs a version number in the clip and should not come along with other work.
