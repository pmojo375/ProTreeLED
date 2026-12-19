#!/usr/bin/env python3
"""Build the host renderer and serve only the player on IPv4 loopback."""
import argparse
import json
import re
import time
import os
from pathlib import Path
import subprocess
import threading
import sys
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ROOT = Path(__file__).resolve().parent
REPLAY = ROOT / "build/replay"
LUA = ROOT / "build/replay-lua"
CUSTOM_MODE = 44
MAX_BYTES = 600 * 16000 * 4 + 8192
ASSETS = {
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


def source_times(lua):
    files = [ROOT / "Makefile"]
    for directory in (ROOT, ROOT.parent / "src", ROOT / "host", ROOT / "host/driver"):
        files.extend(p for p in directory.iterdir() if p.suffix in (".cpp", ".h"))
    if lua:
        files.extend(p for p in (ROOT.parent / "data").glob("*.lua")
                     if re.fullmatch(r"[a-zA-Z0-9_-]{1,44}\.lua", p.name) and not p.is_symlink())
    return {p: p.stat().st_mtime_ns for p in files if p.is_file()}


def describe_script(payload, filename):
    result = subprocess.run([LUA, "--lua-info"], input=payload, capture_output=True, timeout=3)
    if result.returncode:
        raise ValueError(result.stderr.decode(errors="replace").strip() or "Invalid Lua file")
    name, audio, *items = result.stdout.decode().split("\0")
    fields, meta = [], {}
    for i in range(0, len(items)-1, 4):
        key, label, hint, spec = items[i:i+4]
        lo, hi, initial, step, kind = spec.split()
        key = "lua:" + key
        fields.append([key, int(lo), int(hi), int(initial)])
        meta[key] = dict(label=label, hint=hint, step=int(step), kind=kind)
    return dict(name="Lua · " + name, audio=audio == "1", fields=fields, meta=meta, file=filename)


def refresh(server, sources, compile_native):
    if compile_native:
        target = "build/" + server.exe.name
        result = subprocess.run(["make", "-s", "-j4", target], capture_output=True, text=True)
        if result.returncode:
            print(result.stderr, file=sys.stderr)
            raise ValueError(result.stderr[:4000] or "Build failed")
    modes = json.loads(subprocess.check_output([server.exe, "--controls"], timeout=10))
    scripts = {}
    errors = []
    for path in sorted(sources):
        if path.suffix != ".lua":
            continue
        try:
            with path.open("rb") as handle:
                data = handle.read(12289)
            if len(data) > 12288 or len(modes) >= 256:
                raise ValueError("Script too large or too many modes")
            payload = len(data).to_bytes(4, "little") + data
            info = describe_script(payload, path.name)
            scripts[len(modes)] = payload
            modes.append(info)
        except (OSError, ValueError, subprocess.SubprocessError) as exc:
            errors.append(f"{path.name}: {exc}")
    if errors and hasattr(server, "catalog"):
        raise ValueError("\n".join(errors))
    server.catalog = (json.dumps(modes).encode(), scripts)
    server.status = dict(server.status, version=time.time_ns(), building=False,
                         error="\n".join(errors), lua=server.exe == LUA)


def watch(server, built):
    # Only local filesystem edits trigger builds. Lua edits just reload the catalog.
    while True:
        time.sleep(0.5)
        try:
            current = source_times(server.exe == LUA)
            if current == built:
                continue
            native = any(p.suffix != ".lua" and built.get(p) != current.get(p)
                         for p in built.keys() | current.keys())
            built = current
            server.status = dict(server.status, building=True, error="")
            refresh(server, current, native)
        except (OSError, ValueError, subprocess.SubprocessError) as exc:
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
        elif self.path == "/controls":
            self.reply(self.server.catalog[0], "application/json")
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
        command = [self.server.exe]
        script = self.server.catalog[1].get(payload[0])
        if script:
            # Reuse the desktop custom slot. Only locally discovered scripts can run.
            command.append("--lua")
            payload = script + bytes([CUSTOM_MODE]) + payload[1:]
        try:
            result = subprocess.run(command, input=payload, capture_output=True, timeout=120)
        except subprocess.TimeoutExpired:
            return self.reply(b"Render timed out. Try a shorter track.", "text/plain", 504)
        if result.returncode == 3:
            self.reply(result.stderr or b"Lua effect failed", "text/plain", 400)
        elif result.returncode == 2:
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
    parser.add_argument("--lua", action="store_true", help="Load local Lua effects from data/")
    args = parser.parse_args()
    os.chdir(ROOT)
    fastled = Path(os.environ.get("FASTLED_DIR", "../.pio/libdeps/um_pros3/FastLED"))
    if not (fastled / "src/fl/build/fl.audio+.cpp").is_file():
        raise SystemExit("Missing FastLED. Run 'pio pkg install -e um_pros3' in the repo "
                         "or set FASTLED_DIR to FastLED 3.10.10.")
    built = source_times(args.lua)
    print("Building the desktop renderer…", flush=True)
    # Serialize requests to bound memory even when comparing long recordings.
    with ThreadingHTTPServer(("127.0.0.1", args.port), Player) as server:
        server.exe = LUA if args.lua else REPLAY
        server.status = dict(watching=not args.no_watch)
        refresh(server, built, True)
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
