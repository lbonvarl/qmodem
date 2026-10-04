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
board's onboard GNSS antenna configuration, and accepts CRLF. `AT#XSMVER` reports
`"v1.0.1","3.2.4","qmodem-cmux-gnss"`. The nRF5340 USB bridge was preserved.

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

Use **Setup → Update rule** for an older installed udev rule. The rule ignores both
Thingy UART interfaces in ModemManager. For source builds, the manual equivalent is
`sudo packaging/qmodem-setup install-rule`. The binary trace port is never opened by
qmodem's GNSS controller.

## Rebuilding the installed GNSS/CMUX application

Use the [Serial Modem v1.0.1 source](https://github.com/nrfconnect/ncs-serial-modem/tree/v1.0.1)
and its west manifest, which pins NCS v3.2.4. Install the matching Nordic toolchain
and fetch the manifest dependencies. Copy [qmodem.conf](../tools/nordic/qmodem.conf)
into the Serial Modem `app` directory, then build from that west workspace:

Installed packages also provide the configuration at
`/usr/share/doc/qmodem/firmware/nordic/qmodem.conf`.

```sh
west build --sysbuild -b thingy91x/nrf9151/ns -d build-gnss-cmux \
  ncs-serial-modem/app -- \
  -DEXTRA_CONF_FILE="overlay-cmux.conf;overlay-ppp.conf;qmodem.conf"
```

Adjust the application directory if the checkout has a different name. This uses
the upstream Thingy UART/RF-switch configuration and the default 127-byte CMUX MTU.
The application-only USB update is `build-gnss-cmux/dfu_application.zip`.
Its SHA-256 for the build installed on this board is
`9bd81b81976a63401da864526f86a461edb1cc8e93d58de7bf93452872cacca8`;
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

Linux needs write access to the Nordic raw USB device as well as the UART. Follow
nRF Util's udev instructions or grant temporary access to that device node. The
USB update uses the existing bootloader; do not substitute `merged.hex`, the
bootloader update ZIP or the nRF5340 bridge image for the application ZIP.

Serial Modem starts with `+CFUN: 0` (LTE off). Enable LTE from qmodem's Radio page
when needed. qmodem's GNSS start action enables GNSS functionality with `+CFUN=31`.
The installed build does not automatically attach, configure an APN or connect
to nRF Cloud. Assisted GNSS needs a separately configured cloud connection.

### GNSS over CMUX

The installed build reports `#XCMUX: 1,2`. After `AT#XCMUX=1` and the host's GSM
07.10 basic-mode handshake, DLCI 1 carries AT commands, responses and GNSS PVT
notifications; DLCI 2 is available for PPP. There is no dedicated NMEA channel.
`AT#XGNSS=1,0,1` starts continuous unassisted GNSS and `AT#XGNSS=0` stops it.
Use `AT#XCMUXCLD` on the AT channel to return to plain AT mode.

qmodem currently opens a plain AT serial port. A CMUX host must expose DLCI 1 as
a virtual serial port before qmodem can use it; qmodem does not create this host
multiplexer itself. Starting CMUX directly in qmodem's terminal without a host
multiplexer interrupts its AT connection. Hardware validation returned the board
to plain AT mode so it remains usable by qmodem directly.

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
a binary transfer engine. Transparent data mode, multipart uploads, PPP/CMUX host
sessions, automatic cloud assistance/FOTA, Wi-Fi/Bluetooth and factory sensor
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
