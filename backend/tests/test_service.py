"""Runs the service the way the desktop app does: as a child process with its stdin held open."""
import json
import os
import subprocess
import sys
import time
import urllib.request
from pathlib import Path

import numpy as np


def test_heavy_jobs_run_while_the_parent_pipe_is_open(tmp_path):
    env = {**os.environ, "THEKA_TOKEN": "t", "THEKA_HOME": str(tmp_path)}
    p = subprocess.Popen([sys.executable, "-m", "theka"], cwd=Path(__file__).parent.parent, env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
    try:
        port = json.loads(p.stdout.readline())["port"]

        def call(path, body=None):
            r = urllib.request.Request(f"http://127.0.0.1:{port}{path}", None if body is None else json.dumps(body).encode(), {"x-theka-token": "t", "content-type": "application/json"})
            return json.loads(urllib.request.urlopen(r, timeout=20).read())

        (tmp_path / "cache").mkdir(exist_ok=True)
        src = tmp_path / "cache" / "a.f32"
        (np.random.default_rng(1).standard_normal((48000, 2)) * 0.1).astype("<f4").tofile(src)
        jid = call("/variant", {"source": {"path": str(src), "frames": 48000, "channels": 2}, "rate": 48000, "speed": 0.5, "preservePitch": True, "semitones": 0, "spectralEdits": []})["jobId"]
        end = time.time() + 30
        while (v := call(f"/jobs/{jid}"))["state"] in ("queued", "running") and time.time() < end:
            time.sleep(0.1)
        assert v["state"] == "done", v
        assert abs(v["result"]["source"]["frames"] - 96000) < 50
    finally:
        p.stdin.close()
    assert p.wait(10) == 0, "the service must exit when the app goes away"
