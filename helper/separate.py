"""Splits a song into stems with Demucs. Yosegi starts this as a background program; there is no server and no network use
besides the first download of a model.

Usage: separate.py INPUT.f32 CHANNELS RATE MODEL DEVICE PASSES OUT_FOLDER
Prints progress as lines of @{json}. Audio is interleaved float32.

A song is never in memory as a whole. It is read, separated and written in pieces, and what lies in between is kept on the
disk, in the folder for the results. So an hour of music takes about as much memory as a minute.
YOSEGI_CHUNK_FRAMES sets how many frames are read and written at once.
"""
import gc
import hashlib
import json
import os
import shutil
import sys
from pathlib import Path

import numpy as np

CHUNK = min(1 << 24, max(1 << 12, int(os.environ.get("YOSEGI_CHUNK_FRAMES") or 1 << 18)))
RATE = 44100
STEMS = ["drums", "bass", "other", "vocals"]
# The models are pickles, which can run programs when they are opened. So only these are, to the last bit.
MODELS = {
    "htdemucs": (STEMS, ["955717e8"]),
    "htdemucs_ft": (STEMS, ["f7e0c4bc", "d12395a8", "92cfc3b6", "04573f0d"]),
    "htdemucs_6s": (STEMS + ["guitar", "piano"], ["5c90dfd2"]),
}
WEIGHTS = {
    "04573f0d": "f3cf25b222c4eed7cd49dd8b2c9597d50c18bd154090f7b919cfa5f93cf22c49",
    "5c90dfd2": "34c22ccb381c6f9fdbf324f04e1e2fe21aaaf293f5ded163a162697ff9a02ddd",
    "92cfc3b6": "ef3bcb9c8b40d14ae5d51b6db2587339cc12c6b77c0be151ce6d69002e087bf2",
    "955717e8": "8726e21a993978c7ba086d3872e7608d7d5bfca646ca4aca459ffda844faa8b4",
    "d12395a8": "e57c48e6b0e38af4f7118d7bd08c49f0a0c0edf7d09143bdd902ea0d237303e6",
    "f7e0c4bc": "ba3fe64ae8ef66ac9a4857222ce48efbdc5eb3ad375cb79dd13debee5aaa4066",
}


def say(**kw) -> None:
    print("@" + json.dumps(kw), flush=True)


class Full(Exception):
    """The graphics card cannot go on. What is done so far is not lost."""


def sha256(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        while block := f.read(1 << 20):
            h.update(block)
    return h.hexdigest()


class Demucs:
    """The network. Everything that knows about PyTorch is in here."""

    def __init__(self, model: str):
        import torch

        self.torch = torch
        self.model = model
        folder = Path(torch.hub.get_dir()) / "checkpoints"
        for f in self.files(folder):
            if f.exists():
                self.check(f)
        self.load()
        for f in self.files(folder):
            self.check(f)
        self.fingerprint = hashlib.sha256("".join(WEIGHTS[s] for s in MODELS[model][1]).encode()).hexdigest()

    def files(self, folder: Path):
        return [folder / f"{s}-{WEIGHTS[s][:8]}.th" for s in MODELS[self.model][1]]

    @staticmethod
    def check(f: Path) -> None:
        if sha256(f) != WEIGHTS[f.name[:8]]:
            raise SystemExit(f"The downloaded model is damaged. Delete {f} and try again")

    def load(self) -> None:
        from demucs.pretrained import get_model

        bag = get_model(self.model)
        self.parts = list(getattr(bag, "models", [bag]))
        self.names = list(bag.sources)
        w = np.array(getattr(bag, "weights", None) or [[1.0] * len(self.names)] * len(self.parts), dtype=np.float64)
        self.weights = w / w.sum(0, keepdims=True)
        # The transformer expects exactly its training length.
        self.segment = int(round(float(self.parts[0].segment) * bag.samplerate))

    def usable(self) -> bool:
        return self.torch.cuda.is_available()

    def guard(self, device: str, work):
        try:
            return work()
        except RuntimeError as e:  # running out of memory is one of these
            if device != "cuda" or not any(k in str(e).lower() for k in ("cuda", "cudnn", "out of memory")):
                raise
            raise Full(str(e).splitlines()[0]) from None

    def start(self, i: int, device: str) -> None:
        self.guard(device, lambda: self.parts[i].to(device).eval())

    def apply(self, i: int, x, device: str):
        def work():
            with self.torch.inference_mode():
                return self.parts[i](self.torch.from_numpy(x)[None].to(device))[0].float().cpu().numpy()

        return self.guard(device, work)

    def rest(self, i: int) -> None:
        """Gives back the memory of the graphics card."""
        try:
            self.parts[i].to("cpu")
        except RuntimeError:  # a card that has failed does not give anything back
            self.load()
        self.clean()

    def clean(self) -> None:
        gc.collect()
        if self.torch.cuda.is_available():
            try:
                self.torch.cuda.empty_cache()
            except RuntimeError:
                pass


class Disk:
    """Frames of stereo sound in a file, used like an array without being in memory."""

    def __init__(self, path: Path, frames: int):
        self.path, self.frames = path, frames
        self.data = np.memmap(path, dtype="<f4", mode="w+", shape=(max(1, frames), 2))

    def close(self) -> None:
        if self.data is not None:
            self.data._mmap.close()
            self.data = None
            self.path.unlink(missing_ok=True)


def resample(read, frames: int, a: int, b: int, write, out_frames: int, tick=lambda done: None) -> None:
    """Changes the rate from a to b piece by piece and writes exactly out_frames frames."""
    at = 0

    def put(y) -> None:
        nonlocal at
        y = y[: out_frames - at]
        if len(y):
            write(at, y)
            at += len(y)

    stream = None
    if a != b:
        import soxr

        stream = soxr.ResampleStream(a, b, 2, dtype="float32", quality="VHQ")
    for s in range(0, frames, CHUNK):
        e = min(frames, s + CHUNK)
        x = np.ascontiguousarray(read(s, e), dtype=np.float32)
        put(stream.resample_chunk(x, last=e == frames) if stream else x)
        tick(e / frames)
    while at < out_frames:
        put(np.zeros((min(CHUNK, out_frames - at), 2), np.float32))


def separate(x: Disk, net, device: str, shifts: int, out: dict, say=say) -> str:
    """Adds the stems into out, before they are divided by weight(). Returns the device it ended on."""
    n, seg = x.frames, net.segment
    total, square = 0.0, 0.0
    for s in range(0, n, CHUNK):
        total += float(x.data[s:s + CHUNK].mean(1, dtype=np.float64).sum())
    mean = total / n
    for s in range(0, n, CHUNK):
        square += float(((x.data[s:s + CHUNK].mean(1, dtype=np.float64) - mean) ** 2).sum())
    std = (square / n) ** 0.5 + 1e-8
    win, plans = window(seg), plan(n, seg, shifts)
    steps, step = len(plans) * len(net.parts), 0
    for i in range(len(net.parts)):
        keep = [k for k in range(len(net.names)) if net.weights[i, k] > 0]

        def give_up(why: str) -> None:
            nonlocal device
            say(message="The graphics card is full, continuing on the processor", device="cpu", reason=why)
            device = "cpu"
            net.rest(i)
            net.start(i, device)

        try:
            net.start(i, device)
        except Full as e:
            give_up(str(e))
        for s in plans:
            a, b = max(0, s), min(n, s + seg)
            step += 1
            if b <= a:
                continue
            buf = np.zeros((2, seg), np.float32)
            buf[:, a - s:b - s] = ((x.data[a:b] - mean) / std).T
            y, tries = None, 0
            while y is None:
                try:
                    y = net.apply(i, buf, device)
                    if not np.isfinite(y).all():  # some cards cannot calculate everything
                        if device == "cpu":
                            raise SystemExit("The model produced values that are no numbers")
                        raise Full("invalid values")
                except Full as e:
                    # Another program may have held the memory for a moment, so one more try comes first.
                    tries += 1
                    y = None
                    net.clean()
                    if tries > 1 or str(e) == "invalid values":
                        give_up(str(e))
            w = win[a - s:b - s, None]
            for k in keep:
                out[net.names[k]].data[a:b] += (y[k][:, a - s:b - s].T * std + mean) * w * net.weights[i, k]
            say(progress=0.08 + 0.82 * step / steps, message=f"Separating on {'GPU' if device == 'cuda' else 'CPU'}")
        net.rest(i)
    return device


def window(seg: int):
    up = np.arange(1, seg // 2 + 1, dtype=np.float32)
    return np.maximum(np.concatenate([up, up[::-1], np.zeros(seg - 2 * len(up), np.float32)]) / len(up), 1e-3)


def plan(n: int, seg: int, shifts: int):
    """Where each piece begins. Further passes begin at other places, which evens out what depends on the place."""
    rng = np.random.default_rng(0)
    offsets = [0] if shifts <= 1 else [0] + [int(v) for v in rng.integers(1, RATE // 2, shifts - 1)]
    return [s for o in offsets for s in range(-o, n, seg * 3 // 4)]


def weight(a: int, b: int, plans, win):
    """How much was added up between two frames."""
    w = np.zeros(b - a, np.float32)
    for s in plans:
        lo, hi = max(a, s), min(b, s + len(win))
        if hi > lo:
            w[lo - a:hi - a] += win[lo - s:hi - s]
    return w


def main(path, ch, sr, model, device, shifts, out, net=None) -> None:
    ch, sr, shifts, out = int(ch), int(sr), int(shifts), Path(out)
    if model not in MODELS or ch not in (1, 2) or not 1000 <= sr <= 1000000 or not 1 <= shifts <= 20:
        raise SystemExit("These settings make no sense")
    size = os.path.getsize(path)
    frames = size // (4 * ch)
    if frames < 1 or size % (4 * ch):
        raise SystemExit("The recording is damaged")
    names, n = MODELS[model][0], max(1, round(frames * RATE / sr))
    need = 8 * (n * (len(names) + 1) + frames * len(names))
    if shutil.disk_usage(out).free < need + (1 << 28):
        raise SystemExit(f"There is not enough room on the disk. Separating this recording takes {need / (1 << 30):.1f} GB")
    say(progress=0.01, message="Loading model")
    net = net or Demucs(model)
    if device == "auto":
        device = "cuda" if net.usable() else "cpu"
    if device == "cuda" and not net.usable():
        raise SystemExit("CUDA was requested but no usable NVIDIA GPU was found")
    say(device=device, weights=net.fingerprint)
    work = []
    try:
        src = np.memmap(path, dtype="<f4", mode="r", shape=(frames, ch))

        def read(s, e):
            v = np.nan_to_num(src[s:e], nan=0.0, posinf=0.0, neginf=0.0)
            return np.repeat(v, 2, axis=1) if ch == 1 else v

        def disk(name: str) -> Disk:
            work.append(Disk(out / name, n))
            return work[-1]

        x = disk("input.tmp")

        def store(at, y):
            x.data[at:at + len(y)] = y

        resample(read, frames, sr, RATE, store, n, lambda d: say(progress=0.03 + 0.05 * d, message="Preparing"))
        src._mmap.close()
        stems = {k: disk(f"{k}.tmp") for k in names}
        end = separate(x, net, device, shifts, stems)
        x.close()
        win, plans = window(net.segment), sorted(plan(n, net.segment, shifts))
        for i, k in enumerate(names):
            m = stems[k]
            done = out / f"{k}.part"
            with open(done, "wb") as f:

                def mixed(s, e):
                    near = [p for p in plans if p < e and p + len(win) > s]
                    return m.data[s:e] / weight(s, e, near, win)[:, None]

                resample(mixed, n, RATE, sr, lambda at, y: f.write(y.astype("<f4").tobytes()), frames,
                         lambda d: say(progress=0.9 + 0.09 * (i + d) / len(names), message="Writing stems"))
                f.flush()
                os.fsync(f.fileno())
            m.close()
            if done.stat().st_size != frames * 8:
                raise SystemExit("A stem could not be written")
        for k in names:
            (out / f"{k}.part").replace(out / f"{k}.f32")
        say(progress=1, message="Writing stems", device=end)
    finally:
        for d in work:
            d.close()


if __name__ == "__main__":
    main(*sys.argv[1:])
