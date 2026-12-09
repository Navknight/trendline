#!/usr/bin/env bash
# Build and run the Trendline demo (Linux/macOS).
# Targets: trendline_demo (exists), trendline_app and trendline_backtest_cli (planned).
set -euo pipefail
cd "$(dirname "$0")/.."

PRESET="${PRESET:-linux-release}"
cmake --preset "$PRESET"
cmake --build --preset "$PRESET"

BIN="build/$PRESET"
if [ -x "$BIN/trendline_app" ]; then
  exec "$BIN/trendline_app" --demo "$@"
elif [ -x "$BIN/trendline_demo" ]; then
  exec "$BIN/trendline_demo" "$@"
else
  echo "No demo binary found in $BIN" >&2
  exit 1
fi
