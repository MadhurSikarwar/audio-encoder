import subprocess
import time

import numpy as np
import pytest

from theka import config
from theka.db import Database
from theka.jobs import Job

SR = 48000


@pytest.fixture(autouse=True)
def home(tmp_path, monkeypatch):
    """Every test gets its own cache, never the user's."""
    root = tmp_path / "home"
    monkeypatch.setattr(config, "HOME", root)
    for n, p in dict(PCM="cache/pcm", VARIANTS="cache/variants", PEAKS="cache/peaks", SPECTRA="cache/spectra", BOUNCES="cache/bounces", STEMS="stems", AUTOSAVE="autosave").items():
        monkeypatch.setattr(config, n, root / p)
    monkeypatch.setattr(config, "DB", root / "t.db")
    config.ensure_dirs()
    return root


@pytest.fixture
def db():
    d = Database()
    yield d
    d.close()


@pytest.fixture
def job():
    return Job("test", "test", lambda _: None)


def tone(f, sec, sr=SR, amp=0.5):
    return (amp * np.sin(2 * np.pi * f * np.arange(int(sec * sr)) / sr)).astype(np.float32)


def strokes(times, sec, sr=SR, seed=0):
    """Tabla-like hits: a pitched decaying ring with a short noise attack."""
    x, rng = np.zeros(int(sec * sr), np.float32), np.random.default_rng(seed)
    for i, t in enumerate(times):
        a = int(t * sr)
        n = min(len(x) - a, int(0.3 * sr))
        if n <= 0:
            continue
        k = np.arange(n) / sr
        f = 95 if i % 4 == 0 else 420
        x[a:a + n] += (0.5 * np.exp(-k * 14) * np.sin(2 * np.pi * f * k) + 0.3 * np.exp(-k * 400) * rng.standard_normal(n)).astype(np.float32)
    return x


def write_pcm(path, *chs):
    np.stack(chs, axis=1).astype("<f4").tofile(path)
    return {"path": str(path), "frames": len(chs[0]), "channels": len(chs)}


def read_pcm(ref):
    return np.fromfile(ref["path"], "<f4").reshape(-1, ref["channels"])


def make_media(path, x, sr=SR, args=(), video=False):
    x = np.atleast_2d(x.T).T
    cmd = ["ffmpeg", "-v", "error", "-y", "-f", "f32le", "-ar", str(sr), "-ac", str(x.shape[1]), "-i", "pipe:0"]
    if video:
        cmd += ["-f", "lavfi", "-i", "color=c=blue:s=64x64:r=10", "-shortest"]
    subprocess.run([*cmd, *args, str(path)], input=x.astype("<f4").tobytes(), check=True)
    return str(path)


def tone_db(x, f, sr=SR):
    w = np.hanning(len(x))
    return 20 * np.log10(2 * abs(np.sum(w * x * np.exp(-2j * np.pi * f * np.arange(len(x)) / sr))) / w.sum() + 1e-12)


def wait(fn, timeout=30):
    t = time.time()
    while time.time() - t < timeout:
        if v := fn():
            return v
        time.sleep(0.03)
    raise TimeoutError
