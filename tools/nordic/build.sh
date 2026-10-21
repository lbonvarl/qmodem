#!/bin/sh
# Build Serial Modem 1.0.1 (NCS v3.2.4) for the Thingy:91 X with qmodem.conf and modem traces
# on UART1, the bridge's second serial port (for Cellular Monitor and Wireshark).
# Usage: build.sh <west workspace> [west build options, e.g. -p]
# The application directory is <workspace>/ncs-serial-modem/app; output is
# <workspace>/build-gnss-cmux/dfu_application.zip.
set -e
[ -n "$1" ] || { echo "usage: $0 <west workspace> [west build options]" >&2; exit 2; }
cd "$1"
shift
# Host compiler flags (Homebrew Qt sets LDFLAGS and CPPFLAGS) break the firmware link.
exec env -u LDFLAGS -u CPPFLAGS -u CFLAGS \
  nrfutil toolchain-manager launch --ncs-version v3.2.4 -- \
  west build --sysbuild "$@" -b thingy91x/nrf9151/ns -d build-gnss-cmux ncs-serial-modem/app -- \
  -Dapp_SNIPPET=nrf91-modem-trace-uart \
  -DEXTRA_CONF_FILE="overlay-cmux.conf;overlay-ppp.conf;qmodem.conf"
