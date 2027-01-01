#!/usr/bin/env bash
# ================================================
# check_web_format.sh
#
# Guards JavaScript layout with `prettier --check` against .prettierrc.json,
# over a fixed, growing list of paths. Same rollout as check_cpp_format.sh:
# most of html/ and tests/web/ predates the formatter, and reformatting all
# of it in one commit would bury every real diff in `git blame` and review.
#
# To widen PATHS: run `npx prettier --write <dir>` in a commit that does
# nothing else, add that commit's SHA to .git-blame-ignore-revs with a
# `# style(web): ...` line, then add the directory here. Never add a path that
# is not already clean, or this gate goes red for everyone.
#
# Today PATHS holds the files written after the formatter existed (no blame
# history to protect) and the lint/format configuration itself.
#
# Usage:
#   scripts/check_web_format.sh          # check
#   scripts/check_web_format.sh --write  # reformat the same paths
# ================================================

set -euo pipefail

PROJECT_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$PROJECT_ROOT"

PATHS=(
    eslint.config.mjs
    html/app-shell/
    html/projectm-mashup.ts
    html/projectm-mashup-judge.ts
    html/projectm-mashup-recipe.ts
    html/projectm-mashup-session.ts
    html/projectm-mashup-store.ts
    scripts/check_mashup_roundtrip.mjs
    scripts/generate_mashup_corpus.mjs
    scripts/mashup_batch.mjs
    tests/web/projectm-mashup.test.mjs
    tests/web/projectm-mashup-session.test.mjs
    tests/web/projectm-mashup-shell.test.mjs
    html/projectm-app-shell.js
    html/projectm-app-shell-ui.js
    html/projectm-audio-capture-page.js
    html/projectm-bezel.js
    html/context/live-input.js
    html/context/connect.ts
    html/context/options.ts
    html/context/recovery.ts
    html/context/session.ts
    html/projectm-context.ts
    html/projectm-pcm-ring.ts
    html/projectm-render-transport.ts
    html/projectm-render-worker-host.ts
    html/projectm-render-worker.ts
    html/tsconfig.strict.json
    html/tsconfig.worker.json
    packages/types/src/element.ts
    scripts/build_html_ts.mjs
    scripts/check_wasm_api_dts.mjs
    scripts/html-ts-modules.mjs
    tests/web/html-ts-build.test.mjs
    tests/web/projectm-context-split.test.mjs
    tests/web/projectm-element-types.test.mjs
    tests/web/wasm-api-dts.test.mjs
    html/projectm-disposables.js
    html/projectm-embed-demo.js
    html/projectm-benchmark.js
    html/projectm-weeks-kiosk.js
    tests/web/projectm-weeks-kiosk.test.mjs
    html/projectm-benchmark-suite.js
    tests/web/projectm-benchmark-suite.test.mjs
    tests/web/projectm-benchmark-page.test.mjs
    html/projectm-live-texture.js
    html/projectm-live-texture-source.js
    html/projectm-pcm-test-sender.js
    html/projectm-redirect-stub.js
    html/projectm-remote.ts
    html/projectm-remote-listener.ts
    html/projectm-remote-protocol.ts
    html/projectm-commands.ts
    html/projectm-clip-audio.ts
    html/projectm-recorder.ts
    html/projectm-param-defs.ts
    html/projectm-scene.js
    html/app-shell/replay.js
    packages/types/src/remote.ts
    tests/web/deploy-pages.test.mjs
    tests/web/projectm-commands.test.mjs
    tests/web/projectm-recorder.test.mjs
    tests/web/projectm-replay-link.test.mjs
    tests/wasm-smoke/lib/site-server.mjs
    tests/wasm-smoke/record_clip.mjs
    tests/wasm-smoke/replay_link.mjs
    tests/web/projectm-remote.test.mjs
    html/flac-player/boot.js
    html/flac-player/preboot.js
    html/worker/live-texture.js
    html/tsconfig.worklet.json
    tests/web/tsconfig.json
)

PRETTIER="$PROJECT_ROOT/node_modules/.bin/prettier"
if [[ ! -x "$PRETTIER" ]]; then
    echo "check_web_format.sh: prettier is not installed; run \`npm ci\` at the repo root." >&2
    exit 1
fi

mode=--check
[[ "${1:-}" == "--write" ]] && mode=--write
exec "$PRETTIER" "$mode" "${PATHS[@]}"
