#!/bin/bash
# Render every page against the simulator into screenshots/<page>.png.
#   tools/screenshots.sh [build-dir] [extra qmodem args...]
# Environment: MODEL=ec25|wp76|nrf9151|nrf9151-at|nrf9151-sm, EUICC=sgp22|sgp32, OUT=<dir>,
# PAGES="radio sim", DELAY=<ms before each capture>, SIZE=1440x940.
set -euo pipefail

BUILD=${1:-build}
shift || true
OUT=${OUT:-screenshots}
MODEL=${MODEL:-ec25}
mkdir -p "$OUT"

rm -f "$OUT/sim.info"
"$BUILD/tools/sim/qmodem-sim" --model "$MODEL" --euicc "${EUICC:-sgp22}" --info "$OUT/sim.info" --fix-delay 2 >/dev/null &
SIM=$!
trap 'kill $SIM 2>/dev/null || true' EXIT
for _ in $(seq 50); do [[ -s $OUT/sim.info ]] && break; sleep 0.1; done
# shellcheck disable=SC1090
source <(sed 's/^/export /' "$OUT/sim.info")

# GPU rendering (map tint) when available; CI forces QT_QUICK_BACKEND=software.
export QT_QUICK_BACKEND=${QT_QUICK_BACKEND:-rhi}

PAGES=${PAGES:-"overview radio sim esim data gnss terminal commands device setup settings"}
for page in $PAGES; do
  QT_QPA_PLATFORM=offscreen "$BUILD/src/app/qmodem" --no-system --at "$AT" --nmea "$NMEA" \
    --page "$page" --size "${SIZE:-1440x940}" --screenshot "$OUT/$page.png" --screenshot-delay "${DELAY:-9000}" "$@" \
    2> >(grep -v -E '^$' >&2) || echo "qmodem failed on $page" >&2
  echo "$OUT/$page.png"
done
