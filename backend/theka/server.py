import asyncio
import hmac
import json
import time
import uuid
from pathlib import Path

from fastapi import FastAPI, HTTPException, Request, Response, WebSocket, WebSocketDisconnect
from fastapi.middleware.cors import CORSMiddleware
from fastapi.responses import JSONResponse
from pydantic import BaseModel, Field

from . import analysis, config, encode, media, projects, separate, spectral
from .db import Database
from .jobs import JobManager, UserError


class Ref(BaseModel):
    path: str
    frames: int
    channels: int = Field(ge=1, le=2)


class ImportReq(BaseModel):
    path: str
    rate: int = Field(ge=8000, le=192000)


class SpectrumReq(BaseModel):
    source: Ref
    start: int
    end: int
    cols: int = Field(ge=1, le=8192)
    fft: int
    hop: int = Field(ge=1)
    window: str = "hann"
    channel: str = "mix"


class VariantReq(BaseModel):
    source: Ref
    rate: int
    speed: float
    preservePitch: bool
    semitones: float
    spectralEdits: list[dict]


class SeparateReq(BaseModel):
    source: Ref
    rate: int
    model: str
    device: str = Field(pattern="^(auto|cuda|cpu)$")
    shifts: int = Field(1, ge=1, le=5)
    name: str = ""


class AlignReq(BaseModel):
    reference: Ref
    referenceRange: list[int]
    target: Ref
    targetRange: list[int]
    rate: int


class BeatsReq(BaseModel):
    source: Ref
    start: int
    end: int
    rate: int


class EncodeReq(BaseModel):
    source: Ref
    rate: int
    settings: dict
    outPath: str
    videoSize: str = "1920x1080"
    deleteSource: bool = False


class ProjectReq(BaseModel):
    project: dict
    path: str | None = None


class PresetReq(BaseModel):
    id: str | None = None
    kind: str
    name: str
    data: dict | list


def create_app(token: str) -> FastAPI:
    config.ensure_dirs()
    app, db = FastAPI(), Database()
    sockets: set[WebSocket] = set()
    loop: asyncio.AbstractEventLoop | None = None

    def broadcast(view: dict) -> None:
        if loop and not loop.is_closed():
            loop.call_soon_threadsafe(lambda: [asyncio.ensure_future(_send(s, view)) for s in list(sockets)])

    async def _send(s: WebSocket, view: dict) -> None:
        try:
            await s.send_text(json.dumps(view))
        except Exception:
            sockets.discard(s)

    jobs = JobManager(broadcast)
    app.state.jobs, app.state.db = jobs, db
    ok = lambda t: hmac.compare_digest(t or "", token)

    @app.middleware("http")
    async def auth(req: Request, call_next):
        # Any web page could reach a loopback port, so every call must carry the launch token.
        if req.method != "OPTIONS" and not ok(req.headers.get("x-theka-token")):
            return JSONResponse({"detail": "Unauthorised"}, 401)
        return await call_next(req)

    app.add_middleware(CORSMiddleware, allow_origins=["thk://app"], allow_methods=["*"], allow_headers=["*"], expose_headers=["x-spectrum"])

    @app.exception_handler(UserError)
    async def user_error(_, e: UserError):
        return JSONResponse({"detail": str(e)}, 422)

    @app.websocket("/ws")
    async def ws(s: WebSocket):
        nonlocal loop
        if not ok(s.query_params.get("token")):
            await s.close(4401)
            return
        loop = asyncio.get_running_loop()
        await s.accept()
        sockets.add(s)
        try:
            while True:
                await s.receive_text()
        except WebSocketDisconnect:
            sockets.discard(s)

    def start(kind: str, label: str, fn, pool="light") -> dict:
        return {"jobId": jobs.submit(kind, label, fn, pool).id}

    @app.get("/health")
    def health():
        return {"ok": True}

    @app.get("/jobs/{jid}")
    def job(jid: str):
        if jid not in jobs.jobs:
            raise HTTPException(404)
        return jobs.jobs[jid].view()

    @app.delete("/jobs/{jid}")
    def cancel(jid: str):
        if j := jobs.jobs.get(jid):
            j.cancel()
        return {}

    @app.post("/probe")
    def probe(r: ImportReq):
        return media.probe(r.path)

    @app.post("/import")
    def import_(r: ImportReq):
        return start("import", Path(r.path).name, lambda j: media.import_file(r.path, r.rate, j, db))

    @app.post("/extract")
    def extract(r: ProjectReq):
        return start("extract", "Extract original audio", lambda j: media.extract_original(r.project["path"], r.path, j))

    @app.post("/peaks")
    def peaks(r: Ref):
        return Response(media.build_peaks(r.model_dump()).read_bytes(), media_type="application/octet-stream")

    @app.post("/spectrum")
    def spectrum(r: SpectrumReq):
        data, meta = spectral.cached_spectrogram(r.source.model_dump(), start=r.start, end=r.end, cols=r.cols, fft=r.fft, hop=r.hop, window=r.window, channel=r.channel)
        return Response(data, media_type="application/octet-stream", headers={"x-spectrum": json.dumps(meta)})

    @app.post("/variant")
    def variant(r: VariantReq):
        return start("variant", "Render clip", lambda j: projects.variant(r.source.model_dump(), r.rate, r.model_dump(), j))

    @app.get("/separation")
    def separation():
        gpu = None
        try:
            import torch
            if torch.cuda.is_available():
                gpu = {"name": torch.cuda.get_device_name(0), "vram": torch.cuda.get_device_properties(0).total_memory}
            ready = True
        except ImportError:
            ready = False
        return {"available": ready, "gpu": gpu, "models": separate.MODELS}

    @app.post("/separate")
    def separate_(r: SeparateReq):
        return start("separate", f"Separate {r.name}", lambda j: separate.separate(r.source.model_dump(), r.rate, r.model, r.device, r.shifts, j, db), "heavy")

    @app.post("/align")
    def align(r: AlignReq):
        return start("align", "Align clips", lambda j: analysis.align(r.reference.model_dump(), r.referenceRange, r.target.model_dump(), r.targetRange, r.rate, j))

    @app.post("/beats")
    def beats(r: BeatsReq):
        return start("beats", "Detect beats", lambda j: analysis.beats(r.source.model_dump(), r.start, r.end, r.rate, j))

    @app.post("/encode/validate")
    def validate(r: dict):
        encode.validate(r)
        return {}

    @app.post("/encode")
    def encode_(r: EncodeReq):
        encode.validate(r.settings)

        def run(j):
            try:
                return encode.encode(r.source.model_dump(), r.rate, r.settings, r.outPath, j, r.videoSize)
            finally:
                if r.deleteSource and Path(r.source.path).parent == config.BOUNCES:
                    Path(r.source.path).unlink(missing_ok=True)
        return start("encode", Path(r.outPath).name, run)

    @app.post("/project/save")
    def save(r: ProjectReq):
        return projects.save(r.path, r.project, db)

    @app.post("/project/load")
    def load(r: dict):
        p = projects.load(r["path"], db)
        return start("restore", f"Open {p['name']}", lambda j: projects.restore(p, j, db))

    @app.post("/project/collect")
    def collect(r: ProjectReq):
        return start("collect", "Collect media", lambda j: projects.collect(r.path, r.project, j))

    @app.get("/project/recent")
    def recent():
        return [r for r in db.q("SELECT * FROM recent_projects ORDER BY opened DESC LIMIT 12") if Path(r["path"]).exists()]

    @app.post("/autosave")
    def autosave(r: ProjectReq):
        projects.autosave(r.project, r.path, db)
        return {"saved": time.time()}

    @app.get("/autosave")
    def autosaves():
        return projects.autosaves(db)

    @app.post("/autosave/{pid}/restore")
    def recover(pid: str):
        row = next((r for r in projects.autosaves(db) if r["project_id"] == pid), None)
        if not row:
            raise UserError("That autosave no longer exists")
        p = json.loads(Path(row["file"]).read_text(encoding="utf-8"))
        return start("restore", f"Recover {p['name']}", lambda j: {**projects.restore(p, j, db), "path": row["project_path"]})

    @app.delete("/autosave/{pid}")
    def discard(pid: str):
        projects.clear_autosave(pid, db)
        return {}

    @app.get("/presets/{kind}")
    def presets(kind: str):
        return db.presets(kind)

    @app.post("/presets")
    def put_preset(r: PresetReq):
        pid = r.id or uuid.uuid4().hex[:12]
        db.put_preset(pid, r.kind, r.name, r.data)
        return {"id": pid}

    @app.delete("/presets/{pid}")
    def del_preset(pid: str):
        db.q("DELETE FROM presets WHERE id=?", pid)
        return {}

    @app.get("/cache")
    def cache():
        size = lambda d: sum(f.stat().st_size for f in d.rglob("*") if f.is_file())
        return {d.name: size(d) for d in (config.PCM, config.VARIANTS, config.PEAKS, config.SPECTRA, config.BOUNCES, config.STEMS)}

    @app.delete("/cache")
    def clear_cache():
        """Only removes what is rebuilt on demand while a project is open."""
        n = 0
        for d in (config.SPECTRA, config.BOUNCES):
            for f in d.iterdir():
                try:
                    n += f.stat().st_size
                    f.unlink()
                except OSError:
                    pass
        return {"freed": n}

    return app
