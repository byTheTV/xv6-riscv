#!/bin/sh
# Run from repo root after `make user/_victim`.
set -e
cd "$(dirname "$0")/.."
TOOL="${TOOLPREFIX:-riscv64-unknown-elf-}nm"
WIN=$("$TOOL" user/_victim 2>/dev/null | awk '$3=="win" {print $1; exit}')
if [ -z "$WIN" ]; then
  echo "build user/_victim first (make fs.img)" >&2
  exit 1
fi
python3 scripts/gen-payload.py "0x$WIN" "${1:-56}" > payload
echo "wrote payload for win=$WIN (offset ${1:-56})"
