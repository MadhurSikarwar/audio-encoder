"""Background jobs with progress, cancellation and child-process ownership."""
import subprocess
import threading
import traceback
import uuid
from concurrent.futures import ThreadPoolExecutor
from typing import Any, Callable

from .config import NO_WINDOW


class JobCancelled(Exception):
    pass


class UserError(Exception):
    """An expected failure whose message is shown to the user as is."""


class Job:
    def __init__(self, kind: str, label: str, notify: Callable[["Job"], None]):
        self.id, self.kind, self.label = uuid.uuid4().hex[:12], kind, label
        self.state, self.progress, self.message = "queued", 0.0, ""
        self.result: Any = None
        self.error: str | None = None
        self._cancel = threading.Event()
        self._procs: set[subprocess.Popen] = set()
        self._lock = threading.Lock()
        self._notify, self._last = notify, -1.0

    def check(self) -> None:
        if self._cancel.is_set():
            raise JobCancelled()

    def update(self, progress: float | None = None, message: str | None = None) -> None:
        self.check()
        changed = message is not None and message != self.message
        if message is not None:
            self.message = message
        if progress is not None:
            self.progress = max(0.0, min(1.0, progress))
        if changed or abs(self.progress - self._last) >= 0.005:
            self._last = self.progress
            self._notify(self)

    def cancel(self) -> None:
        self._cancel.set()
        with self._lock:
            for p in self._procs:
                if p.poll() is None:
                    p.kill()

    @property
    def cancelled(self) -> bool:
        return self._cancel.is_set()

    def popen(self, cmd: list[str], **kw) -> subprocess.Popen:
        """Starts a child that dies with the job."""
        self.check()
        p = subprocess.Popen(cmd, creationflags=NO_WINDOW, **kw)
        with self._lock:
            self._procs.add(p)
        if self._cancel.is_set():
            p.kill()
        return p

    def view(self) -> dict:
        return {k: getattr(self, k) for k in ("id", "kind", "label", "state", "progress", "message", "result", "error")}


class JobManager:
    def __init__(self, broadcast: Callable[[dict], None] = lambda _: None):
        self.jobs: dict[str, Job] = {}
        self.broadcast = broadcast
        self._pools = {
            "light": ThreadPoolExecutor(3, "light"),
            # One separation at a time: two models would not fit in 6 GB of VRAM.
            "heavy": ThreadPoolExecutor(1, "heavy"),
        }

    def submit(self, kind: str, label: str, fn: Callable[[Job], Any], pool: str = "light") -> Job:
        job = Job(kind, label, lambda j: self.broadcast(j.view()))
        self.jobs[job.id] = job
        for old in [j for j in self.jobs.values() if j.state in ("done", "failed", "cancelled")][:-50]:
            self.jobs.pop(old.id, None)
        self.broadcast(job.view())
        self._pools[pool].submit(self._run, job, fn)
        return job

    def _run(self, job: Job, fn: Callable[[Job], Any]) -> None:
        try:
            job.check()
            job.state = "running"
            job.update(0.0)
            job.result = fn(job)
            job.state, job.progress = "done", 1.0
        except BaseException as e:
            if job.cancelled or isinstance(e, JobCancelled):
                job.state = "cancelled"
            else:
                job.state, job.error = "failed", str(e) or type(e).__name__
                if not isinstance(e, UserError):
                    traceback.print_exc()
        self.broadcast(job.view())

    def cancel_all(self) -> None:
        for j in list(self.jobs.values()):
            if j.state in ("queued", "running"):
                j.cancel()
