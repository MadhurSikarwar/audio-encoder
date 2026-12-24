import threading

import numpy as np
import pytest

from conftest import SR, make_media, read_pcm, strokes, tone, tone_db, write_pcm
from theka import media
from theka.jobs import Job, JobCancelled, JobManager, UserError
from conftest import wait

AUDIO = {
    "a.wav": ["-c:a", "pcm_s24le"], "a.flac": [], "a.mp3": ["-b:a", "256k"], "a.aac": ["-b:a", "256k"], "a.m4a": ["-b:a", "256k"], "a.ogg": ["-c:a", "libvorbis", "-q:a", "8"],
}
VIDEO = {
    "v.mp4": ["-c:a", "aac", "-b:a", "256k"], "v.mov": ["-c:a", "pcm_s16le"], "v.mkv": ["-c:a", "flac"],
    "v.avi": ["-c:v", "mpeg4", "-c:a", "libmp3lame", "-b:a", "256k"], "v.webm": ["-c:v", "libvpx", "-c:a", "libopus", "-b:a", "192k"],
}


@pytest.mark.parametrize("name,args", [*AUDIO.items(), *VIDEO.items()])
def test_imports_format(tmp_path, job, db, name, args):
    x = np.stack([tone(440, 2), tone(1000, 2)], 1)
    video = name.startswith("v")
    f = make_media(tmp_path / name, x, args=args, video=video)
    m = media.import_file(f, SR, job, db)
    y = read_pcm(m["source"])
    assert m["kind"] == ("video" if video else "audio") and m["info"]["channels"] == 2 and m["info"]["sampleRate"] == SR
    assert abs(len(y) - 2 * SR) < 3000
    mid = y[SR // 2:SR // 2 + SR]
    assert abs(tone_db(mid[:, 0], 440) + 6.02) < 0.3 and abs(tone_db(mid[:, 1], 1000) + 6.02) < 0.3
    assert tone_db(mid[:, 0], 1000) < -50


def test_lossless_import_is_bit_exact_at_native_rate(tmp_path, job, db):
    x = np.round(np.random.default_rng(0).uniform(-0.9, 0.9, (44100, 1)) * 32768) / 32768
    f = make_media(tmp_path / "m.wav", x, sr=44100, args=["-c:a", "pcm_s16le"])
    m = media.import_file(f, 44100, job, db)
    assert m["source"]["channels"] == 1 and np.array_equal(read_pcm(m["source"]), x.astype(np.float32))


def test_resampled_import_keeps_level_and_timing(tmp_path, job, db):
    x = strokes([0.5], 1, 44100)
    m = media.import_file(make_media(tmp_path / "r.wav", x, sr=44100, args=["-c:a", "pcm_f32le"]), SR, job, db)
    y = read_pcm(m["source"])[:, 0]
    assert abs(len(y) - SR) <= 2 and abs(int(np.argmax(np.abs(y) > 0.05)) - SR // 2) < 12


def test_rejects_bad_files_and_reuses_cache(tmp_path, job, db):
    (tmp_path / "x.mp3").write_text("not audio")
    with pytest.raises(UserError):
        media.import_file(str(tmp_path / "x.mp3"), SR, job, db)
    f = make_media(tmp_path / "a.wav", tone(440, 1))
    a = media.import_file(f, SR, job, db)
    stamp = (media.config.PCM / a["source"]["path"]).stat().st_mtime_ns
    b = media.import_file(f, SR, job, db)
    assert a["source"] == b["source"] and (media.config.PCM / b["source"]["path"]).stat().st_mtime_ns == stamp


def test_cancel_leaves_no_partial_file(tmp_path, db):
    f = make_media(tmp_path / "long.wav", np.tile(tone(300, 10), 30))
    j = Job("t", "t", lambda j: j.cancel() if j.progress > 0.2 else None)
    with pytest.raises(JobCancelled):
        media.import_file(f, 44100, j, db)
    assert list(media.config.PCM.iterdir()) == []


def test_job_manager_reports_and_cancels():
    seen, m = [], JobManager(lambda v: seen.append(v))
    gate = threading.Event()

    def slow(j):
        gate.set()
        while True:
            j.check()
    j = m.submit("x", "x", slow)
    gate.wait(5)
    j.cancel()
    wait(lambda: j.state == "cancelled")
    k = m.submit("x", "x", lambda _: (_ for _ in ()).throw(UserError("nope")))
    wait(lambda: k.state == "failed")
    assert k.error == "nope" and seen[-1]["state"] == "failed"


def test_peaks_bound_the_waveform(tmp_path, job):
    x = np.random.default_rng(1).uniform(-1, 1, (300_001, 2)).astype(np.float32)
    x[123_456, 1] = 1.7
    ref = write_pcm(tmp_path / "p.f32", x[:, 0], x[:, 1])
    raw = media.build_peaks(ref).read_bytes()
    h = np.frombuffer(raw, "<i4", 2 + 8)
    assert list(h[:2]) == [2, 4] and h[3] == -(-300_001 // 64)
    off = 40
    for lvl in range(4):
        f, n = h[2 + lvl * 2], h[3 + lvl * 2]
        p = np.frombuffer(raw, "<i2", n * 4, off).reshape(n, 2, 2) / media.PEAK_SCALE
        off += n * 8
        i = 123_456 // f
        assert abs(p[i, 1, 1] - 1.7) < 1e-3
        seg = x[i * f:(i + 1) * f]
        assert abs(p[i, 0, 0] - seg[:, 0].min()) < 1e-3


def test_original_stream_copy_is_not_reencoded(tmp_path, job):
    import subprocess
    f = make_media(tmp_path / "v.mp4", tone(440, 2), args=["-c:a", "aac"], video=True)
    r = media.extract_original(f, str(tmp_path), job)
    md5 = lambda p: subprocess.run(["ffmpeg", "-v", "error", "-i", p, "-map", "0:a", "-c", "copy", "-f", "md5", "-"], capture_output=True).stdout
    assert r["codec"] == "aac" and r["path"].endswith(".m4a") and md5(f) == md5(r["path"])
