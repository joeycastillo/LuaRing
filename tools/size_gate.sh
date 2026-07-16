#!/bin/sh
# Fail the build when the firmware image outgrows the SysRAM budget.
# usage: size_gate.sh <image.bin> <budget-bytes> [vm-reserve-bytes]
# The DA14585 has no XIP: code + data are copied into SysRAM at boot, and
# 82,524 bytes is all there is. Size regression is our -Werror.
set -eu
img=$1
budget=$2
reserve=${3:-0}
size=$(wc -c < "$img")
size=$((size + 0))
limit=$((budget - reserve))
pct=$((size * 100 / budget))
printf 'size gate: %s = %d bytes / %d budget (%d%%), VM reserve %d -> limit %d\n' \
  "$img" "$size" "$budget" "$pct" "$reserve" "$limit"
if [ "$size" -gt "$limit" ]; then
  echo "size gate: FAIL - image exceeds limit by $((size - limit)) bytes" >&2
  exit 1
fi
echo "size gate: OK ($((limit - size)) bytes headroom)"
