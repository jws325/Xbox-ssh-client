#!/usr/bin/env bash
# Native regressions for audio-buffer reuse, held-note input and USB mapping.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
if command -v clang >/dev/null; then CC=clang; else CC=gcc; fi
bin1="$(mktemp)"; bin2="$(mktemp)"; bin3="$(mktemp)"
trap 'rm -f "$bin1" "$bin2" "$bin3"' EXIT
"$CC" -std=c11 -O2 -Wall -Wextra -Werror \
    -I"$ROOT/tests/synth_host/include" -I"$ROOT/include" \
    -I"$ROOT/third_party/nxdk-audio/include" \
    "$ROOT/src/xssh_synth.c" "$ROOT/tests/test-synth-audio.c" -o "$bin1"
"$CC" -std=c11 -O2 -Wall -Wextra -Werror -I"$ROOT/include" \
    "$ROOT/src/hid_keys.c" "$ROOT/tests/test-synth-hid.c" -o "$bin2"
"$bin1"
"$bin2"
"$CC" -std=c11 -O2 -Wall -Wextra -Werror -pthread -DXSSH_SYNTH_HOST_THREADED \
    -I"$ROOT/tests/synth_host/include" -I"$ROOT/include" \
    -I"$ROOT/third_party/nxdk-audio/include" \
    "$ROOT/src/xssh_synth.c" "$ROOT/tests/test-synth-thread.c" -o "$bin3" 
"$bin3"
