#!/usr/bin/env bash
# One isolated UI run, no physical devices and no downloads.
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
  --display-model --inspect-thread --frame-every 5 --seconds 35 "$@"
