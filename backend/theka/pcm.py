"""Interleaved float32 PCM files, always accessed through memory maps or fixed-size blocks."""
import os
import uuid
from contextlib import contextmanager
from pathlib import Path

import numpy as np

BLOCK = 1 << 18


def open_pcm(path, channels: int, mode: str = "r") -> np.ndarray:
    return np.memmap(path, dtype="<f4", mode=mode).reshape(-1, channels)


def read_range(mm: np.ndarray, start: int, end: int) -> np.ndarray:
    """Frames [start, end) with zeros outside the file."""
    out = np.zeros((end - start, mm.shape[1]), dtype=np.float32)
    a, b = max(start, 0), min(end, len(mm))
    if b > a:
        out[a - start:b - start] = mm[a:b]
    return out


@contextmanager
def atomic_path(final: Path):
    """Yields a temporary sibling that replaces `final` only on success."""
    final = Path(final)
    final.parent.mkdir(parents=True, exist_ok=True)
    tmp = final.with_name(f"{final.stem}.{uuid.uuid4().hex[:8]}.part{final.suffix}")
    try:
        yield tmp
        os.replace(tmp, final)
    finally:
        if tmp.exists():
            try:
                tmp.unlink()
            except OSError:
                pass


def source_ref(path, channels: int) -> dict:
    return {"path": str(path), "frames": os.path.getsize(path) // (4 * channels), "channels": channels}
