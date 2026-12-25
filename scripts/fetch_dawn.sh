#!/usr/bin/env bash
# ================================================
# fetch_dawn.sh
#
# Builds Dawn, the WebGPU implementation the native ENABLE_WEBGPU build links
# (docs/adr/0002-wgsl-shader-path.md "Dawn"), from its pinned release and
# installs the shared library and headers:
#
#   scripts/fetch_dawn.sh <install-prefix> [work-dir]
#   cmake ... -DENABLE_WEBGPU=ON -DCMAKE_PREFIX_PATH=<install-prefix>
#
# The work directory (default: a temporary one, deleted afterwards) needs about
# 1.5 GB; the install takes 16 MB. Building takes about 25 CPU minutes. Does
# nothing if the prefix already has the pinned revision, so CI caches the
# prefix with this file's hash as the key.
#
# Linux, with the Vulkan backend only. Needs git, cmake, ninja, python3 and a
# C++20 compiler; at run time a Vulkan driver (Mesa's lavapipe will do).
# ================================================

set -euo pipefail

# v20261223.164059. When this moves, run the parity check (scripts/check_wgpu_parity.py).
DAWN_REVISION=5f44e9a4bbf8a56a2829486be47347f532fe0df6
DAWN_REPOSITORY=https://dawn.googlesource.com/dawn
DAWN_MIRROR=https://github.com/google/dawn

if [[ $# -lt 1 ]]; then
    echo "usage: scripts/fetch_dawn.sh <install-prefix> [work-dir]" >&2
    exit 2
fi
mkdir -p "$1"
prefix=$(cd "$1" && pwd)
stamp="$prefix/DAWN_REVISION"

if [[ -f "$stamp" && "$(cat "$stamp")" == "$DAWN_REVISION" ]]; then
    echo "fetch_dawn.sh: $prefix has Dawn $DAWN_REVISION."
    exit 0
fi

if [[ $# -ge 2 ]]; then
    mkdir -p "$2"
    work=$(cd "$2" && pwd)
else
    work=$(mktemp -d)
    trap 'rm -rf "$work"' EXIT
fi

if [[ ! -d "$work/dawn/.git" ]]; then
    git init --quiet "$work/dawn"
fi
cd "$work/dawn"
git fetch --quiet --depth 1 "$DAWN_REPOSITORY" "$DAWN_REVISION" ||
    git fetch --quiet --depth 1 "$DAWN_MIRROR" "$DAWN_REVISION"
git checkout --quiet --detach "$DAWN_REVISION"

# DAWN_FETCH_DEPENDENCIES runs tools/fetch_dawn_dependencies.py for the revisions in Dawn's DEPS.
# C++ modules: GCC with Ninja fails to scan them.
cmake -G Ninja -S . -B out \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="$prefix" \
    -DDAWN_FETCH_DEPENDENCIES=ON \
    -DDAWN_BUILD_MONOLITHIC_LIBRARY=SHARED \
    -DDAWN_ENABLE_INSTALL=ON \
    -DDAWN_BUILD_SAMPLES=OFF \
    -DDAWN_BUILD_TESTS=OFF \
    -DTINT_BUILD_TESTS=OFF \
    -DTINT_BUILD_CMD_TOOLS=OFF \
    -DDAWN_ENABLE_VULKAN=ON \
    -DDAWN_ENABLE_NULL=OFF \
    -DDAWN_ENABLE_DESKTOP_GL=OFF \
    -DDAWN_ENABLE_OPENGLES=OFF \
    -DDAWN_USE_X11=OFF \
    -DDAWN_USE_WAYLAND=OFF \
    -DDAWN_USE_GLFW=OFF \
    -DDAWN_SUPPORTS_CXX_MODULES=OFF
# The install step also copies the upstream C++ headers, which the library does not depend on.
cmake --build out --target webgpu_dawn webgpu_upstream_cpp_headers_gen --parallel
cmake --install out --strip
echo "$DAWN_REVISION" > "$stamp"
echo "fetch_dawn.sh: installed Dawn $DAWN_REVISION in $prefix."
