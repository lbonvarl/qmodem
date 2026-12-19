# qmodem on macOS

Since 2.2.0, qmodem runs on macOS 12 or later, on Apple silicon and Intel Macs. It works with
modems whose AT port is a USB CDC-ACM serial port, which macOS drives without extra software,
such as the Nordic nRF9151 on Thingy:91 X (and, untested, the Cinterion ELS61). Quectel and
Sierra Wireless modules use vendor-specific USB serial interfaces; without a vendor driver
macOS creates no serial port for them.

**Status:** checked on hardware for 2.2.1, on a Thingy:91 X (modem firmware 2.0.4, Serial
Modem 1.0.1) under macOS 26, with a Homebrew Qt 6.12 build and with the 2.2.0 `qmodem.app`:
USB discovery, the AT session over CMUX and its recovery, the pages and `qmodemctl`. GNSS ran
and resumed after a radio cycle, without a fix indoors; **Enable SIM** (`+CFUN=41`) was not
exercised, the card being active already. CI builds the bundle and tests it against the
simulated nRF9151.

## Install

The local Apple silicon archive for 2.2.6 is `qmodem-2.2.6-macos-arm64.zip`.
It was built and tested on macOS 27.2. The universal archive below is produced
by the standard release workflow.

Download `qmodem-2.2.6-macos.zip` from the
[GitHub release](https://github.com/lbonvarl/qmodem/releases). The app is signed ad hoc but not
notarized, so macOS refuses to open a copy downloaded with a browser. Download it with `gh` (or
`curl`), which does not quarantine files:

```sh
gh release download v2.2.6 --repo lbonvarl/qmodem --pattern 'qmodem-*-macos.zip'
ditto -x -k qmodem-2.2.6-macos.zip .
```

After a browser download, remove the quarantine instead:
`xattr -dr com.apple.quarantine qmodem.app`.

The bundle contains everything, including Qt and the command-line tools:

```sh
qmodem.app/Contents/MacOS/qmodem       # the GUI, with the options of qmodem(1)
qmodem.app/Contents/MacOS/qmodemctl    # qmodemctl(1)
qmodem.app/Contents/MacOS/qmodem-sim   # the simulator
```

Start the GUI from a terminal to see its log; `open qmodem.app` also works.

## Thingy:91 X

macOS names the Thingy's two serial ports `/dev/cu.usbmodem…` (use the `cu.` devices, not
`tty.`). With the GUI closed, check that qmodem finds the AT port:

```sh
qmodem.app/Contents/MacOS/qmodemctl ports
```

The result should show `"found": true`, profile `nordic-nrf9151`, and the AT port under `at`.
`usbSerialPorts` lists every USB serial port with its USB id and interface numbers. Profiles
number a CDC-ACM port by its communication interface (01 for the Thingy's AT port), while macOS
attaches the port to the CDC data interface that follows it (class `0x0a`); qmodem maps one onto
the other. If `at` is empty or wrong, name the port yourself, and please report the `ports`
output:

```sh
qmodem.app/Contents/MacOS/qmodemctl --port /dev/cu.usbmodem<…> at AT+CGMM
qmodem.app/Contents/MacOS/qmodem --at /dev/cu.usbmodem<…> --profile nordic-nrf9151
```

Serial ports on macOS are open to the logged-in user: there is no group or udev rule to set up.
The firmware requirements are the same as on Linux ([Nordic guide](NORDIC.md)). nRF Util
runs on macOS for programming, and installs the nRF Connect SDK toolchain to build the
Serial Modem application there ([rebuilding](NORDIC.md#rebuilding-the-installed-gnsscmux-application)).

## What differs from Linux

| Feature | macOS |
|---|---|
| AT session, radio, SIM, device, terminal, command library | Same as Linux |
| GNSS over the AT/CMUX channel (Serial Modem), ping, DNS | Same as Linux |
| USB discovery | I/O Registry instead of sysfs |
| Host data connection (ModemManager, NetworkManager) | Not available; Setup hides these checks |
| Port rule, `uucp` group, polkit helper | Not needed |
| eSIM profile changes through the Kigen SDK (`lpa`, `ipa`) | Not available: the APDU bridge authenticates its client through Linux `/proc` and refuses it elsewhere |
| Desktop notifications, Omarchy themes | Not available; the bundled qmodem themes apply |

Icons come from a Nerd Font when one is installed, otherwise from the bundled Font Awesome 4.7.

Files:

| What | Where |
|---|---|
| Settings | `~/.config/qmodem/qmodem.ini` |
| Terminal history, GPX tracks, eSIM exports | `~/Library/Preferences/State/qmodem/` (`$XDG_STATE_HOME/qmodem/` when set) |
| Your modem profiles | `~/Library/Preferences/qmodem/modems/` |
| Map tile cache | `~/Library/Caches/qmodem/tiles/` |

## Hardware test checklist (nRF9151)

1. `qmodemctl ports` finds the AT port (otherwise send its output).
2. `qmodemctl --port <at> at AT+CGMM` answers `nRF9151-LACA`.
3. GUI: Setup shows the modem and the AT session; Overview shows the model and firmware.
4. SIM: **Enable SIM** (`+CFUN=41`) reads the ICCID and IMSI.
5. Device: **Radio on** (`+CFUN=1`); Radio shows registration and the serving cell.
6. GNSS (outdoors): the receiver starts and NMEA arrives over the AT channel.
7. Terminal: `AT#XSMVER` reports the Serial Modem version.

## Building from source

```sh
brew install qt ninja            # or Qt 6.5+ from the Qt online installer
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$(brew --prefix qt)"
cmake --build build
./build/src/app/qmodem
packaging/macos/make-app.sh build dist   # optional: a self-contained qmodem.app and zip
```

The release bundle is built from Qt 6.8.3 for `arm64;x86_64` with
`-DCMAKE_OSX_DEPLOYMENT_TARGET=12.0`; see [CI](DEVELOPER.md#ci).
