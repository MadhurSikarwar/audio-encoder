"""Final encoding: rate conversion, dither, codec, tags and artwork."""
import base64
import re
import subprocess
import tempfile
from pathlib import Path

import numpy as np

from . import config
from .jobs import Job, UserError
from .media import probe
from .pcm import atomic_path, open_pcm

RATES = {
    "wav": (44100, 48000, 88200, 96000, 192000), "flac": (44100, 48000, 88200, 96000, 192000),
    "mp3": (44100, 48000), "aac": (44100, 48000, 88200, 96000), "opus": (48000,), "mp4": (44100, 48000),
}
DEPTHS = {"wav": (16, 24, 32), "flac": (16, 24)}
EXT = {"wav": ".wav", "flac": ".flac", "mp3": ".mp3", "aac": ".m4a", "opus": ".opus", "mp4": ".mp4"}
VIDEO = {"1920x1080", "1080x1080", "1080x1920", "3840x2160"}
BLOCK = 1 << 16


def quantize(x: np.ndarray, bits: int, dither: bool, rng) -> np.ndarray:
    """Float to integer with optional TPDF dither (2 LSB peak to peak), which decorrelates the rounding error."""
    full = float(1 << (bits - 1))
    y = x.astype(np.float64) * full
    if dither:
        y += rng.random(x.shape) - rng.random(x.shape)
    return np.clip(np.rint(y), -full, full - 1).astype(np.int32)


def codec_args(s: dict) -> list[str]:
    f, br, vbr, q = s["format"], f"{int(s['bitrate'])}k", s["mode"] == "vbr", float(s["quality"])
    if f == "wav":
        return ["-c:a", {16: "pcm_s16le", 24: "pcm_s24le", 32: "pcm_f32le"}[s["bitDepth"]], "-rf64", "auto"]
    if f == "flac":
        return ["-c:a", "flac", "-compression_level", "8"] + (["-sample_fmt", "s32", "-bits_per_raw_sample", "24"] if s["bitDepth"] == 24 else ["-sample_fmt", "s16"])
    if f == "mp3":
        return ["-c:a", "libmp3lame", "-compression_level", "0", "-id3v2_version", "3"] + (["-q:a", f"{q:g}"] if vbr else ["-b:a", br])
    if f == "opus":
        return ["-c:a", "libopus", "-application", "audio", "-compression_level", "10", "-b:a", br, "-vbr", "on" if vbr else "off"]
    # FFmpeg's AAC quality scale runs the other way: 2 is best, 0.1 is worst.
    return ["-c:a", "aac"] + (["-q:a", f"{2.0 - q * 0.2:g}"] if vbr else ["-b:a", br]) + ["-movflags", "+faststart"]


def validate(s: dict) -> None:
    f = s["format"]
    if f not in RATES:
        raise UserError(f"Unknown format {f}")
    if s["sampleRate"] not in RATES[f]:
        raise UserError(f"{f.upper()} supports {', '.join(f'{r / 1000:g}' for r in RATES[f])} kHz, not {s['sampleRate'] / 1000:g} kHz")
    if f in DEPTHS and s["bitDepth"] not in DEPTHS[f]:
        raise UserError(f"{f.upper()} supports {' or '.join(map(str, DEPTHS[f]))}-bit, not {s['bitDepth']}-bit")
    if s["channels"] not in (1, 2):
        raise UserError("Export is mono or stereo")
    limit = {"mp3": 320, "opus": 256 * s["channels"], "aac": 256 * s["channels"], "mp4": 256 * s["channels"]}.get(f)
    if limit and s["mode"] == "cbr" and not 32 <= s["bitrate"] <= limit:
        raise UserError(f"Bitrate must be 32 to {limit} kbps for this format and channel count")


def _cover_bytes(path: str) -> tuple[bytes, str]:
    if not Path(path).is_file():
        raise UserError(f"Cover image not found: {path}")
    p = subprocess.run([config.FFMPEG, "-v", "error", "-nostdin", "-i", path, "-frames:v", "1", "-vf",
                        "scale='min(1600,iw)':'min(1600,ih)':force_original_aspect_ratio=decrease", "-f", "image2pipe", "-c:v", "mjpeg", "-pix_fmt", "yuvj444p", "-q:v", "2", "-"],
                       capture_output=True, creationflags=config.NO_WINDOW)
    if p.returncode or not p.stdout:
        raise UserError("The cover image could not be read")
    return p.stdout, "image/jpeg"


def embed_cover(path: Path, fmt: str, image: str) -> None:
    from mutagen.flac import FLAC, Picture
    from mutagen.id3 import APIC, ID3
    from mutagen.mp4 import MP4, MP4Cover
    from mutagen.oggopus import OggOpus
    data, mime = _cover_bytes(image)
    if fmt == "mp3":
        t = ID3(path)
        t.add(APIC(encoding=0, mime=mime, type=3, desc="Cover", data=data))
        t.save(path, v2_version=3)
    elif fmt == "aac":
        t = MP4(path)
        t["covr"] = [MP4Cover(data, MP4Cover.FORMAT_JPEG)]
        t.save()
    elif fmt in ("flac", "opus"):
        pic = Picture()
        pic.type, pic.mime, pic.desc, pic.data, pic.depth = 3, mime, "Cover", data, 24
        i = data.find(b"\xff\xc0")
        if i > 0:
            pic.height, pic.width = int.from_bytes(data[i + 5:i + 7], "big"), int.from_bytes(data[i + 7:i + 9], "big")
        if fmt == "flac":
            t = FLAC(path)
            t.add_picture(pic)
        else:
            t = OggOpus(path)
            t["metadata_block_picture"] = [base64.b64encode(pic.write()).decode()]
        t.save()


def encode(ref: dict, rate: int, s: dict, out_path: str, job: Job, video_size: str = "1920x1080") -> dict:
    """Encodes a PCM file once, straight from float, to the requested format."""
    import soxr
    validate(s)
    fmt, target, ch = s["format"], s["sampleRate"], s["channels"]
    out = Path(out_path)
    if out.suffix.lower() != EXT[fmt]:
        out = out.with_name(out.name + EXT[fmt])
    src = open_pcm(ref["path"], ref["channels"])
    bits = s["bitDepth"] if fmt in DEPTHS else 32
    pcm_fmt = {16: "s16le", 24: "s32le", 32: "f32le"}[bits]
    cmd = [config.FFMPEG, "-v", "error", "-nostdin", "-y"]
    if fmt == "mp4":
        if not s.get("coverPath"):
            raise UserError("Choose a cover image for the video")
        if video_size not in VIDEO:
            raise UserError(f"Unsupported video size {video_size}")
        _cover_bytes(s["coverPath"])
        cmd += ["-loop", "1", "-framerate", "10", "-i", s["coverPath"]]
    cmd += ["-f", pcm_fmt, "-ar", str(target), "-ac", str(ch), "-i", "pipe:0"]
    if fmt == "mp4":
        w, h = video_size.split("x")
        dur = len(src) / rate
        cmd += ["-map", "0:v", "-map", "1:a", "-vf", f"scale={w}:{h}:force_original_aspect_ratio=decrease,pad={w}:{h}:(ow-iw)/2:(oh-ih)/2,setsar=1,format=yuv420p",
                "-c:v", "libx264", "-preset", "veryfast", "-tune", "stillimage", "-crf", "18", "-t", f"{dur:.6f}"]
    cmd += codec_args(s)
    for k, v in (s.get("metadata") or {}).items():
        if v and re.fullmatch(r"[a-z_]+", k):
            cmd += ["-metadata", f"{k}={v}"]
    rs = soxr.ResampleStream(rate, target, ch, dtype="float32", quality="VHQ") if target != rate else None
    rng = np.random.default_rng(0x7461)
    clipped = 0
    with atomic_path(out) as tmp, tempfile.TemporaryFile() as err:
        p = job.popen(cmd + [str(tmp)], stdin=subprocess.PIPE, stderr=err)
        try:
            for i in range(0, max(1, len(src)), BLOCK):
                x = np.array(src[i:i + BLOCK])
                if ch == 1 and x.shape[1] == 2:
                    x = x.mean(1, keepdims=True)
                elif ch == 2 and x.shape[1] == 1:
                    x = np.repeat(x, 2, axis=1)
                if rs:
                    x = rs.resample_chunk(x, last=i + BLOCK >= len(src)).reshape(-1, ch)
                clipped += int((np.abs(x) > 1).sum())
                if bits == 32:
                    p.stdin.write(x.astype("<f4").tobytes())
                else:
                    q = quantize(x, bits, s["dither"], rng)
                    p.stdin.write(q.astype("<i2").tobytes() if bits == 16 else (q << 8).astype("<i4").tobytes())
                job.update(0.95 * min(1, (i + BLOCK) / max(1, len(src))), "Encoding")
            p.stdin.close()
        except (BrokenPipeError, OSError):
            job.check()
        if p.wait():
            job.check()
            err.seek(0)
            raise UserError("Encoding failed: " + err.read().decode(errors="replace").strip()[-400:])
        if s.get("coverPath") and fmt not in ("mp4", "wav"):
            job.update(0.97, "Embedding artwork")
            embed_cover(tmp, fmt, s["coverPath"])
    info = probe(str(out))
    return {"path": str(out), "bytes": out.stat().st_size, "clipped": clipped, **{k: info[k] for k in ("codec", "sampleRate", "channels", "bitRate", "bitDepth", "duration")}}
