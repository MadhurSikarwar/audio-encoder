"""STFT analysis and time-frequency editing."""
import hashlib
import json
import shutil
from pathlib import Path

import numpy as np
from scipy import fft as sfft
from scipy.signal import get_window

from . import config
from .jobs import Job, UserError
from .pcm import atomic_path, open_pcm, read_range, source_ref

WINDOWS = {"hann": "hann", "hamming": "hamming", "blackman": "blackman", "blackmanharris": "blackmanharris", "kaiser": ("kaiser", 9.0), "rect": "boxcar"}
MAX_COLS = 8192


def spectrogram(ref: dict, start: int, end: int, cols: int, fft: int, hop: int, window: str, channel: str = "mix") -> tuple[np.ndarray, dict]:
    """dBFS matrix [cols, bins], float16; a full-scale sine reads 0 dB.

    When more analysis frames than columns exist, each column keeps the maximum, so short strokes stay visible at any zoom.
    """
    if fft & (fft - 1) or not 128 <= fft <= 32768:
        raise UserError("FFT size must be a power of two between 128 and 32768")
    if window not in WINDOWS:
        raise UserError(f"Unknown window {window}")
    hop, cols = max(1, hop), max(1, min(cols, MAX_COLS))
    mm = open_pcm(ref["path"], ref["channels"])
    start, end = max(0, start), min(max(end, start + 1), len(mm))
    n = max(1, -(-(end - start) // hop))
    group = max(1, -(-n // cols))
    n_cols = -(-n // group)
    w = get_window(WINDOWS[window], fft).astype(np.float32)
    scale, bins = 2.0 / w.sum(), fft // 2 + 1
    out = np.empty((n_cols, bins), dtype=np.float16)
    batch = max(1, (1 << 21) // fft // group) * group
    for a in range(0, n, batch):
        b = min(n, a + batch)
        lo = start + a * hop - fft // 2
        x = read_range(mm, lo, lo + (b - a - 1) * hop + fft)
        if x.shape[1] == 1 or channel == "left":
            m = x[:, 0]
        elif channel == "right":
            m = x[:, 1]
        elif channel == "side":
            m = (x[:, 0] - x[:, 1]) * 0.5
        else:
            m = (x[:, 0] + x[:, 1]) * 0.5
        frames = np.lib.stride_tricks.sliding_window_view(m, fft)[::hop] * w
        X = sfft.rfft(frames, axis=1, workers=4)
        p = X.real ** 2 + X.imag ** 2
        if group > 1:
            p = np.maximum.reduceat(p, np.arange(0, len(p), group), axis=0)
        out[a // group:a // group + len(p)] = 10 * np.log10(p * scale * scale + 1e-16)
    return out, {"cols": n_cols, "bins": bins, "start": start, "framesPerCol": hop * group}


def cached_spectrogram(ref: dict, **kw) -> tuple[bytes, dict]:
    st = Path(ref["path"]).stat()
    key = hashlib.blake2b(json.dumps([ref["path"], st.st_size, st.st_mtime_ns, kw], sort_keys=True).encode(), digest_size=12).hexdigest()
    f, meta = config.SPECTRA / f"{key}.f16", config.SPECTRA / f"{key}.json"
    if f.exists() and meta.exists():
        return f.read_bytes(), json.loads(meta.read_text())
    m, info = spectrogram(ref, **kw)
    data = m.tobytes()
    with atomic_path(f) as t:
        t.write_bytes(data)
    with atomic_path(meta) as t:
        t.write_text(json.dumps(info))
    return data, info


def apply_edit(src: np.ndarray, dst: np.ndarray, sr: int, edit: dict, job: Job | None = None) -> None:
    """dst = src + ISTFT((G - 1) * STFT(src)) inside the region; every sample outside it is left as is."""
    N = int(np.clip(edit["fftSize"], 512, 8192))
    N = 1 << int(round(np.log2(N)))
    hop, total = N // 4, len(src)
    a, b = max(0, int(edit["start"])), min(total, int(edit["end"]))
    if b <= a:
        return
    g = 0.0 if edit["gainDb"] <= -96 else 10 ** (edit["gainDb"] / 20)
    f = np.arange(N // 2 + 1) * sr / N
    soft = 1.5 * sr / N
    lo, hi = edit["low"], edit["high"]
    up = np.clip((f - (lo - soft)) / soft, 0, 1) if lo > soft else np.ones_like(f)
    dn = np.clip(((hi + soft) - f) / soft, 0, 1) if hi < sr / 2 - soft else np.ones_like(f)
    mask = ((g - 1) * (0.5 - 0.5 * np.cos(np.pi * up)) * (0.5 - 0.5 * np.cos(np.pi * dn))).astype(np.float32)[None, :, None]
    w = get_window("hann", N).astype(np.float32)[None, :, None]
    ramp = min(int(0.004 * sr), (b - a) // 2)
    env = 0.5 - 0.5 * np.cos(np.pi * (np.arange(ramp) + 0.5) / max(1, ramp))
    step = 1 << 17
    for s in range(a, b, step):
        e = min(b, s + step)
        # Whole frames that touch [s, e) on a grid anchored at the region start, so block joins match exactly.
        k0, k1 = (s - a - N) // hop + 1, (e - a - 1) // hop + 1
        base = a + k0 * hop
        x = read_range(src, base, base + (k1 - k0 - 1) * hop + N)
        fr = np.lib.stride_tricks.sliding_window_view(x, N, axis=0)[::hop].transpose(0, 2, 1) * w
        d = sfft.irfft(sfft.rfft(fr, axis=1, workers=4) * mask, n=N, axis=1, workers=4) * w
        acc = np.zeros_like(x)
        for i in range(len(d)):
            acc[i * hop:i * hop + N] += d[i]
        delta = acc[s - base:e - base] / 1.5  # sum of squared Hann at 75% overlap
        t = np.arange(s, e)
        if ramp:
            head, tail = t - a < ramp, b - 1 - t < ramp
            delta[head] *= env[(t - a)[head], None]
            delta[tail] *= env[(b - 1 - t)[tail], None]
        dst[s:e] += delta.astype(np.float32)
        if job:
            job.check()


def render_edits(ref: dict, edits: list[dict], sr: int, job: Job) -> dict:
    if not edits:
        return ref
    core = [{k: e[k] for k in ("start", "end", "low", "high", "gainDb", "fftSize")} for e in edits]
    key = hashlib.blake2b(json.dumps(["edit1", ref["path"], sr, core], sort_keys=True).encode(), digest_size=16).hexdigest()
    out = config.VARIANTS / f"{key}.f32"
    if not out.exists():
        with atomic_path(out) as tmp:
            shutil.copyfile(ref["path"], tmp)
            dst = open_pcm(tmp, ref["channels"], "r+")
            for i, e in enumerate(core):
                # Later edits read the result of earlier ones, as they appear on screen.
                a, b = max(0, int(e["start"]) - 16384), min(len(dst), int(e["end"]) + 16384)
                before = np.array(dst[a:b])
                view = dst[a:b]
                apply_edit(before, view, sr, {**e, "start": int(e["start"]) - a, "end": int(e["end"]) - a}, job)
                job.update((i + 1) / len(core))
            dst.flush()
            del dst, view
    return source_ref(out, ref["channels"])
