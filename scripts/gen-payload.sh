#!/bin/sh
set -e
cd "$(dirname "$0")/.."
NM="${NM:-${TOOLPREFIX:-riscv64-unknown-elf-}nm}"
WIN=$("$NM" user/_victim 2>/dev/null | awk '$3=="win" {print $1; exit}')
if [ -z "$WIN" ]; then
  echo "build user/_victim first (make fs.img)" >&2
  exit 1
fi
python3 scripts/gen-payload.py "0x$WIN" "${1:-56}" > payload
echo "payload: win=0x$WIN offset=${1:-56}"
