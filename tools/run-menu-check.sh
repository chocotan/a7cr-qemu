#!/usr/bin/env bash
# Native UI validation: dismiss tutorial, open MENU, navigate down.
set -euo pipefail
kit="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
export TMPDIR="$kit/runtime/tmp"
export PYTHONDONTWRITEBYTECODE=1
mkdir -p "$TMPDIR"
ulimit -c 0
cd "$kit"
exec python3 runtime/analysis/experimental/run-ui-trace.py \
  --seed-power --skip-setup --hdmi-observer --updater-close \
  --capid-storage --sa-address --dmm-storage --firmware-identity \
  --display-model --audio-model --frame-every 1 --seconds 40 \
  --keys '0x1ac@15,0x1ab@22,0x30@27' "$@"
