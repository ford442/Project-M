# shellcheck shell=bash
# cpp_tidy_checks.inc.sh
#
# The clang-tidy check list CI runs, sourced by scripts/check_cpp_tidy.sh
# (src/wasm/, Emscripten compile_commands.json) and
# scripts/check_cpp_tidy_native.sh (src/libprojectM/MilkdropPreset, native
# compile_commands.json), so the two gates cannot drift apart.
#
# Narrow, hand-picked check list — deliberately not the full .clang-tidy
# groups. -checks= on the command line resets the effective list (the
# leading -* disables everything .clang-tidy would otherwise enable) before
# re-enabling just these. Excluded from the groups:
#   bugprone-easily-swappable-parameters - also off in .clang-tidy; every
#       (width, height) / EMSCRIPTEN_KEEPALIVE int-parameter export trips it.
#   performance-no-int-to-ptr - JS hands engine handles and heap offsets
#       across the boundary as integers; the casts are the contract.
#   performance-enum-size - int-backed enums mirror GL/JS integer values.
# shellcheck disable=SC2034 # used by the scripts that source this file
CPP_TIDY_CHECKS='-*,bugprone-*,-bugprone-easily-swappable-parameters,performance-*,-performance-no-int-to-ptr,-performance-enum-size,modernize-use-nullptr,readability-braces-around-statements'

# The oldest clang-tidy both gates accept (CI pins clang-tidy==22.1.8 from PyPI).
# shellcheck disable=SC2034
CPP_TIDY_MIN_MAJOR=22
