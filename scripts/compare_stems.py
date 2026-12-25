"""Compares stems that two versions of the separation made, or makes a recording to compare them with.

Usage: python scripts/compare_stems.py make OUTPUT.f32 [SECONDS]      a synthetic recording: 48 kHz, stereo, 32-bit floats
       python scripts/compare_stems.py compare FOLDER_A FOLDER_B [MIX.f32]
Needs numpy. The comparison says how far the stems are apart, how much quieter than the stem that is, how well strokes stand where they were,
and with the recording how well the stems add up to it. It ends with 1 if a difference could be heard.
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


def compare(a: Path, b: Path, mix: Path | None) -> int:
    worst = -200.0
    total = 0
    print(f"{'stem':8} {'level':>7} {'difference':>11} {'below it':>9} {'worst sample':>13} {'late':>5} {'strokes':>8} {'below 120 Hz':>13} {'above 8 kHz':>12}")
    for f in sorted(a.glob("*.f32")):
        x, y = (np.fromfile(p / f.name, "<f4").reshape(-1, 2) for p in (a, b))
        if x.shape != y.shape:
            print(f"{f.stem}: {x.shape} and {y.shape}")
            return 1
        total = total + y.astype(np.float64)
        d = rms(x - y)
        m = min(len(x), 1 << 22)
        s = [np.abs(np.fft.rfft(v[:m].mean(1))) ** 2 for v in (x, y)]
        hz = np.fft.rfftfreq(m, 1 / SR)
        band = [10 * np.log10((s[1][k].sum() + 1e-20) / (s[0][k].sum() + 1e-20)) for k in (hz < 120, hz > 8000)]
        ea, eb = edges(x.mean(1)), edges(y.mean(1))
        same = float(np.dot(ea, eb) / (np.linalg.norm(ea) * np.linalg.norm(eb) + 1e-20))
        if db(rms(x)) > -60:
            worst = max(worst, db(d) - db(rms(x)))
        print(f"{f.stem:8} {db(rms(x)):7.1f} {db(d):11.1f} {db(d) - db(rms(x)):9.1f} {db(np.abs(x - y).max()):13.1f} {lag(x.mean(1), y.mean(1)):5d} {same:8.5f} {band[0]:+13.4f} {band[1]:+12.4f}")
    if mix:
        z = np.fromfile(mix, "<f4").reshape(-1, 2)
        print(f"together they miss the recording by {db(rms(total - z)) - db(rms(z)):.1f} dB")
    print(f"the largest difference lies {worst:.1f} dB below its stem")
    return int(worst > -60)


if __name__ == "__main__":
    if sys.argv[1:2] == ["make"]:
        recording(int(sys.argv[3]) if len(sys.argv) > 3 else 60).tofile(sys.argv[2])
    else:
        sys.exit(compare(Path(sys.argv[2]), Path(sys.argv[3]), Path(sys.argv[4]) if len(sys.argv) > 4 else None))
