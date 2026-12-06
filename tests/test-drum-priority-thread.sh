#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
if command -v clang >/dev/null; then CC=clang; else CC=gcc; fi
BIN="$(mktemp)"
trap 'rm -f "$BIN"' EXIT
"$CC" -std=c11 -D_POSIX_C_SOURCE=200809L -O2 -Wall -Wextra -Werror -pthread \
    -I"$ROOT/tests/drum_priority_host/include" -I"$ROOT/include" \
    -I"$ROOT/third_party/nxdk-audio/include" \
    "$ROOT/src/xssh_drums.c" "$ROOT/tests/test-drum-priority-thread.c" \
    -o "$BIN"
"$BIN"
