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
    print(json.dumps({"ready": True, "port": s.getsockname()[1]}), flush=True)

    def watch_parent() -> None:
        # The desktop app holds our stdin open. End of file means it is gone, however it died.
        while sys.stdin.buffer.read(1):
            pass
        app.state.jobs.cancel_all()
        os._exit(0)

    threading.Thread(target=watch_parent, daemon=True).start()
    uvicorn.Server(uvicorn.Config(app, log_level="warning", ws_max_size=1 << 24)).run(sockets=[s])


if __name__ == "__main__":
    main()
