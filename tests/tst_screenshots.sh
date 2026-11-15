#!/bin/bash
# Exercise the screenshot driver's error handling without Qt or hardware.
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd)
WORK=$(mktemp -d "${TMPDIR:-/tmp}/qmodem-screenshots-test.XXXXXX")
trap 'rm -rf "$WORK"' EXIT
mkdir -p "$WORK/build/tools/sim" "$WORK/build/src/app" "$WORK/out"

cat >"$WORK/build/tools/sim/qmodem-sim" <<'SIM'
#!/bin/bash
set -eu
[[ ${SIM_FAIL:-0} == 0 ]] || exit 1
while (($#)); do
  if [[ $1 == --info ]]; then
    printf 'AT=/dev/null\nNMEA=\n' >"$2"
    break
  fi
  shift
done
exec sleep 60
SIM

cat >"$WORK/build/src/app/qmodem" <<'APP'
#!/bin/bash
set -eu
[[ ${GUI_MODE:-ok} != fail ]] || exit 1
[[ ${GUI_MODE:-ok} != missing ]] || exit 0
while (($#)); do
  if [[ $1 == --screenshot ]]; then
    printf '\211PNG\r\n\032\n' >"$2"
    exit 0
  fi
  shift
done
exit 1
APP
chmod +x "$WORK/build/tools/sim/qmodem-sim" "$WORK/build/src/app/qmodem"

export OUT="$WORK/out" PAGES=esim
# Through its shebang: on macOS that is /bin/bash 3.2, as for CI and developers.
run() { "$ROOT/tools/screenshots.sh" "$WORK/build" >"$WORK/output.log" 2>&1; }
run
test -s "$OUT/esim.png"
for mode in fail missing; do
  # Neither an application failure nor a successful exit without a capture
  # may be masked by the previous run's image.
  printf 'stale image' >"$OUT/esim.png"
  export GUI_MODE=$mode
  if run; then
    echo "Screenshot driver accepted GUI_MODE=$mode" >&2
    exit 1
  fi
  test ! -e "$OUT/esim.png"
done
unset GUI_MODE
export SIM_FAIL=1
if run; then
  echo "Screenshot driver accepted a failed simulator" >&2
  exit 1
fi
unset SIM_FAIL
# A build directory without the executables: a clear message, not "failed to publish PTYs".
if "$ROOT/tools/screenshots.sh" "$WORK/no-build" >"$WORK/output.log" 2>&1; then
  echo "Screenshot driver accepted a missing build directory" >&2
  exit 1
fi
grep -q "Build first" "$WORK/output.log"
echo "Screenshot driver success, failure, missing/stale image, simulator and build directory checks passed"
