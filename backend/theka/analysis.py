"""Alignment of a tabla take with its song, and beat detection."""
import numpy as np
from scipy import fft as sfft

from .jobs import Job, UserError
from .pcm import open_pcm

LOW = 11025
ENV_HOP = 64


def _mono(ref: dict, start: int, end: int) -> np.ndarray:
    return np.array(open_pcm(ref["path"], ref["channels"])[max(0, start):end]).mean(1)


def _onsets(x: np.ndarray) -> np.ndarray:
    """Spectral-flux envelope at LOW / ENV_HOP frames per second."""
    n = 512
    x = np.pad(x, (n // 2, n))
    f = np.lib.stride_tricks.sliding_window_view(x, n)[::ENV_HOP] * np.hanning(n).astype(np.float32)
    m = np.log1p(200 * np.abs(sfft.rfft(f, axis=1, workers=4)))
    e = np.maximum(0, np.diff(m, axis=0, prepend=m[:1])).sum(1)
    k = np.ones(43) / 43
    e = np.maximum(0, e - np.convolve(e, k, "same"))
    return e / (e.std() + 1e-9)


def _xcorr(ref: np.ndarray, tgt: np.ndarray, phat: bool) -> tuple[int, float]:
    """Lag at which tgt matches ref, and a peak-to-runner-up confidence."""
    n = sfft.next_fast_len(len(ref) + len(tgt))
    X = sfft.rfft(ref, n, workers=4) * np.conj(sfft.rfft(tgt, n, workers=4))
    if phat:
        X /= np.abs(X) ** 0.7 + 1e-9
    c = sfft.irfft(X, n, workers=4)
    p = int(np.argmax(c))
    guard = max(3, n // 2000)
    rest = np.concatenate([np.roll(c, -p)[guard:-guard]])
    conf = float((c[p] - rest.max()) / (c[p] + 1e-12)) if c[p] > 0 else 0.0
    return (p if p < len(ref) else p - n), conf


def align(ref: dict, ref_range: list[int], tgt: dict, tgt_range: list[int], sr: int, job: Job) -> dict:
    """Frames to add to the target's position so it lines up with the reference.

    Recordings that contain bleed of the song correlate as waveforms, to the sample. Clean takes only share rhythm,
    so onset envelopes are compared instead, to a few milliseconds.
    """
    import soxr
    a, b = _mono(ref, *ref_range), _mono(tgt, *tgt_range)
    if min(len(a), len(b)) < sr // 2 or not a.any() or not b.any():
        raise UserError("Both clips need at least half a second of sound")
    job.update(0.2, "Comparing waveforms")
    la, lb = soxr.resample(a, sr, LOW, "HQ"), soxr.resample(b, sr, LOW, "HQ")
    lag, conf = _xcorr(la, lb, True)
    if conf > 0.25:
        coarse, r = round(lag * sr / LOW), 3 * sr // LOW + 8
        n = min(sr * 20, len(b))
        s = int(np.argmax(np.convolve(np.abs(b[::256]), np.ones(max(1, n // 256)), "valid"))) * 256 if len(b) > n else 0
        seg, best = b[s:s + n], (-np.inf, coarse)
        for d in range(coarse - r, coarse + r + 1):
            i0, i1 = max(0, -(s + d)), min(len(seg), len(a) - s - d)
            if i1 - i0 > sr // 4:
                v = float(np.dot(seg[i0:i1], a[s + d + i0:s + d + i1])) / (i1 - i0)
                best = max(best, (v, d))
        return {"offset": int(best[1]), "confidence": round(min(1.0, conf * 1.5), 3), "method": "waveform"}
    job.update(0.6, "Comparing rhythm")
    ea, eb = _onsets(la), _onsets(lb)
    lag, conf = _xcorr(ea, eb, False)
    return {"offset": int(round(lag * ENV_HOP * sr / LOW)), "confidence": round(max(0.0, conf), 3), "method": "rhythm"}


def beats(ref: dict, start: int, end: int, sr: int, job: Job) -> dict:
    import librosa
    x = _mono(ref, start, end)
    if len(x) < sr * 2 or not x.any():
        raise UserError("Beat detection needs at least two seconds of sound")
    job.update(0.2, "Finding beats")
    y = librosa.resample(x, orig_sr=sr, target_sr=22050, res_type="soxr_hq")
    env = librosa.onset.onset_strength(y=y, sr=22050, hop_length=256)
    tempo, fr = librosa.beat.beat_track(onset_envelope=env, sr=22050, hop_length=256, trim=False)
    f = np.round(np.asarray(fr) * 256 * sr / 22050).astype(int) + start
    bpm = float(np.atleast_1d(tempo)[0])
    if len(f) > 4:  # a line fit over all beats is steadier than the tracker's tempo bin
        bpm = 60 * sr / float(np.polyfit(np.arange(len(f)), f, 1)[0])
    return {"bpm": round(bpm, 2), "beats": [int(v) for v in f if v < end]}
