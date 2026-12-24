"""Splits a song into stems with Demucs. Sangam starts this as a background program; there is no server and no network use.

Usage: separate.py INPUT.f32 CHANNELS RATE MODEL DEVICE PASSES OUT_FOLDER
Prints progress as lines of @{json}. Audio is interleaved float32.
"""
import json
import sys
from pathlib import Path

import numpy as np


def say(**kw) -> None:
    print("@" + json.dumps(kw), flush=True)


def run(x, model_name: str, device: str, shifts: int, out_mm: dict, say=say) -> None:
    """x: float32 [2, frames] at 44.1 kHz. Adds stem audio into out_mm[name] arrays shaped [frames, 2]."""
    import torch
    from demucs.pretrained import get_model

    say(progress=0.02, message="Loading model", device=device)
    bag = get_model(model_name)
    models = list(getattr(bag, "models", [bag]))
    names = bag.sources
    weights = np.array(getattr(bag, "weights", None) or [[1.0] * len(names)] * len(models), dtype=np.float64)
    weights /= weights.sum(0, keepdims=True)
    mono = x.mean(0)
    mean, std = float(mono.mean()), float(mono.std()) + 1e-8
    n = x.shape[1]
    # The transformer expects exactly its training length.
    seg = int(round(float(models[0].segment) * bag.samplerate))
    stride = seg * 3 // 4
    up = np.arange(1, seg // 2 + 1, dtype=np.float32)
    win = np.concatenate([up, up[::-1], np.zeros(seg - 2 * len(up), np.float32)]) / len(up)
    win = np.maximum(win, 1e-3)
    rng = np.random.default_rng(0)
    offsets = [0] if shifts <= 1 else [0] + [int(v) for v in rng.integers(1, bag.samplerate // 2, shifts - 1)]
    norm = np.zeros(n, np.float32)
    plans = [(o, s) for o in offsets for s in range(-o, n, stride)]
    total, step = len(plans) * len(models), 0
    for mi, m in enumerate(models):
        keep = [i for i in range(len(names)) if weights[mi, i] > 0]
        m.to(device).eval()
        for _, s in plans:
            a, b = max(0, s), min(n, s + seg)
            if b <= a:
                step += 1
                continue
            buf = np.zeros((2, seg), np.float32)
            buf[:, a - s:b - s] = (x[:, a:b] - mean) / std
            with torch.inference_mode():
                y = m(torch.from_numpy(buf)[None].to(device))[0].float().cpu().numpy()
            if not np.isfinite(y).all():
                raise RuntimeError("The model produced invalid values on this device")
            w = win[a - s:b - s]
            for i in keep:
                out_mm[names[i]][a:b] += ((y[i][:, a - s:b - s] * std + mean) * w * weights[mi, i]).T
            if mi == 0:
                norm[a:b] += w
            step += 1
            say(progress=0.05 + 0.87 * step / total, message=f"Separating on {'GPU' if device == 'cuda' else 'CPU'}")
        m.to("cpu")
        if device == "cuda":
            torch.cuda.empty_cache()
    for v in out_mm.values():
        for s in range(0, n, 1 << 20):
            v[s:s + (1 << 20)] /= norm[s:s + (1 << 20), None]


def main(path, ch, sr, model, device, shifts, out) -> None:
    import soxr
    import torch

    ch, sr, shifts, out = int(ch), int(sr), int(shifts), Path(out)
    if device == "auto":
        device = "cuda" if torch.cuda.is_available() else "cpu"
    if device == "cuda" and not torch.cuda.is_available():
        raise SystemExit("CUDA was requested but no usable NVIDIA GPU was found")
    src = np.fromfile(path, dtype="<f4").reshape(-1, ch)
    frames = len(src)
    if ch == 1:
        src = np.repeat(src, 2, axis=1)
    x = (soxr.resample(src, sr, 44100, "VHQ") if sr != 44100 else src).T.astype(np.float32)
    del src
    names = {"htdemucs_6s": ["drums", "bass", "other", "vocals", "guitar", "piano"]}.get(model, ["drums", "bass", "other", "vocals"])
    tmp = {k: out / f"{k}.44k.tmp" for k in names}

    def fresh():
        return {k: np.memmap(p, dtype="<f4", mode="w+", shape=(x.shape[1], 2)) for k, p in tmp.items()}

    mm = fresh()
    try:
        run(x, model, device, shifts, mm)
    except torch.cuda.OutOfMemoryError:
        say(progress=0.03, message="GPU memory full, continuing on CPU", device="cpu")
        torch.cuda.empty_cache()
        mm = fresh()
        run(x, model, "cpu", shifts, mm)
    for i, k in enumerate(names):
        say(progress=0.93 + 0.06 * i / len(names), message="Writing stems")
        y = soxr.resample(np.array(mm[k]), 44100, sr, "VHQ") if sr != 44100 else np.array(mm[k])
        y = y[:frames] if len(y) >= frames else np.pad(y, ((0, frames - len(y)), (0, 0)))
        y.astype("<f4").tofile(out / f"{k}.part")
    mm.clear()
    for k in names:
        (out / f"{k}.part").replace(out / f"{k}.f32")
    for p in tmp.values():
        try:
            p.unlink()
        except OSError:
            pass


if __name__ == "__main__":
    main(*sys.argv[1:])
