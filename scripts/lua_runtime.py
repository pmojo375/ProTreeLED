"""Prepare the same pinned Lua sources for PlatformIO and desktop tests."""
import hashlib
import io
import os
from pathlib import Path
import re
import tarfile
import urllib.request

VERSION = "5.4.8"
SHA256 = "4f18ddae154e793e46eeab727c59ef1c0c0c2b744e7b94219710d76f530629ae"
SOURCES = {s + ".c" for s in """
lapi lcode lctype ldebug ldo ldump lfunc lgc llex lmem lobject lopcodes
lparser lstate lstring ltable ltm lundump lvm lzio lauxlib lmathlib
""".split()}


def prepare():
    cache = Path(__file__).resolve().parents[1] / ".pio"
    cache.mkdir(exist_ok=True)
    name = "lua-" + VERSION
    archive = cache / (name + ".tar.gz")
    if archive.exists():
        data = archive.read_bytes()
    else:
        with urllib.request.urlopen("https://www.lua.org/ftp/" + archive.name, timeout=60) as src:
            data = src.read()
    if hashlib.sha256(data).hexdigest() != SHA256:
        raise ValueError(f"Lua archive checksum failed for {archive}")
    if not archive.exists():
        archive.write_bytes(data)
    output = cache / name
    output.mkdir(exist_ok=True)
    with tarfile.open(fileobj=io.BytesIO(data), mode="r:gz") as tar:
        for item in tar:
            target = output / Path(item.name).name
            if not item.isfile() or not item.name.startswith(name + "/src/"):
                continue
            if target.suffix != ".h" and target.name not in SOURCES:
                continue
            contents = tar.extractfile(item).read()
            if target.name == "luaconf.h":
                # Single precision on the S3. Bound recursive parser/C stack use.
                contents = re.sub(rb"#define LUA_32BITS\s+0", b"#define LUA_32BITS 1\n#define LUAI_MAXCCALLS 20", contents)
            if not target.exists() or target.read_bytes() != contents:
                target.write_bytes(contents)
    return output


if __name__ == "__main__":
    print(os.path.relpath(prepare()))
