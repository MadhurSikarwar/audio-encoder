"""Compares stems that two versions of the separation made, or makes a recording to compare them with.

Usage: python scripts/compare_stems.py make OUTPUT.f32 [SECONDS]      a synthetic recording: 48 kHz, stereo, 32-bit floats
       python scripts/compare_stems.py compare FOLDER_A FOLDER_B [MIX.f32]
       python scripts/compare_stems.py against SOURCE.f32 FOLDER       what processing did to a recording
Needs numpy. The comparison says how far the stems are apart, how much quieter than the stem that is, how well strokes stand where they were,
and with the recording how well the stems add up to it. "sides" is how much wider or narrower the stereo image got, in dB. It ends with 1 if a difference could be heard.
"""
import sys
from pathlib import Path

import numpy as np

SR = 48000


def recording(seconds: int) -> np.ndarray:
    """Sharp strokes of a dayan, glides of a bayan, a drone and a voice, each at its own place between the speakers."""
    rng = np.random.default_rng(7)
    n = seconds * SR
    out = np.zeros((n, 2))
    t = np.arange(n) / SR

    def put(at: int, x: np.ndarray, pan: float, gain: float) -> None:
        e = min(n, at + len(x))
        out[at:e, 0] += x[: e - at] * gain * np.cos(pan * np.pi / 2)
        out[at:e, 1] += x[: e - at] * gain * np.sin(pan * np.pi / 2)

    beat = SR // 4
    for k in range(n // beat):
        at, d = k * beat + int(rng.integers(-60, 60)) * (k > 0), np.arange(int(0.5 * SR)) / SR
        f = 294 * (1 + 0.002 * rng.standard_normal())
        if k % 4 != 3:  # dayan: a click of less than a millisecond, then tones that are nearly harmonic
            ring = sum(a * np.exp(-d * s) * np.sin(2 * np.pi * f * h * d + p) for h, a, s, p in ((1, 0.5, 9, 0), (2.01, 0.9, 12, 1), (3.0, 0.5, 16, 2), (4.02, 0.3, 22, 0), (5.05, 0.2, 30, 1)))
            put(at, 0.35 * ring + 0.8 * rng.standard_normal(len(d)) * np.exp(-d * 1400), 0.62, 0.45)
        if k % 2 == 0:  # bayan: from 60 to 110 Hz while the hand presses
            d2 = np.arange(int(0.9 * SR)) / SR
            put(at, np.sin(2 * np.pi * np.cumsum(60 + 50 * np.clip(d2 / 0.25, 0, 1) * (k % 4 == 0)) / SR) * np.exp(-d2 * 4.5) * np.minimum(1, d2 * 300), 0.38, 0.6)
    drone = sum(np.sin(2 * np.pi * 147 * h * t * (1 + 0.0004 * h) + h) / h ** 1.2 for h in range(1, 16)) * (0.6 + 0.4 * np.sin(2 * np.pi * 0.31 * t))
    put(0, drone, 0.5, 0.05)
    vib = np.cumsum(220 * 2 ** (np.round(2 * np.sin(2 * np.pi * 0.07 * t)) / 6) * (1 + 0.008 * np.sin(2 * np.pi * 5.3 * t))) / SR
    voice = sum(np.sin(2 * np.pi * vib * h) * np.exp(-((220 * h - c) / 350) ** 2) for h in range(1, 18) for c in (650, 1150, 2700)) * (np.sin(2 * np.pi * 0.19 * t) > -0.2)
    put(0, np.convolve(voice, np.hanning(400) / 200, "same"), 0.5, 0.12)
    return (out * 0.85 / np.abs(out).max()).astype("<f4")


def db(x: float) -> float:
    return 20 * np.log10(max(float(x), 1e-12))


def rms(x: np.ndarray) -> float:
    return float(np.sqrt(np.mean(x.astype(np.float64) ** 2)))


def lag(a: np.ndarray, b: np.ndarray) -> int:
    """How many samples b is later than a."""
    n = min(len(a), 1 << 20)
    f = np.fft.rfft(a[:n], 2 * n), np.fft.rfft(b[:n], 2 * n)
    c = np.fft.irfft(np.conj(f[0]) * f[1])
    k = int(np.argmax(c))
    return k if k < n else k - 2 * n


def edges(x: np.ndarray) -> np.ndarray:
    """How steeply the level rises, millisecond by millisecond."""
    m = np.abs(x[: len(x) // 48 * 48]).reshape(-1, 48).max(1)
    return np.maximum(0, np.diff(m))


def line(name: str, x: np.ndarray, y: np.ndarray) -> float:
    """One line about how y differs from x. Returns how far below x the difference lies."""
    d = rms(x - y)
    m = min(len(x), 1 << 22)
    s = [np.abs(np.fft.rfft(v[:m].mean(1))) ** 2 for v in (x, y)]
    hz = np.fft.rfftfreq(m, 1 / SR)
    band = [10 * np.log10((s[1][k].sum() + 1e-20) / (s[0][k].sum() + 1e-20)) for k in (hz < 120, (hz > 8000) & (hz < 16000))]
    ea, eb = edges(x.mean(1)), edges(y.mean(1))
    same = float(np.dot(ea, eb) / (np.linalg.norm(ea) * np.linalg.norm(eb) + 1e-20))
    side = db(rms(y[:, 0] - y[:, 1])) - db(rms(x[:, 0] - x[:, 1]))
    line.last = (db(d) - db(rms(x)), same, band[0], band[1], side)
    print(f"{name:18} {db(rms(x)):7.1f} {db(d):11.1f} {db(d) - db(rms(x)):9.1f} {db(np.abs(x - y).max()):13.1f} {lag(x.mean(1), y.mean(1)):5d} {same:8.5f} {band[0]:+13.4f} {band[1]:+12.4f} {side:+7.3f}")
    return db(d) - db(rms(x))


HEAD = f"{'':18} {'level':>7} {'difference':>11} {'below it':>9} {'worst sample':>13} {'late':>5} {'strokes':>8} {'below 120 Hz':>13} {'8 to 16 kHz':>12} {'sides':>7}"


def load(f: Path) -> np.ndarray:
    return np.fromfile(f, "<f4").reshape(-1, 2)


def compare(a: Path, b: Path, mix: Path | None) -> int:
    worst, total = -200.0, 0.0
    print(HEAD)
    for f in sorted(a.glob("*.f32")):
        x, y = load(f), load(b / f.name)
        if x.shape != y.shape:
            print(f"{f.stem}: {x.shape} and {y.shape}")
            return 1
        by = line(f.stem, x, y)
        if mix:
            total = total + y.astype(np.float64)
        if db(rms(x)) > -60:
            worst = max(worst, by)
    if mix:
        z = load(mix)
        print(f"together they miss the recording by {db(rms(total - z)) - db(rms(z)):.1f} dB")
    print(f"the largest difference lies {worst:.1f} dB below its sound")
    return int(worst > -60)


# How far below the sound the difference has to lie, in dB. What only passes through has to be the same, and what is compressed as close as it was
# with FFmpeg 8.1.1, which gave -37.6 for AAC, -33.0 for MP3, -24.3 for Opus and -34.1 for 44.1 kHz, where the highest tones are left out.
LIMITS = {"plain": -150, "pieces": -150, "wav24": -110, "flac at 44.1": -32, "mp3 320": -30, "aac 256": -32, "opus 192": -22}


def against(source: Path, folder: Path) -> int:
    """How each file differs from what it was made from, at the same loudness and with the same beginning. Ends with 1 if one of those in LIMITS differs more than it may."""
    z, bad = load(source), 0
    print(HEAD)
    for f in sorted(folder.glob("*.f32")):
        y = load(f)
        n = min(len(y), len(z))
        if abs(len(y) - len(z)) > SR // 5:
            continue  # it is meant to have another length
        k = lag(z[:n].mean(1), y[:n].mean(1))
        x, y = z[max(0, -k) : n - max(0, k)], y[max(0, k) : n - max(0, -k)]
        gain = float((x * y).sum() / (y * y).sum())
        line(f.stem + (f" ({k:+d})" if k else ""), x, y * gain)
        if f.stem in LIMITS:
            below, strokes, low, high, sides = line.last
            ok = below <= LIMITS[f.stem] and strokes > 0.985 and abs(low) < 0.1 and abs(high) < 0.3 and abs(sides) < 0.1 and abs(k) < 2 and abs(db(gain)) < 0.1
            print(f"::{'notice' if ok else 'error'} title=sound::{f.stem}: {below:.1f} dB below, strokes {strokes:.5f}, below 120 Hz {low:+.3f} dB, 8 to 16 kHz {high:+.3f} dB, sides {sides:+.3f} dB, {k:+d} samples late, gain {-db(gain):+.3f} dB")
            bad += not ok
    return int(bad > 0)


if __name__ == "__main__":
    if sys.argv[1:2] == ["make"]:
        recording(int(sys.argv[3]) if len(sys.argv) > 3 else 60).tofile(sys.argv[2])
    elif sys.argv[1] == "against":
        sys.exit(against(Path(sys.argv[2]), Path(sys.argv[3])))
    else:
        sys.exit(compare(Path(sys.argv[2]), Path(sys.argv[3]), Path(sys.argv[4]) if len(sys.argv) > 4 else None))
