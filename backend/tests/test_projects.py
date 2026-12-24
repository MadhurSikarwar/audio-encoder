import json
import os
import shutil
import subprocess
import sys
import threading
import urllib.request

import numpy as np
import pytest
from fastapi.testclient import TestClient

from conftest import SR, make_media, read_pcm, strokes, tone, wait
from theka import config, media, projects, separate
from theka.jobs import UserError
from theka.server import create_app


def make_project(tmp_path, job, db):
    m = media.import_file(make_media(tmp_path / "song.wav", strokes([0.2, 0.7], 2)), SR, job, db)
    m["id"] = "m1"
    recipe = dict(speed=1.25, preservePitch=True, semitones=0, spectralEdits=[dict(id="e", start=1000, end=40000, low=300, high=600, gainDb=-30, fftSize=2048)])
    v = projects.variant(m["source"], SR, recipe, job)
    clip = dict(id="c", mediaId="m1", start=0, offset=0, length=1000, **recipe, **v)
    return dict(version=1, id="p1", name="Cover", sampleRate=SR, media={"m1": m}, tracks=[dict(id="t", clips=[clip], effects=[dict(id="f", type="gate", params={"threshold": -40})])])


def test_save_load_round_trip(tmp_path, job, db):
    p = make_project(tmp_path, job, db)
    out = projects.save(str(tmp_path / "proj"), p, db)["path"]
    assert out.endswith(".theka") and projects.load(out, db) == p
    assert db.q("SELECT name FROM recent_projects")[0]["name"] == "Cover"


def test_restores_after_cache_loss_and_folder_move(tmp_path, job, db):
    p = make_project(tmp_path, job, db)
    want = read_pcm(p["tracks"][0]["clips"][0]["source"])
    a = tmp_path / "a"
    a.mkdir()
    shutil.move(tmp_path / "song.wav", a / "song.wav")
    p["media"]["m1"]["originalPath"] = str(a / "song.wav")
    projects.save(str(a / "proj.theka"), p, db)
    shutil.move(a, tmp_path / "b")
    for d in (config.PCM, config.VARIANTS, config.PEAKS):
        for f in d.iterdir():
            f.unlink()
    r = projects.restore(projects.load(str(tmp_path / "b" / "proj.theka"), db), job, db)
    assert r["missing"] == []
    assert np.allclose(read_pcm(r["project"]["tracks"][0]["clips"][0]["source"]), want, atol=1e-6)


def test_missing_and_changed_media_are_reported(tmp_path, job, db):
    p = make_project(tmp_path, job, db)
    for f in config.PCM.iterdir():
        f.unlink()
    make_media(tmp_path / "song.wav", tone(200, 1))
    assert "changed" in projects.restore(json.loads(json.dumps(p)), job, db)["missing"][0]
    os.unlink(tmp_path / "song.wav")
    assert projects.restore(p, job, db)["missing"] == ["song"]


def test_bad_project_files(tmp_path, db):
    f = tmp_path / "x.theka"
    f.write_text("{broken")
    with pytest.raises(UserError):
        projects.load(str(f), db)
    f.write_text(json.dumps({"version": 99, "project": {}}))
    with pytest.raises(UserError):
        projects.load(str(f), db)


def test_autosave_until_saved(tmp_path, job, db):
    p = make_project(tmp_path, job, db)
    projects.autosave(p, None, db)
    assert projects.autosaves(db)[0]["project_id"] == "p1"
    projects.save(str(tmp_path / "p.theka"), p, db)
    assert projects.autosaves(db) == [] and not list(config.AUTOSAVE.iterdir())


def test_variants_of_different_sources_never_collide(tmp_path, job):
    from conftest import write_pcm
    e = [dict(start=0, end=20000, low=100, high=9000, gainDb=-20, fftSize=2048)]
    r = dict(speed=1, preservePitch=True, semitones=0, spectralEdits=e)
    out = []
    for n, f in (("a", 440), ("b", 880)):
        (tmp_path / n).mkdir()
        out.append(projects.variant(write_pcm(tmp_path / n / "vocals.f32", tone(f, 1)), SR, r, job)["source"]["path"])
    assert out[0] != out[1]


def test_http_api(tmp_path):
    with TestClient(create_app("secret")) as c:
        assert c.get("/health").status_code == 401
        c.headers["x-theka-token"] = "secret"
        assert c.get("/health").json() == {"ok": True}
        f = make_media(tmp_path / "a.wav", tone(1000, 1))
        with c.websocket_connect("/ws?token=secret") as ws:
            jid = c.post("/import", json={"path": f, "rate": SR}).json()["jobId"]
            while (m := ws.receive_json())["state"] not in ("done", "failed"):
                pass
            assert m["id"] == jid and m["state"] == "done"
        src = m["result"]["source"]
        assert len(c.post("/peaks", json=src).content) > 100
        r = c.post("/spectrum", json=dict(source=src, start=0, end=SR, cols=100, fft=1024, hop=256))
        meta = json.loads(r.headers["x-spectrum"])
        assert len(r.content) == meta["cols"] * meta["bins"] * 2
        assert c.post("/spectrum", json=dict(source=src, start=0, end=SR, cols=100, fft=1000, hop=256)).status_code == 422
        bad = c.post("/import", json={"path": "nope.wav", "rate": SR}).json()["jobId"]
        wait(lambda: c.get(f"/jobs/{bad}").json()["state"] == "failed")
        pid = c.post("/presets", json={"kind": "chain", "name": "Mine", "data": [1]}).json()["id"]
        assert c.get("/presets/chain").json()[0]["data"] == [1]
        c.delete(f"/presets/{pid}")
        assert c.get("/presets/chain").json() == []


def test_service_exits_with_its_parent(tmp_path):
    env = {**os.environ, "THEKA_TOKEN": "t", "THEKA_HOME": str(tmp_path / "svc")}
    p = subprocess.Popen([sys.executable, "-m", "theka"], stdin=subprocess.PIPE, stdout=subprocess.PIPE, env=env, cwd=os.path.dirname(os.path.dirname(__file__)))
    port = json.loads(p.stdout.readline())["port"]
    req = urllib.request.Request(f"http://127.0.0.1:{port}/health", headers={"x-theka-token": "t"})
    assert wait(lambda: json.load(urllib.request.urlopen(req, timeout=10)))["ok"]
    p.stdin.close()
    assert p.wait(10) == 0


def test_segment_overlap_add_is_transparent():
    """An identity 'model' must return the input exactly, so segmentation adds nothing of its own."""
    import types

    import torch

    from theka import separate_worker as w
    model = types.SimpleNamespace(segment=1.0, to=lambda d: model, eval=lambda: model)
    bag = types.SimpleNamespace(models=None, sources=["all"], samplerate=44100, weights=[[1.0]])

    class Id(torch.nn.Module):
        segment = 1.0

        def forward(self, x):
            return x[:, None]
    bag.models = [Id()]
    import demucs.pretrained as dp
    old, dp.get_model = dp.get_model, lambda n: bag
    try:
        x = np.random.default_rng(0).uniform(-0.5, 0.5, (2, 150_000)).astype(np.float32)
        for shifts in (1, 3):
            out = {"all": np.zeros((150_000, 2), np.float32)}
            w.run(x, "id", "cpu", shifts, out, say=lambda **k: None)
            assert np.abs(out["all"].T - x).max() < 1e-5
    finally:
        dp.get_model = old


@pytest.mark.model
def test_real_separation_on_each_device(tmp_path, job, db):
    import torch
    n = SR * 9
    t = np.arange(n) / SR
    bass = 0.25 * np.sign(np.sin(2 * np.pi * 55 * t)) * (np.sin(2 * np.pi * 1 * t) > -0.5)
    pad = sum(0.06 * np.sin(2 * np.pi * f * t) for f in (440, 554, 659))
    drums = strokes(np.arange(0.25, 9, 0.5), 9) * 1.2
    mix = (bass + pad + drums).astype(np.float32)
    src = config.PCM / "mix.f32"
    np.stack([mix, mix], 1).astype("<f4").tofile(src)
    ref = {"path": str(src), "frames": n, "channels": 2}
    outs = {}
    for shifts, dev in enumerate(["cuda", "cpu"] if torch.cuda.is_available() else ["cpu"], 1):
        r = separate.separate(ref, SR, "htdemucs", dev, shifts, job, db)
        assert r["device"] == dev
        outs[dev] = {s["name"]: read_pcm(s["source"])[:, 0] for s in r["stems"]}
        assert all(len(v) == n for v in outs[dev].values())
        total = sum(outs[dev].values())
        err = 10 * np.log10(np.mean((total - mix) ** 2) / np.mean(mix ** 2))
        assert err < -12, f"stems do not add up to the mix on {dev}: {err:.1f} dB"
        corr = lambda a, b: np.corrcoef(a, b)[0, 1]
        assert corr(outs[dev]["bass"], bass) > 0.8
    assert separate.separate(ref, SR, "htdemucs", "cpu", 1, job, db)["cached"]
