#!/usr/bin/env python3
"""Build the host renderer and serve only the player on IPv4 loopback."""
import argparse
import os
from pathlib import Path
import subprocess
import threading
import sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ROOT = Path(__file__).resolve().parent
REPLAY = ROOT / "build/replay"
MAX_BYTES = 600 * 16000 * 4 + 8192
ASSETS = {
    "/": ("index.html", "text/html"),
    "/style.css": ("style.css", "text/css"),
    "/app.js": ("app.js", "text/javascript"),
    "/audio.mjs": ("audio.mjs", "text/javascript"),
}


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

    def do_GET(self):
        if not self.local():
            self.send_error(403)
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
    args = parser.parse_args()
    os.chdir(ROOT)
    fastled = Path(os.environ.get("FASTLED_DIR", "../.pio/libdeps/um_pros3/FastLED"))
    if not (fastled / "src/fl/build/fl.audio+.cpp").is_file():
        raise SystemExit("Missing FastLED. Run 'pio pkg install -e um_pros3' in the repo "
                         "or set FASTLED_DIR to FastLED 3.10.10.")
    print("Building the desktop renderer…", flush=True)
    subprocess.run(["make", "-s", "-j4"], check=True)
    # Serialize requests to bound memory even when comparing long recordings.
    with ThreadingHTTPServer(("127.0.0.1", args.port), Player) as server:
        server.controls = subprocess.check_output([REPLAY, "--controls"])
        server.url = f"http://127.0.0.1:{server.server_port}"
        print(f"Open {server.url}  ·  Ctrl+C to stop", flush=True)
        try:
            server.serve_forever()
        except KeyboardInterrupt:
            pass


if __name__ == "__main__":
    main()
