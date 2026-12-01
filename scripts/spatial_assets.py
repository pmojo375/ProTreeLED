"""Stage compressed wizard modules when PlatformIO builds a LittleFS image."""
import gzip
import shutil
from pathlib import Path

from SCons.Script import COMMAND_LINE_TARGETS, Import

Import("env")
if set(COMMAND_LINE_TARGETS) & {"buildfs", "uploadfs", "uploadfsota"}:
    source = Path(env.subst("$PROJECT_DATA_DIR"))
    stage = Path(env.subst("$BUILD_DIR")) / "tree-web"
    if stage.exists():
        shutil.rmtree(stage)
    shutil.copytree(source, stage)
    for module in ("mapping.mjs", "spatial-core.mjs"):
        path = stage / module
        path.with_suffix(".mjs.gz").write_bytes(gzip.compress(path.read_bytes(), mtime=0))
        path.unlink()
    env.Replace(PROJECT_DATA_DIR=str(stage))
