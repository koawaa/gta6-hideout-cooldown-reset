#!/usr/bin/env bash
set -euo pipefail

LUAU_BIN="${LUAU_BIN:-luau}"
LUAU_COMPILE_BIN="${LUAU_COMPILE_BIN:-luau-compile}"

if ! command -v "$LUAU_BIN" >/dev/null 2>&1 && [ -x /tmp/luau-bin/luau ]; then
    LUAU_BIN="/tmp/luau-bin/luau"
fi
if ! command -v "$LUAU_COMPILE_BIN" >/dev/null 2>&1 && [ -x /tmp/luau-bin/luau-compile ]; then
    LUAU_COMPILE_BIN="/tmp/luau-bin/luau-compile"
fi

echo "==> Checking syntax/compile with $LUAU_COMPILE_BIN"
"$LUAU_COMPILE_BIN" scripts/hideout_cooldown_reset.luau >/dev/null
"$LUAU_COMPILE_BIN" tests/test_hideout_reset.luau >/dev/null
echo "OK: bytecode compilation passed."

echo "==> Running unit tests with $LUAU_BIN"
"$LUAU_BIN" tests/test_hideout_reset.luau
