#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
root=$PWD
lua=$root/$(python3 scripts/lua_runtime.py)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
(
  cd "$tmp"
  cc -std=c99 -O2 -I"$lua" -c "$lua"/*.c
  c++ -std=c++11 -O2 -Wall -Wextra -I"$root/src" -I"$lua" \
    "$root/test/lua-effects.cpp" "$root/src/luaEffect.cpp" "$root/src/spatialEffects.cpp" \
    ./*.o -lm -o test-lua
)
"$tmp/test-lua"
