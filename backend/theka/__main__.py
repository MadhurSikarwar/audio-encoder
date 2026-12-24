"""Starts the service on a free loopback port and prints it as one JSON line."""
import json
import os
import socket
import sys
import threading

import uvicorn

from .server import create_app


def main() -> None:
    token = os.environ.get("THEKA_TOKEN")
    if not token:
        sys.exit("THEKA_TOKEN is not set")
    app = create_app(token)
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    # Listen before announcing the port, so an early connection waits instead of being refused.
    s.listen(128)
    print(json.dumps({"ready": True, "port": s.getsockname()[1]}), flush=True)

    # The desktop app holds our stdin open. End of file means it is gone, however it died.
    # Reading it from fd 0 would hang every child process and native library that inspects the
    # inherited handle on Windows, so the watcher keeps a private copy and fd 0 becomes empty.
    alive = os.fdopen(os.dup(0), "rb", 0)
    with open(os.devnull, "rb") as null:
        os.dup2(null.fileno(), 0)

    def watch_parent() -> None:
        while alive.read(1):
            pass
        app.state.jobs.cancel_all()
        os._exit(0)

    threading.Thread(target=watch_parent, daemon=True).start()
    uvicorn.Server(uvicorn.Config(app, log_level="warning", ws_max_size=1 << 24)).run(sockets=[s])


if __name__ == "__main__":
    main()
