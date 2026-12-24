import json
import sqlite3
import threading
import time

from . import config

SCHEMA = """
CREATE TABLE IF NOT EXISTS media (hash TEXT, rate INTEGER, path TEXT, channels INTEGER, frames INTEGER, info TEXT, original TEXT, added REAL, PRIMARY KEY (hash, rate));
CREATE TABLE IF NOT EXISTS stems (key TEXT PRIMARY KEY, model TEXT, source TEXT, stems TEXT, added REAL);
CREATE TABLE IF NOT EXISTS presets (id TEXT PRIMARY KEY, kind TEXT, name TEXT, data TEXT, updated REAL);
CREATE TABLE IF NOT EXISTS recent_projects (path TEXT PRIMARY KEY, name TEXT, opened REAL);
CREATE TABLE IF NOT EXISTS autosaves (project_id TEXT PRIMARY KEY, name TEXT, file TEXT, project_path TEXT, saved REAL);
"""


class Database:
    def __init__(self, path=None):
        self._c = sqlite3.connect(path or config.DB, check_same_thread=False)
        self._c.row_factory = sqlite3.Row
        self._lock = threading.Lock()
        self._c.execute("PRAGMA journal_mode=WAL")
        self._c.executescript(SCHEMA)

    def q(self, sql: str, *args) -> list[dict]:
        with self._lock, self._c:
            return [dict(r) for r in self._c.execute(sql, args).fetchall()]

    def put_preset(self, pid: str, kind: str, name: str, data) -> None:
        self.q("INSERT OR REPLACE INTO presets VALUES (?,?,?,?,?)", pid, kind, name, json.dumps(data), time.time())

    def presets(self, kind: str) -> list[dict]:
        return [{"id": r["id"], "name": r["name"], "data": json.loads(r["data"])}
                for r in self.q("SELECT * FROM presets WHERE kind=? ORDER BY name", kind)]

    def close(self) -> None:
        self._c.close()
