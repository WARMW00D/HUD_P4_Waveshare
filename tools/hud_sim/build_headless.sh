#!/usr/bin/env sh
set -eu
cd "$(dirname "$0")"
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release "$@"
cmake --build build --target hud_shot --parallel
printf 'Ready: %s/build/bin/hud_shot\n' "$PWD"
