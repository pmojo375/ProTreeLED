#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
node --test test/spatial.test.mjs
node --input-type=module - "$tmp/fixture" <<'JS'
import {writeFileSync} from 'node:fs';
import {pack,reconstruct} from './data/spatial-core.mjs';
const points=reconstruct(37,[]);
points[0]={x:.3,y:.5,z:-.4,status:'mapped',c:.9};
writeFileSync(process.argv[2],pack(points));
JS
c++ -std=c++11 -O2 -Isrc test/spatial-codec.cpp -o "$tmp/codec"
"$tmp/codec" "$tmp/fixture"
c++ -std=c++11 -O2 -Isrc test/spatial-effects.cpp src/spatialEffects.cpp -o "$tmp/effects"
"$tmp/effects"

c++ -std=c++11 -O2 -Isrc test/effect-modes.cpp -o "$tmp/modes"
"$tmp/modes"

c++ -std=c++11 -O2 -pthread -DTREE_SETTINGS_HOST_TEST -Isrc test/runtime-settings.cpp src/runtimeSettings.cpp -o "$tmp/settings"
"$tmp/settings"

c++ -std=c++11 -O2 -Isrc test/animation-primitives.cpp -o "$tmp/primitives"
"$tmp/primitives"

c++ -std=c++11 -O2 -Isrc test/frame-metrics.cpp -o "$tmp/metrics"
"$tmp/metrics"

node --test test/slider-gestures.test.cjs test/recording.test.cjs

c++ -std=c++11 -O2 -Isrc test/effect-motion.cpp -o "$tmp/motion"
"$tmp/motion"

c++ -std=c++11 -O2 -Isrc test/volumetric-effects.cpp src/volumetricEffects.cpp -o "$tmp/volume"
"$tmp/volume"

c++ -std=c++11 -O2 -Isrc test/audio_response.cpp src/audioAnalysis.cpp -o "$tmp/audio"
"$tmp/audio"

c++ -std=c++11 -O2 -pthread -Isrc test/record-buffer.cpp -o "$tmp/record-buffer"
"$tmp/record-buffer"

c++ -std=c++11 -O2 -Isrc test/liquid-slosh.cpp src/liquidSlosh.cpp -o "$tmp/slosh"
"$tmp/slosh"

c++ -std=c++11 -O2 -Isrc test/music-choreography.cpp src/musicChoreography.cpp src/audioAnalysis.cpp -o "$tmp/choreo"
"$tmp/choreo"
