"""Probe, decode and peak files."""
import hashlib
import json
import subprocess
import tempfile
import time
from pathlib import Path

import numpy as np

from . import config
from .jobs import Job, UserError
from .pcm import BLOCK, atomic_path, open_pcm, source_ref

AUDIO_EXT = {".mp3", ".wav", ".flac", ".aac", ".m4a", ".ogg", ".opus"}
VIDEO_EXT = {".mp4", ".mov", ".mkv", ".avi", ".webm"}
PEAK_LEVELS = (64, 512, 4096, 32768)
PEAK_SCALE = 16384  # int16 covers ±2.0, so float sources above full scale stay visible


def probe(path: str) -> dict:
    p = subprocess.run([config.FFPROBE, "-v", "error", "-print_format", "json", "-show_format", "-show_streams", path],
                       capture_output=True, creationflags=config.NO_WINDOW)
    if p.returncode:
        raise UserError(f"{Path(path).name} is not a readable media file")
    d = json.loads(p.stdout)
    audio = next((s for s in d["streams"] if s["codec_type"] == "audio"), None)
    if not audio:
        raise UserError(f"{Path(path).name} has no audio stream")
    video = any(s["codec_type"] == "video" and not s.get("disposition", {}).get("attached_pic") for s in d["streams"])
    num = lambda v: int(float(v)) if v not in (None, "", "N/A") else None
    duration = float(audio.get("duration") or d["format"].get("duration") or 0)
    if "duration" not in audio and audio.get("tags", {}).get("DURATION"):
        h, m, s = audio["tags"]["DURATION"].split(":")
        duration = int(h) * 3600 + int(m) * 60 + float(s)
    fmt = audio.get("sample_fmt", "")
    depth = num(audio.get("bits_per_raw_sample")) or num(audio.get("bits_per_sample")) or None
    return {
        "kind": "video" if video else "audio", "codec": audio["codec_name"], "sampleRate": int(audio["sample_rate"]),
        "channels": int(audio["channels"]), "bitDepth": depth or (32 if fmt.startswith("flt") and audio["codec_name"].startswith("pcm") else None),
        "bitRate": num(audio.get("bit_rate")) or num(d["format"].get("bit_rate")), "duration": duration,
        "container": d["format"]["format_name"],
    }


def content_hash(path: str, job: Job | None = None) -> str:
    h = hashlib.blake2b(digest_size=16)
    with open(path, "rb") as f:
        while b := f.read(1 << 22):
            h.update(b)
            if job:
                job.check()
    return h.hexdigest()


def decode(path: str, out: Path, rate: int, info: dict, job: Job, lo=0.0, hi=1.0) -> int:
    """Decodes the first audio stream to float32 PCM. Returns the channel count."""
    channels = min(2, info["channels"])
    cmd = [config.FFMPEG, "-v", "error", "-nostdin", "-i", path, "-map", "0:a:0", "-vn", "-ac", str(channels)]
    if info["sampleRate"] != rate:
        cmd += ["-af", f"aresample={rate}:resampler=soxr:precision=28"]
    cmd += ["-f", "f32le", "-c:a", "pcm_f32le", "-"]
    expect = max(1, int(info["duration"] * rate) * channels * 4)
    with atomic_path(out) as tmp, tempfile.TemporaryFile() as err:
        p = job.popen(cmd, stdout=subprocess.PIPE, stderr=err)
        done = 0
        with open(tmp, "wb") as f:
            while b := p.stdout.read(1 << 20):
                f.write(b)
                done += len(b)
                job.update(lo + (hi - lo) * min(1, done / expect))
        if p.wait() or not done:
            job.check()
            err.seek(0)
            raise UserError(f"FFmpeg could not decode {Path(path).name}: {err.read().decode(errors='replace').strip()[-400:]}")
    return channels


def import_file(path: str, rate: int, job: Job, db) -> dict:
    """Decodes a file, or reuses the cache if the same content was imported before."""
    src = Path(path)
    if not src.is_file():
        raise UserError(f"File not found: {path}")
    info = probe(path)
    job.update(0.02, "Reading")
    digest = content_hash(path, job)
    out = config.PCM / f"{digest}_{rate}.f32"
    channels = min(2, info["channels"])
    if not out.exists():
        job.update(0.05, "Decoding")
        decode(path, out, rate, info, job, 0.05, 0.9)
    ref = source_ref(out, channels)
    job.update(0.92, "Drawing waveform")
    build_peaks(ref, job)
    db.q("INSERT OR REPLACE INTO media VALUES (?,?,?,?,?,?,?,?)", digest, rate, str(out), channels, ref["frames"], json.dumps(info), path, time.time())
    kind = info.pop("kind")
    return {"name": src.stem, "kind": kind, "originalPath": path, "hash": digest, "source": ref, "info": info}


def peaks_path(pcm_path: str) -> Path:
    st = Path(pcm_path).stat()
    key = hashlib.blake2b(f"{pcm_path}|{st.st_size}|{st.st_mtime_ns}".encode(), digest_size=12).hexdigest()
    return config.PEAKS / f"{key}.pk"


def build_peaks(ref: dict, job: Job | None = None) -> Path:
    """Min/max pyramid: int32 header [channels, levels, (factor, count)...] then int16 [count, channel, min|max]."""
    out = peaks_path(ref["path"])
    if out.exists():
        return out
    ch, mm = ref["channels"], open_pcm(ref["path"], ref["channels"])
    base, parts = PEAK_LEVELS[0], []
    for s in range(0, len(mm), BLOCK):
        x = np.asarray(mm[s:s + BLOCK])
        if len(x) % base:
            x = np.concatenate([x, np.repeat(x[-1:], base - len(x) % base, axis=0)])
        x = x.reshape(-1, base, ch)
        parts.append(np.stack([x.min(1), x.max(1)], axis=-1))
        if job:
            job.check()
    level = np.concatenate(parts) if parts else np.zeros((0, ch, 2), np.float32)
    levels = [level]
    for a, b in zip(PEAK_LEVELS, PEAK_LEVELS[1:]):
        k, prev = b // a, levels[-1]
        idx = np.arange(0, len(prev), k)
        levels.append(np.stack([np.minimum.reduceat(prev[..., 0], idx), np.maximum.reduceat(prev[..., 1], idx)], axis=-1) if len(prev) else prev)
    head = np.array([ch, len(levels)] + [v for f, l in zip(PEAK_LEVELS, levels) for v in (f, len(l))], dtype="<i4")
    with atomic_path(out) as tmp, open(tmp, "wb") as f:
        f.write(head.tobytes())
        for l in levels:
            f.write((np.clip(np.nan_to_num(l), -2, 1.9999) * PEAK_SCALE).astype("<i2").tobytes())
    return out


COPY_EXT = {"aac": ".m4a", "alac": ".m4a", "mp3": ".mp3", "opus": ".opus", "vorbis": ".ogg", "flac": ".flac", "ac3": ".ac3", "eac3": ".eac3"}


def extract_original(path: str, out_dir: str, job: Job) -> dict:
    """Copies the compressed audio stream out of a file without decoding it."""
    info = probe(path)
    codec = info["codec"]
    ext = ".wav" if codec.startswith("pcm_") else COPY_EXT.get(codec, ".mka")
    out = Path(out_dir) / f"{Path(path).stem} (original audio){ext}"
    with atomic_path(out) as tmp:
        p = job.popen([config.FFMPEG, "-v", "error", "-nostdin", "-y", "-i", path, "-map", "0:a:0", "-vn", "-c:a", "copy", str(tmp)], stderr=subprocess.PIPE)
        _, err = p.communicate()
        if p.returncode:
            job.check()
            raise UserError(err.decode(errors="replace")[-400:])
    return {"path": str(out), "codec": codec, "bytes": out.stat().st_size}
