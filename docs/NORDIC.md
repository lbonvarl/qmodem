# nRF9151 on Thingy:91 X

qmodem has a `nordic-nrf9151` profile and a `nordic-nrf91` driver. It discovers the
Thingy UART bridge (`1915:910a`), including the nested `cdc_acm` sysfs layout. On the
board used during development, interface 01 is `/dev/ttyACM0` (application UART),
and interface 04 is `/dev/ttyACM1` (binary modem traces). Device numbers can change.
There is no separate NMEA port or USB QMI/MBIM network interface in this layout.

## Firmware comes first

The USB bridge does not itself provide a modem AT interpreter. The nRF9151
application must expose one. Before the firmware update, AT commands initially seemed
unresponsive with CR termination. Sending CRLF restored communication: `AT+CGMM`
identified `nRF9151-LACA`, and `AT+CGMR` reported `mfw_nrf91x1_2.0.2`.
Native modem commands worked, but SLM/Serial Modem version queries and GNSS commands
were unavailable. The original application's exact name was not established.

The connected board was subsequently flashed over USB with Nordic modem firmware
**2.0.4** and **Serial Modem 1.0.1**, built against **nRF Connect SDK 3.2.4** for
`thingy91x/nrf9151/ns`. The application enables GNSS, CMUX, PPP and SMS, uses the
board's onboard GNSS antenna configuration, and accepts CRLF. The NMEA application
update flashed on 2026-10-05 additionally forwards real NMEA sentences through the
AT channel. `AT#XSMVER` reported
`"v1.0.1-dirty","3.2.4","qmodem-cmux-gnss-nmea"`; the `dirty` suffix identified
the patched Nordic source. The trace update flashed from macOS on 2026-10-22 also
sends modem traces to the trace port ([Modem traces](#modem-traces-for-cellular-monitor)).
It was built from the patch committed on a local branch, so `AT#XSMVER` now reports
`"v1.0.1-1-g65acbc5","3.2.4","qmodem-cmux-gnss-nmea"`. The nRF5340 USB bridge was
preserved.

| Application firmware | qmodem support |
|---|---|
| Factory/cloud application without an AT interface | USB discovery and firmware guidance; no modem telemetry |
| AT Client | Native cellular, SIM/UICC, radio and power commands |
| Serial LTE Modem (SLM, NCS 3.1.x dialect) | Native commands plus `#XGPS`, ping, DNS and the SLM command library |
| Serial Modem add-on | Native commands plus `#XGNSS` / `#XGNSSPOS`, ping, DNS and updated socket/HTTP templates |

For the broadest features, use Serial Modem or SLM built for
`thingy91x/nrf9151/ns` with the required features enabled. Follow Nordic's
[Serial Modem guide](https://nrfconnectdocs.nordicsemi.com/addons/addon-serial_modem/latest/main/app/README.html)
or [legacy SLM guide](https://nrfconnectdocs.nordicsemi.com/ncs/latest/nrf/applications/serial_lte_modem/doc/slm_description.html)
for building and programming the application. Preserve the board's USB bridge and
antenna configuration. qmodem does not build or flash Nordic firmware.
The [AT Client sample](https://nrfconnectdocs.nordicsemi.com/ncs/latest/nrf/samples/cellular/at_client/README.html)
is sufficient for cellular monitoring but does not expose the SLM GNSS/network API.

qmodem uses 115200 baud, disables hardware flow control for the Thingy bridge, and
sends CRLF. Legacy SLM needs CRLF; unmodified Serial Modem defaults to CR, while
the installed build explicitly enables CRLF.
`ATI` and `ATE0` may return `ERROR`: qmodem tolerates echo setup failure and uses
`AT+CGMM` for identification. `AT#XCLAC`, application version queries and GNSS status
probes select the commands and controls available in the running application.

With the GUI closed, check the main port:

```sh
./build/src/cli/qmodemctl ports
./build/src/cli/qmodemctl --port /dev/ttyACM0 at AT
./build/src/cli/qmodemctl --port /dev/ttyACM0 at AT+CGMM
./build/src/cli/qmodemctl --port /dev/ttyACM0 at 'AT#XCLAC'
./build/src/cli/qmodemctl --port /dev/ttyACM0 status
./build/src/app/qmodem --at /dev/ttyACM0 --profile nordic-nrf9151
```

On macOS the ports are `/dev/cu.usbmodem…` and there is no udev rule or ModemManager to deal
with; see the [macOS guide](MACOS.md).

Use **Setup → Update rule** for an older installed udev rule. The rule ignores both
Thingy UART interfaces in ModemManager. For source builds, the manual equivalent is
`sudo packaging/qmodem-setup install-rule`. The binary trace port is never opened by
qmodem's GNSS controller.

## Rebuilding the installed GNSS/CMUX application

Use the [Serial Modem v1.0.1 source](https://github.com/nrfconnect/ncs-serial-modem/tree/v1.0.1)
and its west manifest, which pins NCS v3.2.4. nRF Util installs the matching toolchain
(it also does on macOS, where the board was last rebuilt). Clone the source into a new
workspace directory and fetch the manifest dependencies:

```sh
nrfutil install toolchain-manager device
nrfutil toolchain-manager install --ncs-version v3.2.4
mkdir ncs-sm && cd ncs-sm
git clone --branch v1.0.1 https://github.com/nrfconnect/ncs-serial-modem.git
nrfutil toolchain-manager launch --ncs-version v3.2.4 -- \
  sh -c 'west init -l ncs-serial-modem && west update --narrow -o=--depth=1'
```

If a shallow fetch fails for a project (`hal_nordic` did once), run `west update` again in
the same way. The workspace takes about 1.3 GB, and the toolchain is installed under
`/opt/nordic/ncs`.

Apply [serial-modem-1.0.1-nmea.patch](../tools/nordic/serial-modem-1.0.1-nmea.patch)
from the Serial Modem repository root, then copy
[qmodem.conf](../tools/nordic/qmodem.conf) into its `app` directory. Committing both on a
local branch keeps the version clean and the changes tracked:

```sh
cd ncs-serial-modem
git switch -c qmodem
patch -p1 < /path/to/qmodem/tools/nordic/serial-modem-1.0.1-nmea.patch
cp /path/to/qmodem/tools/nordic/qmodem.conf app/
git add -A && git commit -m "qmodem: forward NMEA to the host, qmodem.conf"
```

Installed packages also provide the configuration, the patch and the build script at
`/usr/share/doc/qmodem/firmware/nordic/`.

Build with [build.sh](../tools/nordic/build.sh), giving it the workspace; add `-p` for a
pristine rebuild:

```sh
/path/to/qmodem/tools/nordic/build.sh /path/to/ncs-sm
```

It runs this command in the toolchain environment:

```sh
west build --sysbuild -b thingy91x/nrf9151/ns -d build-gnss-cmux \
  ncs-serial-modem/app -- \
  -Dapp_SNIPPET=nrf91-modem-trace-uart \
  -DEXTRA_CONF_FILE="overlay-cmux.conf;overlay-ppp.conf;qmodem.conf"
```

`app_SNIPPET` applies Nordic's modem trace snippet to the application only. The
`west build -S` form also applies it to the b0 bootloader image, which then fails to link
(`undefined reference to sys_clock_elapsed`). The script also clears `LDFLAGS`,
`CPPFLAGS` and `CFLAGS`: Homebrew Qt's flags otherwise reach the firmware link.

This uses the upstream Thingy UART/RF-switch configuration and the default 127-byte CMUX
MTU. The application-only USB update is `build-gnss-cmux/dfu_application.zip`.
Its SHA-256 for the build installed on this board is
`f62b8646da91b0677e03f3106d97dc945872939c9d28ea4263a08dd64b143a6a`;
rebuilds can differ because the image and ZIP include build timestamps.

Download `mfw_nrf91x1_2.0.4.zip` from the
[nRF9151 downloads](https://www.nordicsemi.com/Products/nRF9151/Download).
The verified package SHA-256 is
`60a44f339d2d6d7821a0ea65418cea06499302faa49f7b08844fd803e6f550ad`.
Current [nRF Util USB modem programming instructions](https://docs.nordicsemi.com/r/bundle/nrfutil/page/nrfutil-device/guides/programming_modem_thingy91_mcuboot.html)
support Thingy:91 X through MCUboot. With other port users closed, switch SW1 off,
hold the main SW3 button, switch SW1 on, and release SW3. Select the board's serial
number from `nrfutil device list`, then program the modem package before the
application ZIP:

```sh
nrfutil device program --firmware mfw_nrf91x1_2.0.4.zip --serial-number <board-serial>
nrfutil device program --firmware build-gnss-cmux/dfu_application.zip --serial-number <board-serial>
```

An application rebuild only needs the second command; the modem firmware stays in place.

Linux needs write access to the Nordic raw USB device as well as the UART. Follow
nRF Util's udev instructions or grant temporary access to that device node. The
USB update uses the existing bootloader; do not substitute `merged.hex`, the
bootloader update ZIP or the nRF5340 bridge image for the application ZIP.

Serial Modem starts with `+CFUN: 0` (LTE, SIM and GNSS off). qmodem displays this
as **SIM powered off**. Use **SIM / eSIM → Enable SIM** to initialize and read the
card with `+CFUN=41` without attaching to LTE. To connect to the mobile network,
use **Device → Radio on** (`+CFUN=1`). SIM state and identifiers refresh after
functionality changes and `%XSIM` notifications; stale identifiers are cleared
when initialization fails or the SIM is powered off.

qmodem's GNSS start action enables GNSS functionality with `+CFUN=31`, which
does not initialize the SIM. The **ACQUIRING** badge means the receiver is running
and has not yet reported a position fix. The original application sent only PVT
coordinates after a fix. The NMEA update also sends satellite and acquisition
messages on the shared AT channel, populating the NMEA view and sky plot before
a position fix. Give the board's GNSS antenna a clear view of the sky for acquisition.
The installed build does not automatically attach, configure an APN or connect
to nRF Cloud. Assisted GNSS needs a separately configured cloud connection.

### Modem traces for Cellular Monitor

nRF Connect for Desktop's Cellular Monitor fills its dashboard from the modem trace, not
from the AT terminal. On the Thingy:91 X the trace leaves the nRF9151 on UART1 and reaches
the host on the bridge's second serial port (interface 04: `/dev/ttyACM1` on Linux, the
second `/dev/cu.usbmodem…` on macOS). Upstream Serial Modem does not enable traces, and
the Thingy board files leave UART1 disabled. With such a build the trace port stays
silent: the terminal works, but the dashboard stays empty.

The `nrf91-modem-trace-uart` snippet in `build.sh` enables the modem library's UART trace
backend on UART1 at 1 Mbaud. In Cellular Monitor, select the trace database for the
modem firmware (2.0.4), choose the second port as **Modem trace serial port** and the
first as **Terminal serial port**, then press **Start**. The modem starts with `+CFUN: 0`,
so turn the radio on (`AT+CFUN=1` or qmodem's **Radio on**) to see network data.
**Open in Wireshark** decodes the same trace: LTE RRC, NAS, AT commands and notifications,
and the IP traffic.

Checked on 2026-10-22 from macOS with Cellular Monitor 2.8.0 on LTE-M, band 20. The
dashboard filled (LTE network, device, SIM, PDN, power saving, connectivity
statistics), and Wireshark showed RRC, NAS, AT and DTLS packets. AT, CMUX and GNSS behave
as before; qmodem never opens the trace port. Trace output keeps UART1 active, which
counts in power measurements.

### GNSS over CMUX

The installed build reports `#XCMUX: 1,2`. After `AT#XCMUX=1` and the host's GSM
07.10 basic-mode handshake, DLCI 1 carries AT commands, responses, GNSS PVT and
NMEA notifications; DLCI 2 is available for PPP. There is no dedicated NMEA channel.
`AT#XGNSS=1,0,1` starts continuous unassisted GNSS and `AT#XGNSS=0` stops it.
Use `AT#XCMUXCLD` on the AT channel to return to plain AT mode.

qmodem 1.3 includes the CMUX host. It probes `AT#XCMUX?` and enables supported
Nordic firmware automatically, including in read-only mode: this changes the
serial transport, not SIM, LTE, or GNSS functionality. The footer and Device page
show CMUX status. **Settings → Nordic CMUX transport** disables automatic use on
the next reconnect. Unsupported firmware continues to use plain AT.

AT replies, asynchronous notifications, GNSS PVT and NMEA remain on the selected AT
channel. The Data page shows a temporary PPP serial port (such as `/dev/pts/N`)
for the other channel. A PPP client can open it while AT/GNSS remain available.
PPP still requires LTE registration, an active context and the firmware's `#XPPP`
setup; opening CMUX alone does not attach LTE or start a data connection. The
virtual port disappears when qmodem disconnects. Network PPP is not hardware
validated; channel transport is validated independently.

`qmodemctl --cmux status`, `qmodemctl --cmux gnss`, and
`qmodemctl --cmux at 'AT+CPIN?'` use CMUX and return the board to plain AT on exit.
Normal GUI shutdown and reconnect send protocol CLD and release the UART after
Nordic's return-to-AT delay. Nordic recovery also reopens a retained CMUX link
after a host crash; it assumes the default AT channel 1/data channel 2 layout.
Raw commands that change CMUX mode are blocked in the terminal: use the transport
setting or CLI flag so qmodem can perform the handshake and own the channels.

### NMEA forwarding application update

Upstream Serial Modem 1.0.1 sends position notifications after a fix but only
generates NMEA for debug logging. Its NMEA mask is otherwise zero. Turning on
debug logging does not route those sentences through the host AT/CMUX transport;
Nordic removed the former dedicated NMEA channel option in Serial Modem.

The source configuration now enables `CONFIG_SM_GNSS_OUTPUT_NMEA_HOST` through
the supplied patch. It forwards the modem's actual GGA, GLL, RMC, GSA and GSV
sentences on the existing AT channel, including over CMUX. The interrupt handler
reads each sentence immediately and enqueues it; a worker sends it through the
normal host notification API. The queue holds 24 sentences and drops excess
messages rather than blocking an interrupt. Debug logging remains at its usual
level. The application version suffix is `qmodem-cmux-gnss-nmea`.

qmodem 1.3.1 routes these sentences to the GNSS page, sky view and NMEA
recording. No host binary change is needed for this firmware update. Satellite
messages can show acquisition progress; a position still requires a valid GNSS
fix. This does not create synthetic NMEA from PVT.

The update was flashed over USB and checked on the board on 2026-10-05. In a
16-second measurement, qmodem received 80 sentences (16 each of GGA, GLL, RMC,
GSA and GSV), all with valid NMEA checksums and no CMUX frame errors. The host
reported active reception, one satellite in view, zero used and no position fix.
SIM readiness and identifiers remained available. GNSS was left running after
the measurement; modem firmware remained 2.0.4.

The implementation follows the basic UIH framing and control behavior in
[Nordic's Zephyr CMUX](https://github.com/nrfconnect/sdk-zephyr/blob/main/subsys/modem/modem_cmux.c)
and [Serial Modem 1.0.1 CMUX documentation](https://github.com/nrfconnect/ncs-serial-modem/blob/v1.0.1/doc/app/at_cmux.rst).
It supports the installed `#XCMUX` dialect; newer firmware using standard
`AT+CMUX` requires a separate capability mapping.

The native C++ transport was checked on the connected nRF9151: automatic channel
setup, SIM READY and card identifier reads, GNSS stop/start/status, retained-link
recovery after interrupted host ownership, and return to plain AT on shutdown.
No CMUX frame errors were reported during these checks. GNSS was left running;
no position fix was observed. The modem remains accessible through plain AT
after the validation process exits. Binary PPP routing is covered by transport
tests; a cellular PPP connection has not been tested on this board.

## Implemented features

| Area | Native AT Client | SLM / Serial Modem additions |
|---|---|---|
| Identity | Manufacturer, model, modem firmware, IMEI, hardware revision, modem UUID | Application version and compiled command list |
| Radio | Registration/roaming, operator, LTE-M/NB-IoT, serving cell/PLMN/TAC, eNB/sector, PCI/EARFCN, band/frequencies, RSRP/RSRQ/SNR/RSSI, charts, RRC state, neighbour measurements | Same |
| Configuration | LTE band selection/revert, LTE-M/NB-IoT preference, functionality, operator scan/selection | Same |
| Power/health | Requested PSM timers, negotiated TAU/active time, requested/negotiated eDRX, temperature, supply voltage, clock | Same |
| SIM/eUICC | SIM state, ICCID/IMSI/SPN, PIN/PUK retries and management, tracked CCHO/CGLA channels, EID/info/profile read-out when supported by the card | Same |
| Data | CID 0 PDP definition, activation/deactivation, addresses/DNS, connectivity data/SMS/packet statistics with collection controls | Module ping and DNS; library templates for sockets, TLS credentials, HTTP, MQTT, cloud and optional PPP |
| GNSS | No native modem GNSS AT API | Start/stop, cold start, position/accuracy/altitude/speed/course/UTC, TTFF, map, track and GPX |
| Terminal/CLI | Nordic `%` prefixes, shared queue, read-only guard, per-modem quick commands/macros and JSON status | `#` prefixes, firmware-specific command forms, asynchronous GNSS and ping |

Band changes use the **runtime** mask (`%XBANDLOCK=2`). The editor intersects the
hardware band list with permanent/protected board limits. It takes LTE offline
before band/RAT changes, restores the previous functionality afterward, and also
attempts restoration if a command fails. Revert restores the previously allowed
bands through a runtime mask; it does not erase permanent limits. The editor
supports high-numbered bands, including B65, B66 and B85, without a 64-bit mask.

PSM/eDRX requests are negotiated by the network. Polling keeps the UART active and
can affect power measurements. LTE and GNSS share radio time; PSM/eDRX and good
GNSS reception matter when acquiring fixes while LTE is enabled.

GNSS position notifications travel on the AT port. Native PVT gives altitude above
the WGS-84 ellipsoid, not MSL; qmodem labels it accordingly, and GPX retains that
reported altitude. PVT does not include a satellite sky view or DOP. These remain
empty unless firmware also supplies valid NMEA sentences. NMEA recording records
only actual sentences, not synthetic conversions of PVT.

Socket/HTTP/MQTT entries provide text command forms in the existing terminal, not
a binary transfer engine. Transparent data mode, multipart uploads, automatic PPP
dial-up, automatic cloud assistance/FOTA, Wi-Fi/Bluetooth and factory sensor
telemetry are outside this driver. Serial Modem HTTP templates use manual body
reception. Check compiled features with `#XCLAC` and use the matching firmware's
manual for payloads. Legacy SLM and newer Serial Modem socket/HTTP forms differ;
the Commands page filters their templates by the detected application version.

## Review and validation

USB discovery and read-only native commands were checked on the connected board:
identity, SIM readiness, registration/serving cell, signal, system mode, band
limits, PSM settings, an empty eDRX request list, PDP context, connectivity
counters, temperature, voltage and clock. After the USB firmware update, qmodem's
CLI detected modem firmware 2.0.4, Serial Modem 1.0.1, 42 application commands and
GNSS support. The CMUX control/AT channels completed their UA handshakes, AT/version
queries worked through DLCI 1, and GNSS start/status/stop succeeded through that
same channel. No position fix was received during the 25-second acquisition test.
The receiver was stopped and plain AT access restored afterward.

PPP connectivity and real GNSS position fixes remain unverified. Network application
commands, radio writes, eUICC operations, simulated position fixes and failure
recovery were tested with simulators and have not been exercised on this board.

2.2.1 was checked on the same board (mfw 2.0.4, Serial Modem 1.0.1) from macOS, on NB-IoT
and LTE-M in band 20, and corrects what the board showed:

- In RRC idle, NB-IoT especially, `%XMONITOR` leaves PCI, EARFCN, RSRP and SNR empty and
  `+CESQ` answers 255: the pages showed no signal. `%CONEVAL` measures in idle; the fast poll
  takes RSRP/RSRQ/SNR, PCI/EARFCN, the RRC state, the CE level and the path loss from it when
  `%XMONITOR` has none. Without a network name, the operator stays the `+COPS` PLMN.
- `AT+CMEE=2` answers `ERROR` (numeric codes only): qmodem falls back to `AT+CMEE=1`.
- `+CPINR` answers per code (`AT+CPINR="SIM PIN"`); the bare form is `ERROR`.
- `%XBANDLOCK?` answers six fields (`"","","","","",""` without locks); `%XBANDLOCK=?` is
  `ERROR`. `%XCBAND=?` lists 1, 2, 3, 4, 5, 8, 12, 13, 17, 19, 20, 25, 26, 28, 65, 66, 85 on
  this unit.
- `+CEREG` with n=5 adds the PSM timers after the AcT, in quotes; the cell id is the one
  before the AcT. `#XSLEEP=?` is `(1,2)`. `%NCELLMEAS` reports timing advance 65535 when it
  is not valid.
- After `+CFUN=4`, Serial Modem keeps the GNSS session (`#XGNSS: 0,1`) and `+CFUN=31`
  resumes it (`1,1`), as the driver expects.
- A session ended by a signal or a lost connection leaves the CMUX link up: the GUI closes it
  on SIGINT/SIGTERM/SIGHUP now, and `qmodemctl` attaches to a link left up and returns the
  modem to plain AT.

The existing driver/profile architecture, normalized state and capability-gated
pages were reusable. Integration required the following corrections:

- CDC ACM discovery: support `interface/tty/ttyACM*` alongside direct `ttyUSB*`.
- AT parsing: recognize `%` / `#`; collect a requested asynchronous prefix even
  when it matches the command prefix, including notifications arriving before OK.
- GNSS transport: route shared-port NMEA/PVT separately from command responses.
- Initialization: native Nordic firmware need not implement terminal-adapter ATI/ATE0.
- Line termination: CRLF restores AT communication on the connected Thingy and
  also works with the legacy SLM and newer Serial Modem dialects.
- Queue cancellation: detach cancelled requests before calling callbacks, since
  callbacks can mutate the queue. A shutdown test exposed the old iterator bug.
- Test isolation: each session suite uses temporary settings/state directories,
  rather than sharing Qt's test-mode config path during parallel CTest runs.

`tst_nordic` covers parser sentinels, binary masks beyond B64, frequency conversion,
firmware detection, both GNSS dialects, statistics, SIM/eUICC cleanup, radio writes
and failure recovery, PSM/eDRX, context activation, ping/DNS and CLI JSON. The
existing EC25/WP7607 suites remain part of the regression checks. Engine tests
exercise early notifications, concurrent GNSS data and reentrant cancellation.

Try the three firmware variants without a board:

```sh
./build/tools/sim/qmodem-sim --model nrf9151       # Legacy SLM; requires CRLF
./build/tools/sim/qmodem-sim --model nrf9151-sm    # Serial Modem
./build/tools/sim/qmodem-sim --model nrf9151-at    # AT Client; no GNSS/network extras
# Use the printed AT=/dev/pts/N path:
./build/src/app/qmodem --no-system --at /dev/pts/N
```

## Reference documents

- [nRF91x1 Cellular AT Commands](https://docs.nordicsemi.com/r/bundle/ref_at_commands_nrf91x1/)
- [Thingy:91 X features and board band limits](https://nrfconnectdocs.nordicsemi.com/ncs/latest/nrf/app_dev/device_guides/thingy91x/thingy91x_features.html)
- [Serial Modem GNSS commands](https://nrfconnectdocs.nordicsemi.com/addons/addon-serial_modem/latest/main/app/at_gnss.html)
- [Legacy SLM GNSS commands](https://nrfconnectdocs.nordicsemi.com/ncs/latest/nrf/applications/serial_lte_modem/doc/GNSS_AT_commands.html)
- [Serial Modem UART configuration](https://nrfconnectdocs.nordicsemi.com/addons/addon-serial_modem/latest/main/uart_configuration.html)
- [SLM → Serial Modem migration](https://nrfconnectdocs.nordicsemi.com/addons/addon-serial_modem/latest/main/releases/migration_notes_ncs_slm_v3.1.x.html)
- [Serial Modem socket commands](https://nrfconnectdocs.nordicsemi.com/addons/addon-serial_modem/latest/main/app/at_socket.html)
- [Serial Modem HTTP commands](https://nrfconnectdocs.nordicsemi.com/addons/addon-serial_modem/latest/main/app/at_httpc.html)
