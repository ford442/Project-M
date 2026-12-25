#!/usr/bin/env bash
# Configure, build, and install libprojectM static libraries for Emscripten.
#
# Produces install/lib/libprojectM-4.a and install/lib/libprojectM-4-playlist.a,
# which scripts/build_wasm_smoke_wrapper.sh links into the browser bundle.
#
# Prerequisites:
#   - Emscripten SDK activated (source /path/to/emsdk/emsdk_env.sh)
#   - git submodules initialized (vendor/projectm-eval)
#
# Usage: run scripts/build_wasm.sh, which calls this, links the wrapper and
# checks the result. Standalone (libraries only):
#   source /path/to/emsdk/emsdk_env.sh
#   INSTALL_DIR=install CMAKE_BUILD_DIR=cmake-build-wasm \
#     scripts/build_wasm_install.sh

set -euo pipefail

PROJECT_ROOT="${PROJECT_ROOT:-$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)}"
INSTALL_DIR="${INSTALL_DIR:-"$PROJECT_ROOT/install"}"
CMAKE_BUILD_DIR="${CMAKE_BUILD_DIR:-"$PROJECT_ROOT/cmake-build-wasm"}"
BUILD_TESTING="${BUILD_TESTING:-OFF}"
ENABLE_OPENMP="${ENABLE_OPENMP:-ON}"
GTEST_DIR="${GTEST_DIR:-}"
# Release defines NDEBUG, so assert() is compiled out of the shipped wasm (the
# build used to pass no build type at all, which left every assert live).
CMAKE_BUILD_TYPE="${CMAKE_BUILD_TYPE:-Release}"
# Whole-program LTO: the static libs become LLVM bitcode (scripts/build_wasm.sh
# --lto). The projectM_wasm target takes the setting from this configure, so
# this is the only place it is chosen. See cmake/EmscriptenWasmFlags.cmake.
PROJECTM_WASM_LTO="${PROJECTM_WASM_LTO:-0}"

if ! command -v emcc >/dev/null 2>&1; then
    cat >&2 <<'EOF'
ERROR: emcc not found. Activate the Emscripten SDK first, e.g.:

  source /path/to/emsdk/emsdk_env.sh
  emcc -v

Recommended SDK: 6.0.6, the version CI pins (see docs/EMSCRIPTEN.md).
EOF
    exit 1
fi

# No "libs already present, skip" shortcut: that is how a deploy shipped
# libraries older than the sources. The configure + build below is incremental,
# so re-running it on an up-to-date tree costs seconds, not a rebuild.
projectm_lib="$INSTALL_DIR/lib/libprojectM-4.a"
playlist_lib="$INSTALL_DIR/lib/libprojectM-4-playlist.a"

cd "$PROJECT_ROOT"
git submodule update --init --recursive

ensure_libomp() {
    if [[ -f "$PROJECT_ROOT/libomp.a" || -f "$PROJECT_ROOT/omp/libomp.a" ]]; then
        return 0
    fi
    if [[ -f "$PROJECT_ROOT/omp/omp.zip" ]]; then
        echo "=== Unpacking prebuilt libomp from omp/omp.zip ===" >&2
        unzip -o -q "$PROJECT_ROOT/omp/omp.zip" -d "$PROJECT_ROOT/omp/"
        return 0
    fi
    return 1
}

if [[ "$ENABLE_OPENMP" == "ON" ]]; then
    if ! ensure_libomp; then
        echo "=== Building libomp.a for Emscripten ===" >&2
        EMSDK_ROOT="${EMSDK_ROOT:-${EMSDK:-}}" \
            bash "$PROJECT_ROOT/scripts/build_libomp_emscripten.sh"
    fi
fi

cmake_args=(
    -G Ninja
    -S "$PROJECT_ROOT"
    -B "$CMAKE_BUILD_DIR"
    -DCMAKE_INSTALL_PREFIX="$INSTALL_DIR"
    -DBUILD_TESTING="$BUILD_TESTING"
    -DENABLE_OPENMP="$ENABLE_OPENMP"
    -DCMAKE_BUILD_TYPE="$CMAKE_BUILD_TYPE"
    # scripts/check_cpp_tidy.sh reads the src/wasm/ entries.
    -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
)
if [[ "$PROJECTM_WASM_LTO" == "1" ]]; then
    cmake_args+=(-DPROJECTM_WASM_LTO=ON)
else
    cmake_args+=(-DPROJECTM_WASM_LTO=OFF)
fi

if [[ "${PROJECTM_WASM_DEBUG_INFO:-0}" == "1" ]]; then
    cmake_args+=(-DPROJECTM_WASM_DEBUG_INFO=ON)
else
    cmake_args+=(-DPROJECTM_WASM_DEBUG_INFO=OFF)
fi

# The webgpu flavor (scripts/build_wasm.sh --flavor webgpu): the WebGPU device and the WGSL
# generator in the libraries, which the WebGL 2 bundle does not carry.
if [[ "${PROJECTM_WASM_WEBGPU:-0}" == "1" ]]; then
    cmake_args+=(-DENABLE_WEBGPU=ON -DENABLE_WGSL_EMIT=ON)
else
    cmake_args+=(-DENABLE_WEBGPU=OFF -DENABLE_WGSL_EMIT=OFF)
fi

if [[ -n "$GTEST_DIR" ]]; then
    cmake_args+=(-DGTest_DIR="$GTEST_DIR")
fi

echo "=== Configuring Emscripten build (install -> $INSTALL_DIR) ===" >&2
emcmake cmake "${cmake_args[@]}"

echo "=== Building and installing libprojectM ===" >&2
cmake --build "$CMAKE_BUILD_DIR" --parallel
cmake --install "$CMAKE_BUILD_DIR"

for required in "$projectm_lib" "$playlist_lib"; do
    if [[ ! -s "$required" ]]; then
        echo "ERROR: expected $required after install" >&2
        exit 1
    fi
done

echo "Installed WASM static libraries:"
ls -lh "$projectm_lib" "$playlist_lib"
