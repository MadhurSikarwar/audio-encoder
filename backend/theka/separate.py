"""Stem separation. The model lives in a child process: killing it is a clean cancel and frees all VRAM."""
import hashlib
import json
import subprocess
import sys
import time
from collections import deque
from pathlib import Path

from . import config
from .jobs import Job, UserError
from .media import build_peaks
from .pcm import source_ref

MODELS = {
    "htdemucs": {"label": "Demucs v4", "stems": ["vocals", "drums", "bass", "other"], "note": "Fast, good quality"},
    "htdemucs_ft": {"label": "Demucs v4 fine-tuned", "stems": ["vocals", "drums", "bass", "other"], "note": "Best quality, four times slower"},
    "htdemucs_6s": {"label": "Demucs v4 six-stem", "stems": ["vocals", "drums", "bass", "guitar", "piano", "other"], "note": "Adds guitar and piano; piano is the weakest stem"},
}


def separate(ref: dict, sr: int, model: str, device: str, shifts: int, job: Job, db) -> dict:
    if model not in MODELS:
        raise UserError(f"Unknown model {model}")
    src = Path(ref["path"])
    base = src.stem if src.parent == config.PCM else hashlib.blake2b(ref["path"].encode(), digest_size=12).hexdigest()
    key = f"{base}_{model}_{shifts}"
    out = config.STEMS / key
    done = db.q("SELECT stems FROM stems WHERE key=?", key)
    if done and all(Path(s["source"]["path"]).exists() for s in json.loads(done[0]["stems"])):
        return {"stems": json.loads(done[0]["stems"]), "device": "cache", "cached": True}
    out.mkdir(parents=True, exist_ok=True)
    cmd = [sys.executable, "-u", "-m", "theka.separate_worker", ref["path"], str(ref["channels"]), str(sr), model, device, str(shifts), str(out)]
    p = job.popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, cwd=str(Path(__file__).parent.parent), text=True, encoding="utf-8", errors="replace")
    used, tail = device, deque(maxlen=25)
    for line in p.stdout:
        if line.startswith("@"):
            m = json.loads(line[1:])
            used = m.get("device", used)
            job.update(m.get("progress"), m.get("message"))
        else:
            tail.append(line.rstrip())
    if p.wait():
        job.check()
        raise UserError("Separation failed: " + (" ".join(tail)[-600:] or f"exit code {p.returncode}"))
    stems = []
    for name in MODELS[model]["stems"]:
        r = source_ref(out / f"{name}.f32", 2)
        build_peaks(r, job)
        stems.append({"name": name, "source": r})
    db.q("INSERT OR REPLACE INTO stems VALUES (?,?,?,?,?)", key, model, ref["path"], json.dumps(stems), time.time())
    return {"stems": stems, "device": used, "cached": False}
