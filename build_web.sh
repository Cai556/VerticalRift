#!/usr/bin/env bash
# =============================================================================
#  build_web.sh —— 用 Emscripten 把 C++ 编译成可直接运行的网页版
#
#  产物：web/game.js  （SINGLE_FILE=1 会把 wasm 以 base64 内嵌进去，
#  因此双击 web/index.html 就能玩，不需要起本地服务器）
# =============================================================================
set -e

cd "$(dirname "$0")"

EMSDK_ENV="${EMSDK_ENV:-$HOME/emsdk/emsdk_env.sh}"   # 可用 EMSDK_ENV 覆盖
if [ -f "$EMSDK_ENV" ]; then
    # shellcheck disable=SC1090
    source "$EMSDK_ENV" >/dev/null 2>&1
fi

SRC=(
    src/platform/web_api.cpp
    src/game/World.cpp
    src/game/Entity.cpp
    src/game/EnemyAI.cpp
    src/render/Render.cpp
)

mkdir -p web

emcc "${SRC[@]}" \
    -I src \
    -std=c++17 \
    -O2 \
    -o web/game.js \
    -s MODULARIZE=1 \
    -s EXPORT_NAME=createRift \
    -s SINGLE_FILE=1 \
    -s ALLOW_MEMORY_GROWTH=1 \
    -s ENVIRONMENT=web \
    -s EXPORTED_RUNTIME_METHODS='["ccall","cwrap","HEAPF32","HEAP32","HEAPU8"]' \
    -s EXPORTED_FUNCTIONS='["_malloc","_free"]' \
    -s ASSERTIONS=0

echo "BUILD OK -> web/game.js"
ls -lh web/game.js
