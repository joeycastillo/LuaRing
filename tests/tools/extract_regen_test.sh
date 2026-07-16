#!/bin/sh
# Committed make fragments match a fresh extraction from the Eclipse project.
set -eu
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
python3 tools/extract_cproject.py --outdir "$tmp"
diff "$tmp/target-sources.mk" mk/generated/target-sources.mk
diff "$tmp/target-includes.mk" mk/generated/target-includes.mk
echo "extract_regen_test: fragments match a fresh extraction"
