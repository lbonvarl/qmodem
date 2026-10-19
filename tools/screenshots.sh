#!/bin/bash
# Render every page against the simulator into screenshots/<page>.png.
#   tools/screenshots.sh [build-dir] [extra qmodem args...]
# Environment: MODEL=ec25|eg91|wp76|nrf9151|nrf9151-at|nrf9151-sm|els61, EUICC=sgp22|sgp32, OUT=<dir>,
# PAGES="radio sim", DELAY=<ms before each capture>, SIZE=1440x940,
# QMODEM_BIN/QMODEM_SIM_BIN=<executables> (default: the build tree's; e.g. inside qmodem.app).
set -euo pipefail

BUILD=${1:-build}
shift || true
OUT=${OUT:-screenshots}
MODEL=${MODEL:-ec25}
QMODEM_BIN=${QMODEM_BIN:-$BUILD/src/app/qmodem}
QMODEM_SIM_BIN=${QMODEM_SIM_BIN:-$BUILD/tools/sim/qmodem-sim}
# Keep Qt diagnostics in the capture logs, not journald or macOS unified logs.
export QT_FORCE_STDERR_LOGGING=1
mkdir -p "$OUT"

rm -f "$OUT/sim.info"
"$QMODEM_SIM_BIN" --model "$MODEL" --euicc "${EUICC:-sgp22}" --info "$OUT/sim.info" --fix-delay 2 >"$OUT/sim.stdout" 2>"$OUT/sim.log" &
SIM=$!
cleanup() {
  kill "$SIM" 2>/dev/null || true
  wait "$SIM" 2>/dev/null || true
}
trap cleanup EXIT
for _ in {1..50}; do
  [[ -s $OUT/sim.info ]] && break
  kill -0 "$SIM" 2>/dev/null || break
  sleep 0.1
done
if [[ ! -s $OUT/sim.info ]]; then
  cat "$OUT/sim.log" >&2
  echo "qmodem-sim failed to publish PTYs" >&2
  exit 1
fi
# Parse rather than source: macOS's /bin/bash 3.2 sources only st_size bytes, so
# `source <(...)` usually reads an empty pipe.
AT= NMEA=
while IFS='=' read -r key value; do
  case $key in
    AT) AT=$value ;;
    NMEA) NMEA=$value ;;
  esac
done <"$OUT/sim.info"
if [[ -z $AT || ! -c $AT ]]; then
  echo "qmodem-sim published an invalid AT PTY: $AT" >&2
  exit 1
fi

# GPU rendering (map tint) when available; CI forces QT_QUICK_BACKEND=software.
export QT_QUICK_BACKEND=${QT_QUICK_BACKEND:-rhi}

PAGES=${PAGES:-"overview radio sim esim data gnss terminal commands device setup settings"}
for page in $PAGES; do
  # A stale image must not turn a failed render into a successful smoke test.
  rm -f "$OUT/$page.png"
  if ! QT_QPA_PLATFORM=offscreen "$QMODEM_BIN" --no-system --at "$AT" --nmea "$NMEA" \
    --page "$page" --size "${SIZE:-1440x940}" --screenshot "$OUT/$page.png" --screenshot-delay "${DELAY:-9000}" "$@" \
    >"$OUT/$page.stdout" 2>"$OUT/$page.log"; then
    cat "$OUT/$page.log" >&2
    echo "qmodem failed on $page" >&2
    exit 1
  fi
  if [[ ! -s $OUT/$page.png ]]; then
    cat "$OUT/$page.log" >&2
    echo "qmodem did not capture $page" >&2
    exit 1
  fi
  echo "$OUT/$page.png"
done
