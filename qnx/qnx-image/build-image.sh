#!/bin/bash
# Build the Bike360 QNX 8.0 x86_64 QEMU image and boot it.
#
#   source ~/qnx800/qnxsdp-env.sh          # QNX SDP 8.0 (free QNX Everywhere license)
#   ./qnx/qnx-image/build-image.sh          # from the repo root, on a Linux host (WSL2 works)
#
# Output VM lives in $QNXVM (default ~/qnxvm). Dashboard: http://localhost:8080,
# sensor bridge: tcp 7000 (forwarded by runvm.sh).
set -euo pipefail
REPO="$(cd "$(dirname "$0")/../.." && pwd)"
QNXVM="${QNXVM:-$HOME/qnxvm}"
command -v qcc >/dev/null || { echo "source qnxsdp-env.sh first"; exit 1; }

make -C "$REPO/qnx" build/qnx/bike360 QNX_VARIANT=gcc_ntox86_64

mkdir -p "$QNXVM"
cd "$QNXVM"
[ -d local ] || mkqnximage --type=qemu --arch=x86_64 --noprompt   # first run creates the image project
mkdir -p local/snippets
for f in "$REPO"/qnx/qnx-image/*.custom; do
  sed "s#@REPO@#$REPO#g" "$f" > "local/snippets/$(basename "$f")"
done
cp "$REPO"/qnx/qnx-image/{runvm.sh,start.sh,stop.sh} .
mkqnximage --build --noprompt
./start.sh
echo "QNX VM booting. Console: $QNXVM/output/qemu.out  Dashboard: http://localhost:8080"
