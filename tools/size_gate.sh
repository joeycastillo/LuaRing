#!/bin/sh
# Fail the build when the firmware image outgrows the SysRAM budget.
# usage: size_gate.sh <image.bin> <budget-bytes> [vm-reserve-bytes] [map-file]
# The DA14585 has no XIP: code + data are copied into SysRAM at boot, and
# 82,524 bytes is all there is. Size regression is our -Werror.
set -eu
img=$1
budget=$2
reserve=${3:-0}
map=${4:-}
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

# Persist-mark guard (bench 2026-07-19): the breaker + safeboot marks live at
# __StackLimit-0x20 in retained RAM. They are NOT linker-placed, so a growing
# .data/.bss can silently overrun them -- which is exactly what happened when
# the image crossed 0x07FD0090 and DISABLED the breaker without any error.
# The total-bytes check above cannot see this. When the .map is supplied,
# fail if __bss_end__ has reached the lowest mark (__StackLimit - 0x20).
if [ -n "$map" ] && [ -f "$map" ]; then
  bss=$(awk '/[ ]__bss_end__ =/ {print $1}' "$map" | head -1)
  sl=$(awk '/[ ]__StackLimit =/ {print $1}' "$map" | head -1)
  if [ -n "$bss" ] && [ -n "$sl" ]; then
    bss=$(( bss ))            # 0x-prefixed hex -> decimal for the POSIX test
    mark=$(( sl - 0x20 ))
    printf 'size gate: persist marks at 0x%x, bss_end 0x%x (%d bytes clear)\n' \
      "$mark" "$bss" "$((mark - bss))"
    if [ "$bss" -ge "$mark" ]; then
      echo "size gate: FAIL - .data/.bss (0x$(printf %x $bss)) has reached the persist marks (0x$(printf %x $mark)): the breaker/safeboot retained RAM would be clobbered every boot" >&2
      exit 1
    fi
  fi
fi
