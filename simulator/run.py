#!/usr/bin/env python3
"""Build the host renderer and serve only the player on IPv4 loopback."""
import argparse
import json
import time
import os
from pathlib import Path
import subprocess
import threading
import sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ROOT = Path(__file__).resolve().parent
REPLAY = ROOT / "build/replay"
MAX_BYTES = 600 * 32000 * 4 + 8192
ASSETS = {
    "/director": ("../data/director.html", "text/html"),
    "/stage.mjs": ("../data/stage.mjs", "text/javascript"),
    "/stage.css": ("../data/stage.css", "text/css"),
    "/": ("index.html", "text/html"),
    "/style.css": ("style.css", "text/css"),
    "/data/spatial-core.mjs": ("../data/spatial-core.mjs", "text/javascript"),
    "/mic-check.mjs": ("mic-check.mjs", "text/javascript"),
    "/geometry.mjs": ("geometry.mjs", "text/javascript"),
    "/help.mjs": ("help.mjs", "text/javascript"),
    "/tooltips.mjs": ("tooltips.mjs", "text/javascript"),
    "/app.js": ("app.js", "text/javascript"),
    "/audio.mjs": ("audio.mjs", "text/javascript"),
}


def source_times():
    files = [ROOT / "Makefile"]
    for directory in (ROOT, ROOT.parent / "src", ROOT / "host", ROOT / "host/driver"):
        files.extend(p for p in directory.iterdir() if p.suffix in (".cpp", ".h"))
    return {p: p.stat().st_mtime_ns for p in files if p.is_file()}


def watch(server, built):
    # Only local filesystem edits trigger builds. A browser request never
    # supplies paths, compiler arguments or source code.
    while True:
        time.sleep(0.5)
        try:
            current = source_times()
            if current == built:
                continue
            built = current
            server.status = dict(server.status, building=True, error="")
            result = subprocess.run(["make", "-s", "-j4"], capture_output=True, text=True)
            if result.returncode:
                print(result.stderr, file=sys.stderr)
                server.status = dict(server.status, building=False, error=result.stderr[:4000])
                continue
            server.controls = subprocess.check_output([REPLAY, "--controls"], timeout=10)
            server.status = dict(server.status, version=REPLAY.stat().st_mtime_ns,
                                 building=False, error="")
        except (OSError, subprocess.SubprocessError) as exc:
            server.status = dict(server.status, building=False, error=str(exc))


class Player(BaseHTTPRequestHandler):
    render_lock = threading.Lock()

    def reply(self, body, mime, status=200):
        self.send_response(status)
        self.send_header("Content-Type", mime)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("Content-Security-Policy",
                         "default-src 'self'; frame-ancestors 'none'; object-src 'none'; img-src 'self' data:")
        self.end_headers()
        try:
            self.wfile.write(body)
        except (BrokenPipeError, ConnectionResetError):
            pass

    def local(self):
        return self.headers.get("Host") == f"127.0.0.1:{self.server.server_port}"

    def log_request(self, code="-", size="-"):
        if self.path != "/build":
            super().log_request(code, size)

    def do_GET(self):
        if not self.local():
            self.send_error(403)
        elif self.path == "/build":
            self.reply(json.dumps(self.server.status).encode(), "application/json")
        elif self.path == "/show-schema":
            schema = subprocess.check_output([REPLAY, "--stage"], timeout=10)
            self.reply(b'{"desktop":true,' + schema[1:], "application/json")
        elif self.path == "/controls":
            self.reply(self.server.controls, "application/json")
        elif self.path in ASSETS:
            name, mime = ASSETS[self.path]
            self.reply((ROOT / name).read_bytes(), mime)
        else:
            self.send_error(404)

    def do_POST(self):
        if (not self.local() or self.headers.get("Origin") != self.server.url
                or self.headers.get("Content-Type") != "application/octet-stream"):
            return self.send_error(403)
        if self.path != "/render":
            return self.send_error(404)
        try:
            size = int(self.headers.get("Content-Length", ""))
        except ValueError:
            return self.send_error(400)
        if not 0 < size <= MAX_BYTES:
            return self.send_error(413)
        with self.render_lock:
            self.render(size)

    def render(self, size):
        payload = self.rfile.read(size)
        if len(payload) != size:
            return self.send_error(400)
        try:
            result = subprocess.run([REPLAY], input=payload, capture_output=True, timeout=120)
        except subprocess.TimeoutExpired:
            return self.reply(b"Render timed out. Try a shorter track.", "text/plain", 504)
        if result.returncode == 2:
            self.reply(b"Invalid map. Use a 500 LED T3D1 file from /xyz-file.", "text/plain", 400)
        elif result.returncode:
            sys.stderr.buffer.write(result.stderr)
            self.reply(b"Replay failed. Check the terminal for details.", "text/plain", 500)
        else:
            self.reply(result.stdout, "application/octet-stream")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", type=int, default=8765)
    parser.add_argument("--no-watch", action="store_true", help="Build just once at startup")
    args = parser.parse_args()
    os.chdir(ROOT)
    fastled = Path(os.environ.get("FASTLED_DIR", "../.pio/libdeps/um_pros3/FastLED"))
    if not (fastled / "src/fl/build/fl.audio+.cpp").is_file():
        raise SystemExit("Missing FastLED. Run 'pio pkg install -e um_pros3' in the repo "
                         "or set FASTLED_DIR to FastLED 3.10.10.")
    built = source_times()
    print("Building the desktop renderer…", flush=True)
    subprocess.run(["make", "-s", "-j4"], check=True)
    # Serialize requests to bound memory even when comparing long recordings.
    with ThreadingHTTPServer(("127.0.0.1", args.port), Player) as server:
        server.controls = subprocess.check_output([REPLAY, "--controls"])
        server.status = dict(version=REPLAY.stat().st_mtime_ns, watching=not args.no_watch,
                             building=False, error="")
        if not args.no_watch:
            threading.Thread(target=watch, args=(server, built), daemon=True).start()
        server.url = f"http://127.0.0.1:{server.server_port}"
        print(f"Open {server.url}  ·  Ctrl+C to stop", flush=True)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass


if __name__ == "__main__":
    main()
