import numpy as np
import pytest

from conftest import SR, read_pcm, strokes, tone, tone_db, write_pcm
from theka import analysis, spectral, stretch


def spec(ref, **k):
    a = dict(start=0, end=ref["frames"], cols=1000, fft=4096, hop=512, window="hann", channel="mix")
    return spectral.spectrogram(ref, **{**a, **k})


def test_spectrogram_places_tones(tmp_path):
    x = np.concatenate([tone(1000, 1, amp=1), tone(6000, 1, amp=0.1)])
    m, info = spec(write_pcm(tmp_path / "s", x))
    hz = SR / 4096
    for col, f, db in ((len(m) // 4, 1000, 0), (3 * len(m) // 4, 6000, -20)):
        assert abs(m[col].argmax() * hz - f) < hz and abs(m[col].max() - db) < 1.5
    switch = np.argmax(m[:, round(6000 / hz)] > -30) * info["framesPerCol"]
    assert abs(switch - SR) < 2048


@pytest.mark.parametrize("window", list(spectral.WINDOWS))
def test_every_window_is_calibrated(tmp_path, window):
    f = 200 * SR / 2048
    m, _ = spec(write_pcm(tmp_path / "s", tone(f, 1, amp=1)), fft=2048, window=window)
    assert abs(m[len(m) // 2].max()) < 0.1


def test_zoomed_out_columns_keep_short_strokes(tmp_path):
    x = np.zeros(SR * 60, np.float32)
    x[SR * 30:SR * 30 + 400] = 0.8 * np.random.default_rng(0).uniform(-1, 1, 400)
    m, info = spec(write_pcm(tmp_path / "s", x), cols=200, fft=1024, hop=256)
    assert len(m) <= 200 and abs(m.max(1).argmax() * info["framesPerCol"] - SR * 30) <= info["framesPerCol"]
    assert m.max() > -40


def test_region_edit_is_confined(tmp_path, job):
    x = tone(500, 3, amp=0.3) + tone(3000, 3, amp=0.3)
    ref = write_pcm(tmp_path / "s", x, x)
    a, b = SR, 2 * SR
    e = dict(start=a, end=b, low=2500, high=3500, gainDb=-120, fftSize=2048)
    y = read_pcm(spectral.render_edits(ref, [e], SR, job))[:, 0]
    assert np.array_equal(y[:a], x[:a]) and np.array_equal(y[b:], x[b:])
    mid = y[a + 4800:b - 4800]
    assert tone_db(mid, 3000) < -70 and abs(tone_db(mid, 500) - 20 * np.log10(0.3)) < 0.05
    assert np.array_equal(read_pcm(ref)[:, 0], x)


def test_region_boost_and_long_regions_have_no_seams(tmp_path, job):
    x = tone(3000, 8, amp=0.1)
    y = read_pcm(spectral.render_edits(write_pcm(tmp_path / "s", x), [dict(start=0, end=len(x), low=1000, high=5000, gainDb=6, fftSize=2048)], SR, job))[:, 0]
    body = slice(4800, -4800)
    assert np.abs(y[body] - x[body] * 10 ** (6 / 20)).max() < 2e-4


def test_edits_stack(tmp_path, job):
    x = tone(3000, 2, amp=0.1)
    e = dict(start=0, end=len(x), low=1000, high=5000, gainDb=-6, fftSize=2048)
    y = read_pcm(spectral.render_edits(write_pcm(tmp_path / "s", x), [e, e], SR, job))[:, 0]
    assert abs(tone_db(y[9600:-9600], 3000) + 32) < 0.05


@pytest.mark.parametrize("speed", [0.8, 1.25])
def test_stretch_keeps_pitch_length_and_stroke_times(tmp_path, job, speed):
    t = np.arange(0.5, 5.5, 0.5)
    x = strokes(t, 6)
    steady = read_pcm(stretch.render_speed(write_pcm(tmp_path / "t", tone(1000, 4)), SR, speed, True, 0, job))[:, 0]
    assert abs(tone_db(steady[SR:-SR], 1000) + 6.02) < 0.2
    r = stretch.render_speed(write_pcm(tmp_path / "s", x), SR, speed, True, 0, job)
    y = read_pcm(r)[:, 0]
    assert len(y) == round(len(x) / speed)
    for s in t:  # attack position within 4 ms of where the tempo says it belongs
        c = int(s / speed * SR)
        seg = np.abs(y[c - 1200:c + 1200])
        assert abs(int(np.argmax(seg > 0.35 * seg.max())) - 1200) < 0.004 * SR


def test_varispeed_and_pitch_shift(tmp_path, job):
    ref = write_pcm(tmp_path / "s", tone(1000, 4))
    y = read_pcm(stretch.render_speed(ref, SR, 1.5, False, 0, job))[:, 0]
    assert len(y) == round(4 * SR / 1.5) and abs(tone_db(y[SR // 2:-SR // 2], 1500) + 6.02) < 0.1
    z = read_pcm(stretch.render_speed(ref, SR, 1, True, 12, job))[:, 0]
    assert len(z) == 4 * SR and abs(tone_db(z[SR:-SR], 2000) + 6.02) < 0.2


def test_align_by_waveform_is_sample_accurate(tmp_path, job):
    rng = np.random.default_rng(3)
    song = np.convolve(rng.standard_normal(SR * 12), np.ones(8) / 8, "same").astype(np.float32) * 0.2
    d = 91_237
    take = 0.3 * song[d:d + SR * 6] + strokes(np.arange(0.2, 6, 0.4), 6)
    r = analysis.align(write_pcm(tmp_path / "a", song), [0, len(song)], write_pcm(tmp_path / "b", take), [0, len(take)], SR, job)
    assert r["method"] == "waveform" and abs(r["offset"] - d) <= 1


def test_align_by_rhythm_without_bleed(tmp_path, job):
    t = np.cumsum(np.random.default_rng(5).choice([0.2, 0.3, 0.45, 0.6], 24))
    ref = strokes(t, 14, seed=1)
    k = np.arange(len(ref)) / SR
    take = np.zeros(SR * 9, np.float32)  # different instrument, same rhythm from 3 s on
    for s in t[t > 3]:
        a = int((s - 3) * SR)
        if a < len(take) - 4000:
            take[a:a + 4000] += 0.4 * np.sin(2 * np.pi * 900 * k[:4000]) * np.exp(-k[:4000] * 40)
    r = analysis.align(write_pcm(tmp_path / "a", ref), [0, len(ref)], write_pcm(tmp_path / "b", take), [0, len(take)], SR, job)
    assert abs(r["offset"] - 3 * SR) < 0.015 * SR, r


def test_beats(tmp_path, job):
    x = strokes(np.arange(0.25, 20, 0.5), 20)
    r = analysis.beats(write_pcm(tmp_path / "a", x), 0, len(x), SR, job)
    assert min(abs(r["bpm"] - b) for b in (60, 120, 240)) < 1
    near = [min(abs(b / SR - 0.25 - 0.5 * round((b / SR - 0.25) / 0.5)), 1) for b in r["beats"][2:-2]]
    assert np.median(near) < 0.03
