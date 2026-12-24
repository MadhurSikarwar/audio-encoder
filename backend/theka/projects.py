"""Project files, autosave and cache restoration."""
import json
import os
import shutil
import time
from pathlib import Path

from . import config
from .jobs import Job, UserError
from .media import build_peaks, content_hash, decode, probe
from .pcm import atomic_path, source_ref
from .separate import separate
from .spectral import render_edits
from .stretch import render_speed

VERSION = 1


def variant(base: dict, sr: int, recipe: dict, job: Job) -> dict:
    """Renders a clip recipe. `dry` has the same timing without spectral edits, for A/B."""
    sp = (sr, float(recipe["speed"]), bool(recipe["preservePitch"]), float(recipe["semitones"]), job)
    dry = render_speed(base, *sp)
    edits = recipe["spectralEdits"]
    src = render_speed(render_edits(base, edits, sr, job), *sp) if edits else dry
    for r in (dry, src):
        build_peaks(r, job)
    return {"source": src, "dry": dry}


def write_json(path: Path, data) -> None:
    with atomic_path(path) as tmp:
        with open(tmp, "w", encoding="utf-8") as f:
            json.dump(data, f, ensure_ascii=False, separators=(",", ":"))
            f.flush()
            os.fsync(f.fileno())


def save(path: str, project: dict, db) -> dict:
    p = Path(path)
    if p.suffix != ".theka":
        p = p.with_name(p.name + ".theka")
    data = json.loads(json.dumps(project))
    for m in data["media"].values():
        try:  # relative paths let the folder move between drives
            m["relativePath"] = os.path.relpath(m["originalPath"], p.parent)
        except ValueError:
            pass
    write_json(p, {"app": "theka", "version": VERSION, "project": data})
    db.q("INSERT OR REPLACE INTO recent_projects VALUES (?,?,?)", str(p), project["name"], time.time())
    clear_autosave(project["id"], db)
    return {"path": str(p)}


def load(path: str, db) -> dict:
    try:
        d = json.loads(Path(path).read_text(encoding="utf-8"))
        project = d["project"]
    except FileNotFoundError:
        raise UserError(f"Project not found: {path}")
    except (ValueError, KeyError):
        raise UserError(f"{Path(path).name} is not a Theka project")
    if d.get("version", 0) > VERSION:
        raise UserError("This project was made with a newer version of Theka")
    for m in project["media"].values():
        rel = m.pop("relativePath", None)
        if rel and not Path(m["originalPath"]).exists() and (Path(path).parent / rel).exists():
            m["originalPath"] = str((Path(path).parent / rel).resolve())
    db.q("INSERT OR REPLACE INTO recent_projects VALUES (?,?,?)", str(path), project["name"], time.time())
    return project


def restore(project: dict, job: Job, db) -> dict:
    """Rebuilds any cache entry the project needs. Returns the project plus media that could not be found."""
    sr, missing = project["sampleRate"], []
    media = project["media"]
    order = sorted(media.values(), key=lambda m: m["kind"] == "stem")
    for i, m in enumerate(order):
        job.update(0.8 * i / max(1, len(order)), f"Checking {m['name']}")
        src = m["source"]
        if not Path(src["path"]).exists():
            if m["kind"] == "stem":
                parent = media.get(m["stem"]["parentId"])
                if not parent or not Path(parent["source"]["path"]).exists():
                    missing.append(m["name"])
                    continue
                job.update(None, f"Separating {parent['name']} again")
                res = separate(parent["source"], sr, m["stem"]["model"], "auto", 1, _Sub(job), db)
                m["source"] = next(s["source"] for s in res["stems"] if s["name"] == m["stem"]["name"])
            else:
                if not Path(m["originalPath"]).exists():
                    missing.append(m["name"])
                    continue
                if content_hash(m["originalPath"], job) != m["hash"]:
                    missing.append(f"{m['name']} (file has changed)")
                    continue
                out = config.PCM / f"{m['hash']}_{sr}.f32"
                info = probe(m["originalPath"])
                decode(m["originalPath"], out, sr, info, _Sub(job))
                m["source"] = source_ref(out, min(2, info["channels"]))
        build_peaks(m["source"], job)
    clips = [c for t in project["tracks"] for c in t["clips"]]
    for i, c in enumerate(clips):
        m = media.get(c["mediaId"])
        if not m or not Path(m["source"]["path"]).exists():
            continue
        if not (Path(c["source"]["path"]).exists() and Path(c["dry"]["path"]).exists()):
            c.update(variant(m["source"], sr, c, _Sub(job)))
        job.update(0.8 + 0.2 * (i + 1) / len(clips))
    return {"project": project, "missing": missing}


class _Sub:
    """Lets nested work own processes and check for cancel without moving the parent's progress bar."""

    def __init__(self, job: Job):
        self._j = job
        self.check, self.popen = job.check, job.popen

    def update(self, progress=None, message=None):
        self._j.check()


def collect(path: str, project: dict, job: Job) -> dict:
    """Copies original recordings next to the project file."""
    folder = Path(path).with_suffix("").with_name(Path(path).stem + " media")
    folder.mkdir(exist_ok=True)
    items = [m for m in project["media"].values() if m["kind"] != "stem"]
    out = {}
    for i, m in enumerate(items):
        src = Path(m["originalPath"])
        if src.parent == folder or not src.exists():
            continue
        dst = folder / src.name
        k = 1
        while dst.exists() and content_hash(str(dst), job) != m["hash"]:
            dst = folder / f"{src.stem} {k}{src.suffix}"
            k += 1
        if not dst.exists():
            with atomic_path(dst) as tmp:
                shutil.copyfile(src, tmp)
        out[m["id"]] = str(dst)
        job.update((i + 1) / len(items), f"Copied {src.name}")
    return {"paths": out, "folder": str(folder)}


def autosave(project: dict, project_path: str | None, db) -> None:
    f = config.AUTOSAVE / f"{project['id']}.json"
    write_json(f, project)
    db.q("INSERT OR REPLACE INTO autosaves VALUES (?,?,?,?,?)", project["id"], project["name"], str(f), project_path, time.time())


def clear_autosave(pid: str, db) -> None:
    for r in db.q("SELECT file FROM autosaves WHERE project_id=?", pid):
        Path(r["file"]).unlink(missing_ok=True)
    db.q("DELETE FROM autosaves WHERE project_id=?", pid)


def autosaves(db) -> list[dict]:
    return [r for r in db.q("SELECT * FROM autosaves ORDER BY saved DESC") if Path(r["file"]).exists()]
