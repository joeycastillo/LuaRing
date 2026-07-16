#!/bin/sh
# size_gate.sh: under limit passes; over budget fails; reserve tightens the limit.
set -eu
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
head -c 100 /dev/zero > "$tmp/small.bin"
head -c 300 /dev/zero > "$tmp/big.bin"

tools/size_gate.sh "$tmp/small.bin" 200 0 > /dev/null

if tools/size_gate.sh "$tmp/big.bin" 200 0 > /dev/null 2>&1; then
  echo "FAIL: over-budget image passed the gate" >&2; exit 1
fi

if tools/size_gate.sh "$tmp/small.bin" 200 150 > /dev/null 2>&1; then
  echo "FAIL: reserve did not tighten the limit" >&2; exit 1
fi

tools/size_gate.sh "$tmp/small.bin" 200 100 > /dev/null
echo "size_gate_test: all cases passed"
