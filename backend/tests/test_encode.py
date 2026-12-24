import subprocess

import numpy as np
import pytest

from conftest import SR, read_pcm, tone, tone_db, write_pcm
from theka import encode, media
from theka.jobs import Job, JobCancelled, UserError

BASE = dict(format="wav", sampleRate=SR, bitDepth=24, mode="cbr", bitrate=256, quality=2, channels=2, dither=True, metadata={"title": "Theka — परीक्षण", "artist": "T"}, coverPath=None)


@pytest.fixture
def ref(tmp_path):
    return write_pcm(tmp_path / "in.f32", tone(440, 3), tone(1000, 3))


@pytest.fixture
def cover(tmp_path):
    p = tmp_path / "c.png"
    subprocess.run(["ffmpeg", "-v", "error", "-f", "lavfi", "-i", "testsrc=s=300x200", "-frames:v", "1", str(p)], check=True)
    return str(p)


def back(path, job, db, rate):
    return read_pcm(media.import_file(path, rate, job, db)["source"])


CASES = [
    *[("wav", r, b, "cbr") for r in (44100, 48000, 88200, 96000, 192000) for b in (16, 24, 32)],
    *[("flac", r, b, "cbr") for r in (44100, 192000) for b in (16, 24)],
    *[(f, r, 24, m) for f, r in (("mp3", 44100), ("mp3", 48000), ("aac", 48000), ("aac", 96000), ("opus", 48000)) for m in ("cbr", "vbr")],
]


@pytest.mark.parametrize("fmt,rate,bits,mode", CASES)
def test_formats(tmp_path, job, db, ref, fmt, rate, bits, mode):
    r = encode.encode(ref, SR, {**BASE, "format": fmt, "sampleRate": rate, "bitDepth": bits, "mode": mode}, str(tmp_path / "o"), job)
    assert r["sampleRate"] == rate and r["channels"] == 2 and abs(r["duration"] - 3) < 0.08
    if fmt in ("wav", "flac"):
        assert r["bitDepth"] == bits
    y = back(r["path"], job, db, rate)[rate // 2:rate * 2]
    assert abs(tone_db(y[:, 0], 440, rate) + 6.02) < 0.3 and abs(tone_db(y[:, 1], 1000, rate) + 6.02) < 0.3


def test_constant_bitrate_is_honoured(tmp_path, job, ref):
    for fmt, br in (("mp3", 192), ("mp3", 320)):
        r = encode.encode(ref, SR, {**BASE, "format": fmt, "bitrate": br}, str(tmp_path / f"o{br}"), job)
        assert abs(r["bitRate"] / 1000 - br) < br * 0.03


def test_float_wav_is_bit_exact(tmp_path, job, db, ref):
    r = encode.encode(ref, SR, {**BASE, "bitDepth": 32}, str(tmp_path / "o"), job)
    assert np.array_equal(back(r["path"], job, db, SR), read_pcm(ref))


def test_dither_removes_harmonic_distortion():
    x = tone(1000, 4, amp=1.2 / 32768)
    rng = np.random.default_rng(0)
    raw, dith = (encode.quantize(x, 16, d, rng) / 32768 for d in (False, True))
    third = lambda y: tone_db(y, 3000) - tone_db(y, 1000)
    assert third(raw) > -25 and third(dith) < -35
    assert abs(tone_db(dith, 1000) - tone_db(x, 1000)) < 0.3


def test_quantize_clips_instead_of_wrapping():
    q = encode.quantize(np.array([1.5, -1.5, 0.0]), 16, True, np.random.default_rng(0))
    assert q[0] == 32767 and q[1] == -32768 and abs(q[2]) <= 1


def test_mono_mixdown(tmp_path, job, db, ref):
    r = encode.encode(ref, SR, {**BASE, "channels": 1}, str(tmp_path / "o"), job)
    y = back(r["path"], job, db, SR)
    assert y.shape[1] == 1 and abs(tone_db(y[SR:2 * SR, 0], 440) + 12.04) < 0.05


@pytest.mark.parametrize("fmt", ["mp3", "flac", "aac", "opus"])
def test_tags_and_artwork(tmp_path, job, ref, cover, fmt):
    import mutagen
    r = encode.encode(ref, SR, {**BASE, "format": fmt, "coverPath": cover}, str(tmp_path / "o"), job)
    t = mutagen.File(r["path"])
    title = {"mp3": lambda: t["TIT2"].text[0], "aac": lambda: t["\xa9nam"][0]}.get(fmt, lambda: t["title"][0])()
    assert title == BASE["metadata"]["title"]
    art = {"mp3": lambda: t.tags.getall("APIC")[0].data, "aac": lambda: bytes(t["covr"][0]), "flac": lambda: t.pictures[0].data, "opus": lambda: t["metadata_block_picture"][0].encode()}[fmt]()
    assert len(art) > 1000 and (fmt == "opus" or art[:2] == b"\xff\xd8")


def test_mp4_video(tmp_path, job, db, ref, cover):
    r = encode.encode(ref, SR, {**BASE, "format": "mp4", "coverPath": cover}, str(tmp_path / "o"), job, "1080x1080")
    p = subprocess.run(["ffprobe", "-v", "error", "-select_streams", "v:0", "-show_entries", "stream=width,height,codec_name,duration", "-of", "csv=p=0", r["path"]], capture_output=True, text=True).stdout.strip().split(",")
    assert p[:3] == ["h264", "1080", "1080"] and abs(float(p[3]) - 3) < 0.15
    assert abs(tone_db(back(r["path"], job, db, SR)[SR:2 * SR, 0], 440) + 6.02) < 0.3


@pytest.mark.parametrize("bad", [dict(format="opus", sampleRate=44100), dict(format="mp3", sampleRate=96000), dict(format="flac", bitDepth=32), dict(format="mp3", bitrate=900), dict(format="mp4")])
def test_invalid_settings_are_refused(tmp_path, job, ref, bad):
    with pytest.raises(UserError):
        encode.encode(ref, SR, {**BASE, **bad}, str(tmp_path / "o"), job)
    assert not list(tmp_path.glob("o*"))


def test_cancel_keeps_the_previous_export(tmp_path):
    ref = write_pcm(tmp_path / "l", np.zeros(SR * 120, np.float32))
    out = tmp_path / "o.flac"
    out.write_bytes(b"previous")
    with pytest.raises(JobCancelled):
        encode.encode(ref, SR, {**BASE, "format": "flac"}, str(out), Job("t", "t", lambda j: j.cancel() if j.progress > 0.2 else None))
    assert out.read_bytes() == b"previous" and not list(tmp_path.glob("*.part*"))
