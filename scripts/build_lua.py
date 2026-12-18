from SCons.Script import COMMAND_LINE_TARGETS, Import
import runpy
from pathlib import Path

Import("env")
if not set(COMMAND_LINE_TARGETS) & {"buildfs", "uploadfs", "uploadfsota", "clean"}:
    prepare = runpy.run_path(str(Path(env.subst("$PROJECT_DIR")) / "scripts/lua_runtime.py"))["prepare"]
    source = str(prepare())
    env.Append(CPPPATH=[source])
    env.BuildSources("$BUILD_DIR/tree-lua", source)
