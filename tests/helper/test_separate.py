"""Tests of helper/separate.py without PyTorch: a stand-in for the network says exactly what has to come out.

Run with: python -m unittest discover -s tests/helper
"""
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "helper"))
import separate as sep  # noqa: E402


class Net:
    """Each stem is a fixed share of the input. Its mean is taken out before and added to each stem after, as Demucs is used to."""

    segment = 44100
    fingerprint = "fake"

    def __init__(self, names=sep.STEMS, parts=1, fail=lambda n, device: None):
        self.names, self.parts, self.fail = list(names), [None] * parts, fail
        self.weights = np.ones((parts, len(names))) / parts
        self.share = np.arange(1, len(names) + 1) / sum(range(1, len(names) + 1))
        self.calls, self.devices, self.log = 0, [], []

    def usable(self):
        return True

    def start(self, i, device):
        self.log.append(("start", i, device))

    def rest(self, i):
        self.log.append(("rest", i))

    def clean(self):
        self.log.append(("clean",))

    def apply(self, i, x, device):
        self.calls += 1
        self.devices.append(device)
        assert x.dtype == np.float32 and x.shape == (2, self.segment)
        bad = self.fail(self.calls, device)
        if bad == "nan":
            return np.full((len(self.names), 2, self.segment), np.nan, np.float32)
        if bad:
            raise bad
        return self.share[:, None, None].astype(np.float32) * x[None]


class Separating(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        self.out = Path(self.dir.name) / "out"
        self.out.mkdir()
        self.said = []
        p = mock.patch.object(sep, "say", lambda **kw: self.said.append(kw))
        p.start()
        self.addCleanup(p.stop)

    def song(self, frames, sr, ch=2):
        t = np.arange(frames) / sr
        x = np.stack([0.4 * np.sin(2 * np.pi * 440 * t), 0.3 * np.sin(2 * np.pi * 1000 * t + 1)][:ch], 1).astype("<f4")
        p = Path(self.dir.name) / "in.f32"
        x.tofile(p)
        return p, x

    def run_it(self, frames=100000, sr=48000, ch=2, net=None, shifts=1, device="auto", model="htdemucs", x=None):
        p, y = self.song(frames, sr, ch)
        if x is not None:
            x.astype("<f4").tofile(p)
        net = net or Net()
        # The function that separates has its own default, which was bound before the test began.
        with mock.patch.object(sep.separate, "__defaults__", (sep.say,)):
            sep.main(str(p), ch, sr, model, device, shifts, str(self.out), net=net)
        return y, {k: np.fromfile(self.out / f"{k}.f32", "<f4").reshape(-1, 2) for k in net.names}, net

    def add_up(self, y, x, worst, edge=600):
        """All stems together are the song, and its mean once more for every stem but one."""
        self.same(sum(y.values()), x + (len(y) - 1) * x.mean(), worst, edge)

    def same(self, a, b, worst, edge=600):
        self.assertEqual(a.shape, b.shape)
        self.assertLess(np.abs(a[edge:-edge] - b[edge:-edge]).max(), worst)

    def test_stems_add_up_to_the_song_without_seams(self):
        for sr, frames in ((44100, 200000), (48000, 200001), (96000, 150000), (22050, 50000), (44100, 44100 * 3 // 4)):
            with self.subTest(sr=sr, frames=frames):
                x, y, net = self.run_it(frames, sr)
                self.add_up(y, x, 2e-4 if sr != 44100 else 1e-5, 3000)
                for k, share in zip(net.names, net.share):
                    self.same(y[k], (x - x.mean()) * share + x.mean(), 2e-4 if sr != 44100 else 1e-5, 3000)
                self.assertEqual(sorted(p.name for p in self.out.iterdir()), sorted(f"{k}.f32" for k in net.names))

    def test_the_size_of_the_pieces_does_not_matter(self):
        results = []
        for chunk in (4096, 65536, 1 << 20):
            with mock.patch.object(sep, "CHUNK", chunk):
                results.append(self.run_it(150003, 48000)[1]["vocals"])
        for r in results[1:]:
            self.assertLess(np.abs(r - results[0]).max(), 1e-6)

    def test_short_and_mono_recordings(self):
        for frames in (1, 2, 100, 5000):
            with self.subTest(frames=frames):
                x, y, _ = self.run_it(frames, 48000)
                self.assertEqual(y["bass"].shape, (frames, 2))
                self.assertTrue(np.isfinite(y["bass"]).all())
        x, y, _ = self.run_it(100000, 48000, ch=1)
        self.add_up(y, np.repeat(x, 2, 1), 2e-4)

    def test_several_passes_and_parts_change_nothing_here(self):
        x, y, net = self.run_it(150000, 44100, net=Net(parts=3), shifts=4)
        self.add_up(y, x, 1e-5)
        self.assertEqual([e[1] for e in net.log if e[0] == "start"], [0, 1, 2])
        self.assertEqual([e[1] for e in net.log if e[0] == "rest"], [0, 1, 2])

    def test_a_full_card_goes_on_with_the_processor(self):
        x, y, net = self.run_it(200000, 44100, net=Net(fail=lambda n, d: sep.Full("out of memory") if d == "cuda" and n >= 3 else None))
        self.add_up(y, x, 1e-5)
        self.assertEqual(net.devices[:4], ["cuda"] * 4)  # two that worked, one that did not, and one more try
        self.assertEqual(set(net.devices[4:]), {"cpu"})
        self.assertEqual(self.said[-1]["device"], "cpu")

    def test_a_card_that_was_full_for_a_moment_is_used_again(self):
        x, y, net = self.run_it(200000, 44100, net=Net(fail=lambda n, d: sep.Full("out of memory") if n == 2 else None))
        self.add_up(y, x, 1e-5)
        self.assertEqual(set(net.devices), {"cuda"})

    def test_values_that_are_no_numbers(self):
        x, y, net = self.run_it(200000, 44100, net=Net(fail=lambda n, d: "nan" if d == "cuda" else None))
        self.add_up(y, x, 1e-5)
        with self.assertRaises(SystemExit):
            self.run_it(200000, 44100, net=Net(fail=lambda n, d: "nan"))
        self.assertEqual([p.name for p in self.out.iterdir() if p.suffix in (".tmp", ".part")], [])

    def test_a_damaged_sample_does_not_spread(self):
        _, x = self.song(100000, 44100)
        broken = x.copy()
        broken[50000] = np.nan
        broken[50001] = np.inf
        _, y, _ = self.run_it(100000, 44100, x=broken)
        s = sum(y.values())
        self.assertTrue(np.isfinite(s).all())
        self.assertLess(np.abs(s[:49000] - x[:49000])[600:].max(), 1e-3)

    def test_what_makes_no_sense_is_refused(self):
        for kw in ({"model": "../evil"}, {"sr": 1}, {"shifts": 0}, {"shifts": 1000}):
            with self.subTest(**kw), self.assertRaises(SystemExit):
                self.run_it(1000, **kw)
        p = Path(self.dir.name) / "odd.f32"
        for size in (0, 7):
            p.write_bytes(b"x" * size)
            with self.assertRaises(SystemExit):
                sep.main(str(p), 2, 48000, "htdemucs", "auto", 1, str(self.out), net=Net())
        with mock.patch.object(sep.shutil, "disk_usage", lambda p: mock.Mock(free=1000)), self.assertRaisesRegex(SystemExit, "not enough room"):
            self.run_it(1000)

    def test_a_model_that_was_changed_is_not_opened(self):
        f = Path(self.dir.name) / "955717e8-8726e21a.th"
        f.write_bytes(b"not the model")
        with self.assertRaisesRegex(SystemExit, "damaged"):
            sep.Demucs.check(f)
        self.assertEqual({s for _, v in sep.MODELS.values() for s in v}, set(sep.WEIGHTS))
        self.assertTrue(all(len(v) == 64 for v in sep.WEIGHTS.values()))


if __name__ == "__main__":
    unittest.main()
