#!/usr/bin/env bash
# ================================================
# check_cpp_tidy_native.sh
#
# clang-tidy over src/libprojectM/MilkdropPreset/ with the native (gcc/g++)
# command lines: the same narrow check list scripts/check_cpp_tidy.sh runs
# over src/wasm/ (scripts/cpp_tidy_checks.inc.sh), against the
# compile_commands.json of a native CMake build dir. MilkdropPreset is
# already -Werror (ENABLE_WERROR_RATCHET) and is where preset and shader work
# lands, so it is the first native directory. Widen one directory at a time,
# like scripts/check_cpp_format.sh's PATHS list: add it to DIRS once it is
# clean. Do not switch this to the repo-wide .clang-tidy list.
#
# Usage:
#   scripts/check_cpp_tidy_native.sh [cmake build dir]
#   (defaults to $PROJECT_ROOT/cmake-build, as build_linux.yml configures it)
#
# The build dir must be configured with -DCMAKE_EXPORT_COMPILE_COMMANDS=ON
# and built (the MilkdropPreset TUs include generated headers such as
# MilkdropStaticShaders.hpp).
#
# Environment:
#   CLANG_TIDY         clang-tidy binary to use
#   CPP_TIDY_REQUIRED  set to 1 to fail instead of skipping when a
#                      prerequisite is missing (CI sets this)
#
# Exit codes:
#   0 - every checked file is clean, or a prerequisite is missing and
#       CPP_TIDY_REQUIRED is not 1
#   1 - clang-tidy found a diagnostic, or a prerequisite is missing and
#       CPP_TIDY_REQUIRED=1
# ================================================

set -euo pipefail

PROJECT_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$PROJECT_ROOT"

BUILD_DIR="${1:-$PROJECT_ROOT/cmake-build}"
DIRS=(src/libprojectM/MilkdropPreset)

# shellcheck source=scripts/cpp_tidy_checks.inc.sh
source "$PROJECT_ROOT/scripts/cpp_tidy_checks.inc.sh"

missing_prerequisite() {
    echo "check_cpp_tidy_native.sh: $*" >&2
    if [[ "${CPP_TIDY_REQUIRED:-0}" == "1" ]]; then
        exit 1
    fi
    echo "check_cpp_tidy_native.sh: skipping (set CPP_TIDY_REQUIRED=1 to make this fatal)." >&2
    exit 0
}

clang_tidy_major() {
    "$1" --version 2>/dev/null | sed -n 's/.*version \([0-9][0-9]*\)\..*/\1/p' | head -n1
}

if [[ -n "${CLANG_TIDY:-}" ]]; then
    major="$(clang_tidy_major "$CLANG_TIDY")"
    if [[ -z "$major" || "$major" -lt "$CPP_TIDY_MIN_MAJOR" ]]; then
        missing_prerequisite "CLANG_TIDY=$CLANG_TIDY is not clang-tidy >= $CPP_TIDY_MIN_MAJOR."
    fi
else
    for candidate in clang-tidy clang-tidy-24 clang-tidy-23 clang-tidy-22; do
        if command -v "$candidate" >/dev/null 2>&1; then
            major="$(clang_tidy_major "$candidate")"
            if [[ -n "$major" && "$major" -ge "$CPP_TIDY_MIN_MAJOR" ]]; then
                CLANG_TIDY="$candidate"
                break
            fi
        fi
    done
    if [[ -z "${CLANG_TIDY:-}" ]]; then
        missing_prerequisite "no clang-tidy >= $CPP_TIDY_MIN_MAJOR on PATH (python3 -m pip install clang-tidy==22.1.8)."
    fi
fi

if [[ ! -s "$BUILD_DIR/compile_commands.json" ]] || ! grep -q 'src/libprojectM/MilkdropPreset/' "$BUILD_DIR/compile_commands.json"; then
    missing_prerequisite "$BUILD_DIR/compile_commands.json has no MilkdropPreset entries (configure with -DCMAKE_EXPORT_COMPILE_COMMANDS=ON)."
fi
if grep -q 'em++' "$BUILD_DIR/compile_commands.json"; then
    missing_prerequisite "$BUILD_DIR is an Emscripten build dir; this script reads a native one (scripts/check_cpp_tidy.sh reads that)."
fi
if [[ ! -f "$BUILD_DIR/src/libprojectM/MilkdropPreset/MilkdropStaticShaders.hpp" ]]; then
    missing_prerequisite "$BUILD_DIR is not built yet (generated headers missing); build it first."
fi

files=()
for dir in "${DIRS[@]}"; do
    while IFS= read -r -d '' f; do
        files+=("$f")
    done < <(find "$dir" -name '*.cpp' -print0 | sort -z)
done
if [[ ${#files[@]} -eq 0 ]]; then
    echo "check_cpp_tidy_native.sh: no .cpp files under ${DIRS[*]}" >&2
    exit 1
fi

# Only report diagnostics in the checked directories' own headers.
HEADER_FILTER="$(printf '%s|' "${DIRS[@]/#/\/}")"
HEADER_FILTER="(${HEADER_FILTER%|})/"

echo "Running $CLANG_TIDY ($("$CLANG_TIDY" --version | sed -n 's/.*version \([0-9.]*\).*/\1/p' | head -n1)) over ${#files[@]} file(s) in ${DIRS[*]}"
echo "  checks: $CPP_TIDY_CHECKS"

failed=0
for f in "${files[@]}"; do
    if ! "$CLANG_TIDY" --quiet --header-filter="$HEADER_FILTER" --checks="$CPP_TIDY_CHECKS" \
        --warnings-as-errors='*' -p "$BUILD_DIR" "$f"; then
        failed=1
    fi
done

if [[ "$failed" -ne 0 ]]; then
    echo "" >&2
    echo "check_cpp_tidy_native.sh: clang-tidy found issues in one or more files above." >&2
    exit 1
fi

echo "clang-tidy clean over ${DIRS[*]} for: $CPP_TIDY_CHECKS"
