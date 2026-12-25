"""Tests of helper/separate.py without PyTorch: a stand-in for the network says exactly what has to come out.

Run with: python -m unittest discover -s tests/helper
"""
import hashlib
import http.server
import json
import socket
import sys
import tempfile
import threading
import unittest
from fractions import Fraction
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


def tensors(parts: dict, about: dict, change=lambda header: None) -> bytes:
    header, data = {"__metadata__": about}, b""
    for name, x in parts.items():
        header[name] = {"dtype": {"<f4": "F32", "<i8": "I64"}[x.dtype.str], "shape": list(x.shape), "data_offsets": [len(data), len(data) + x.nbytes]}
        data += x.tobytes()
    change(header)
    text = json.dumps(header).encode()
    return len(text).to_bytes(8, "little") + text + data


class Models(unittest.TestCase):
    """A model comes from the network, so it is looked at closely before it is used."""

    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        self.at = Path(self.dir.name) / "m.safetensors"

    def test_reads_what_is_in_a_file(self):
        x, y = np.arange(12, dtype="<f4").reshape(3, 4), np.array([7], dtype="<i8")
        self.at.write_bytes(tensors({"a": x, "b": y}, {"klass": "k"}))
        got, about = sep.read_tensors(self.at)
        np.testing.assert_array_equal(got["a"], x)
        np.testing.assert_array_equal(got["b"], y)
        self.assertEqual(about, {"klass": "k"})
        self.assertEqual(sep.arguments({"segment": {"_type": "fraction", "numerator": 39, "denominator": 5}, "l": [1, {"x": 2}]}), {"segment": Fraction(39, 5), "l": [1, {"x": 2}]})

    def test_refuses_what_cannot_be_right(self):
        x = np.arange(12, dtype="<f4")
        for change in (
            lambda h: h["a"].update(data_offsets=[0, 4000]),
            lambda h: h["a"].update(data_offsets=[-4, 44]),
            lambda h: h["a"].update(data_offsets=[40, 8]),
            lambda h: h["a"].update(shape=[1 << 40]),
            lambda h: h["a"].update(shape=[-12]),
            lambda h: h["a"].update(dtype="OBJECT"),
        ):
            self.at.write_bytes(tensors({"a": x}, {}, change))
            with self.assertRaises((ValueError, KeyError)):
                sep.read_tensors(self.at)
        for data in (b"", b"\x01", (1 << 60).to_bytes(8, "little") + b"{}", (2).to_bytes(8, "little") + b"no"):
            self.at.write_bytes(data)
            with self.assertRaises(ValueError):
                sep.read_tensors(self.at)

    def test_only_one_kind_of_model_is_made(self):
        with mock.patch.dict(sys.modules, {"demucs": mock.MagicMock(), "demucs.htdemucs": mock.MagicMock()}):
            net = sep.Demucs.__new__(sep.Demucs)
            net.files, net.names, net.torch = [self.at], sep.STEMS, mock.MagicMock()
            self.at.write_bytes(tensors({"a": np.zeros(1, "<f4")}, {"klass": "os.system", "args": "[]", "kwargs": "{}"}))
            with self.assertRaisesRegex(SystemExit, "another kind"):
                net.load()

    def test_every_file_has_a_checksum_and_a_fixed_revision(self):
        self.assertEqual({s for m in sep.MODELS.values() for s in m[3]}, set(sep.WEIGHTS))
        self.assertTrue(all(len(v) == 64 for v in sep.WEIGHTS.values()))
        self.assertTrue(all(len(m[2]) == 40 for m in sep.MODELS.values()))
        self.assertTrue(sep.HUB.startswith("https://"))


class Download(unittest.TestCase):
    """The parts of a download that go wrong, with a server of our own."""

    def setUp(self):
        self.data = bytes(range(256)) * 4000
        self.digest = hashlib.sha256(self.data).hexdigest()
        self.asked, self.cut, self.sent = [], 0, self.data
        test = self

        class Handler(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                a = int((self.headers.get("Range") or "bytes=0-")[6:].split("-")[0])
                test.asked.append(a)
                if a >= len(test.sent):
                    self.send_error(416)
                    return
                self.send_response(206 if a else 200)
                self.send_header("Content-Length", str(len(test.sent) - a))
                self.end_headers()
                body = test.sent[a:]
                if test.cut:  # the connection breaks
                    test.cut -= 1
                    self.wfile.write(body[: len(body) // 2])
                    self.connection.shutdown(socket.SHUT_RDWR)
                    return
                self.wfile.write(body)

            def log_message(self, *a):
                pass

        self.server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        threading.Thread(target=self.server.serve_forever, daemon=True).start()
        self.addCleanup(self.server.server_close)
        self.addCleanup(self.server.shutdown)
        self.dir = tempfile.TemporaryDirectory()
        self.addCleanup(self.dir.cleanup)
        self.to = Path(self.dir.name) / "m.safetensors"
        p = mock.patch.object(sep.time, "sleep", lambda s: None)
        p.start()
        self.addCleanup(p.stop)

    def fetch(self, digest=None):
        sep.fetch(f"http://127.0.0.1:{self.server.server_port}/m", self.to, digest or self.digest)

    def test_arrives_whole(self):
        self.fetch()
        self.assertEqual(self.to.read_bytes(), self.data)
        self.assertEqual([p.name for p in self.to.parent.iterdir()], ["m.safetensors"])

    def test_goes_on_where_it_was_broken_off(self):
        self.cut = 2
        self.fetch()
        self.assertEqual(self.to.read_bytes(), self.data)
        self.assertEqual(len(self.asked), 3)
        self.assertTrue(0 == self.asked[0] < self.asked[1] < self.asked[2])

    def test_a_whole_file_that_never_got_its_name(self):
        self.to.with_suffix(".part").write_bytes(self.data)
        self.fetch()
        self.assertEqual(self.to.read_bytes(), self.data)

    def test_another_file_gets_no_name(self):
        self.sent = self.data[:-1] + b"!"
        with self.assertRaisesRegex(SystemExit, "not the model"):
            self.fetch()
        self.assertEqual(list(self.to.parent.iterdir()), [])

    def test_no_answer(self):
        self.cut = 99
        with self.assertRaisesRegex(SystemExit, "could not be downloaded|not the model"):
            self.fetch()
        self.assertFalse(self.to.exists())


if __name__ == "__main__":
    unittest.main()
