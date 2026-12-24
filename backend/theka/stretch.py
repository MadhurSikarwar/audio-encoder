"""Speed and pitch changes. Runs as its own process so it can be cancelled and returns its memory."""
import hashlib
import subprocess
import sys
from pathlib import Path

import numpy as np

from . import config
from .jobs import Job, UserError
from .pcm import BLOCK, atomic_path, open_pcm, source_ref


def render_speed(ref: dict, sr: int, speed: float, preserve: bool, semitones: float, job: Job) -> dict:
    if speed == 1 and semitones == 0:
        return ref
    if not 0.25 <= speed <= 4 or abs(semitones) > 24:
        raise UserError("Speed must be 0.25 to 4 and pitch within 24 semitones")
    key = hashlib.blake2b(f"spd2|{ref['path']}|{sr}|{speed:.6f}|{preserve}|{semitones:.4f}".encode(), digest_size=16).hexdigest()
    out = config.VARIANTS / f"{key}.f32"
    if not out.exists():
        with atomic_path(out) as tmp:
            p = job.popen([sys.executable, "-m", "theka.stretch", ref["path"], str(ref["channels"]), str(sr), repr(speed), str(int(preserve)), repr(semitones), str(tmp)],
                          stderr=subprocess.PIPE, cwd=str(Path(__file__).parent.parent))
            _, err = p.communicate()
            if p.returncode:
                job.check()
                raise RuntimeError(err.decode(errors="replace")[-600:])
    return source_ref(out, ref["channels"])


def _main(path, ch, sr, speed, preserve, semitones, out) -> None:
    ch, sr, speed, preserve, semitones = int(ch), int(sr), float(speed), preserve == "1", float(semitones)
    x = open_pcm(path, ch)
    want = max(1, round(len(x) / speed))
    if not preserve and semitones == 0:
        import soxr
        rs, written = soxr.ResampleStream(sr * speed, sr, ch, dtype="float32", quality="VHQ"), 0
        with open(out, "wb") as f:
            for s in range(0, len(x), BLOCK):
                y = rs.resample_chunk(np.array(x[s:s + BLOCK]), last=s + BLOCK >= len(x)).reshape(-1, ch)[:want - written]
                f.write(y.astype("<f4").tobytes())
                written += len(y)
            f.write(b"\0" * (4 * ch * (want - written)))
        return
    from pedalboard import time_stretch
    pitch = semitones if preserve else semitones + 12 * np.log2(speed)
    # Formant preservation is for voices: it guts the level of pitched drums and any steady tone.
    y = time_stretch(np.array(x).T.copy(order="C"), sr, stretch_factor=speed, pitch_shift_in_semitones=pitch, high_quality=True,
                     transient_mode="crisp", transient_detector="percussive", preserve_formants=False).T
    y = y[:want] if len(y) >= want else np.pad(y, ((0, want - len(y)), (0, 0)))
    y.astype("<f4").tofile(out)


if __name__ == "__main__":
    _main(*sys.argv[1:])
