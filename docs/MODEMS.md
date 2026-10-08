# Supported modems and modem profiles

qmodem recognises the connected modem, then loads a **profile** that says which USB
interface carries which port and which **driver** speaks its command set. The pages
show only what that modem supports.

## Supported modems

| Modem | USB id | Driver | Status |
|---|---|---|---|
| Quectel EC25 (EC25-E, EG25) | `2c7c:0125` | `quectel-ec25` | Full support, validated on EC25-E `EC25EFAR08A07M4G` |
| Quectel EG91 (EG91-E) | `2c7c:0191` | `quectel-ec25` | Validated on EG91-E `EG91EFBR06A06M4G`: radio, SIM/eUICC, 3G fallback, data call. No GNSS on the -E; [details](EG91.md) |
| Sierra Wireless WP76xx (WP7607 on a mangOH board) | `1199:68c0` | `sierra-wp76` | Full support, validated on WP7607 `SWI9X07Y_02.37.06.05` |
| Nordic nRF9151 (Thingy:91 X) | `1915:910a` | `nordic-nrf91` | USB/native read-only telemetry validated on modem firmware 2.0.2; writes/SLM/Serial Modem simulated, [firmware details](NORDIC.md) |
| Cinterion ELS61-E R2 / Zoom 4625 | `1e2d:005b` | `cinterion-els61` | Integrated against vendor documentation; USB identity and firmware 02.000 observed; direct qmodem polling pending UI test, [details](CINTERION.md) |
| Any other 3GPP modem | (port override) | `generic` | Identity, SIM, registration, CSQ signal, PDP contexts, clock |

### What each modem supports

| Feature | EC25 / EG91 | WP76xx | Cinterion | Generic |
|---|---|---|---|---|
| Serving cell | `AT+QENG` | `AT!GSTATUS?` + `AT!LTEINFO?` (RSRP per antenna, Tx power, EMM/RRC state) | `AT^SMONI` (2G/3G/4G) | Registration only |
| Signal | `AT+QCSQ` (RSRP/RSRQ/SINR/RSSI) | `AT!GSTATUS?` | `AT^SMONI` + `AT+CSQ` | `AT+CSQ` (RSSI) |
| Neighbour cells | LTE intra/inter, WCDMA | LTE intra/inter, WCDMA | `AT^SMONP` while registered (LTE intra/inter, WCDMA, GSM) | – |
| Bands | Mask editor (`AT+QCFG="band"`) | Module presets (`AT!BAND`) | 2G/3G/4G masks via `AT^SCFG` | – |
| Access technology | `AT+QCFG="nwscanmode"` | `AT!SELRAT` (modes listed by the module) | GSM/UMTS/LTE modes via `AT^SXRAT` | – |
| Scan order, roaming, service domain, cell lock | ✓ | – | – | – |
| Temperature, voltage | `AT+QTEMP`, `AT+CBC` | `AT!PCTEMP?`, `AT!PCVOLT?` | `AT^SCTM?` (temperature after `AT^SCTM=0,1`), voltage `AT^SBV` | – |
| GNSS engine | `AT+QGPS`, `AT+QGPSCFG` (not on the EG91-E) | `AT!GPSTRACK`, `AT!GPSEND`, `AT!GPSAUTOSTART` | No documented GNSS | – |
| eUICC read-out | `AT+CCHO`/`AT+CGLA` | `AT+CSIM` with MANAGE CHANNEL | `AT+CCHO`/`AT+CGLA` | `AT+CSIM` |
| EID without reading the eUICC | – | `AT+CCID` | – | – |
| eSIM changes (`lpa` through the bridge) | Logical channels by `AT+CCHO`; reads validated on the EC25 | Logical channels by MANAGE CHANNEL in `AT+CSIM` (simulator) | `AT+CCHO`, session 257 and bare `9000` handled (simulator) | `AT+CSIM` (simulator) |
| Module ping, DNS, NTP, data counters | Ping/DNS/NTP/counters | – | Ping/DNS; NTP and module counters not integrated | – |

## Ports and the udev rule

EC25 and WP76xx expose one AT interface that qmodem drives itself and one NMEA interface.
`78-qmodem.rules` tells ModemManager to leave them alone. ModemManager keeps the QMI
port and runs the data call for NetworkManager.

| Modem | qmodem | ModemManager |
|---|---|---|
| EC25 | if01 NMEA (ttyUSB1), if02 AT (ttyUSB2) | QMI (cdc-wdm0), if03 AT (ttyUSB3) |
| EG91 | if01 NMEA (ttyUSB1), if02 AT (ttyUSB2) | QMI (cdc-wdm0), if03 AT (ttyUSB3) |
| WP76xx | if02 NMEA (ttyUSB1), if03 AT (ttyUSB2) | QMI (cdc-wdm0) only |
| Cinterion ELS61-E R2 | if02 secondary AT (normally ttyACM1) | if00 primary AT, auxiliary interfaces and ECM if0a/if0c |

The WP76xx has a single AT interface, so ModemManager runs it over QMI alone, which is
all the data call needs. **Setup** checks that the installed rule lists the connected
modem and offers **Update rule** when it doesn't.

Thingy:91 X uses if01 for the application UART and if04 for binary traces (typically
`ttyACM0` and `ttyACM1`). Both are ignored by ModemManager. GNSS uses the application
AT port with compatible serial modem firmware. See [NORDIC.md](NORDIC.md) for its
feature matrix, firmware setup and the limits compared with EC25/WP76xx.

The Cinterion USB profile selects the secondary AT interface while leaving both ECM links
and the primary AT interface to ModemManager. CMUX is available in the AT specification,
but qmodem keeps it off because the device already presents multiple USB channels. See
[CINTERION.md](CINTERION.md) for the observed interface layout and test status.

### EG91 specifics

The EG91 shares the EC25 driver and port layout; its own profile (`quectel-eg91`) sets the
LTE bands of the EG91-E (B1/3/7/8/20/28), the quick commands and the GNSS rule below. See
[EG91.md](EG91.md) for what was verified and how the 3G readings differ.

- **No GNSS on the EG91-E:** the datasheet lists a receiver only for the other variants, and
  an EG91-E with an antenna and the engine running reported no satellites, although the
  shared firmware answers `AT+QGPS`. The profile setting `noGnssRevision` is a regular
  expression matched against the `ATI` revision; on a match the GNSS page is hidden and the
  NMEA port stays closed. The bundled value `^EG91E(?!X)` covers the EG91-E (`EG91EFBR…`) and
  leaves the EG91-EX, -NA, -NAX, -JP, -VX and -AUX with GNSS. To turn it off, override it in
  `~/.config/qmodem/modems/quectel-eg91.json` with `"noGnssRevision": ""`.
- **3G and 2G:** when the module is on WCDMA, the signal shows RSCP and Ec/Io instead of
  RSRP/RSRQ, and the serving cell shows PSC, UARFCN, LAC and RAC.

### WP76xx specifics

- **Proprietary commands:** qmodem sends `AT!ENTERCND="A710"` when it connects. Change the
  password with the profile setting `cndPassword` (see below).
- **Band presets:** the module offers fixed band sets (`AT!BAND=?`): All bands, Europe,
  Europe 3G, LTE ALL, and others. **Radio → Band preset** switches between them; **Revert**
  goes back.
- **GNSS:** the NMEA port stays silent until `$GPS_START` is written to it (profile setting
  `nmeaStart`). qmodem sends it when it opens the port and when it starts the engine. With
  auto start set to "When the NMEA port is opened" (the factory default), the engine runs
  as soon as qmodem opens the NMEA port.
- **Module Linux:** the ECM interface (if19) links to the module's Legato Linux at
  `192.168.2.2` (setting `legatoHost`). The Device page shows it. qmodem doesn't log in.

## How a modem is recognised

1. **Forced profile:** set in **Device → Modem profile** (saved as `modem/profile` in
   `qmodem.ini`) or given with `--profile <id>` (`qmodem` and `qmodemctl`).
2. **USB id:** discovery scans `/sys/bus/usb/devices` for a profile's `vid:pid`. When
   several profiles share an id, the ATI text picks between them.
3. **ATI model:** with `--at` port overrides (or the simulator) there is no USB id, so
   qmodem matches the ATI answer (or CGMM fallback) against each profile's `modelPattern`.
4. **Fallback:** the generic 3GPP profile. **Setup** shows a warning.

**Device → Modem profile** shows which step applied ("Recognised by").

## Profile files

Profiles ship in `data/modems/*.json` (embedded in the binary). Files in
`~/.config/qmodem/modems/` are merged over them by `id`. Then use **Device → Reload
files** or restart qmodem.

```json
{
  "id": "sierra-wp76",
  "driver": "sierra-wp76",
  "vendor": "Sierra Wireless",
  "name": "WP76xx",
  "usb": [ { "vid": "1199", "pid": "68c0" } ],
  "modelPattern": "^Model:\\s*WP76",
  "ports": { "dm": 0, "nmea": 2, "at": 3, "qmi": 8, "ecm": 19 },
  "library": [ "3gpp", "qualcomm", "sierra" ],
  "quickCommands": [ "ATI", "AT!GSTATUS?", "AT!LTEINFO?" ],
  "settings": { "cndPassword": "A710", "legatoHost": "192.168.2.2", "nmeaStart": "$GPS_START" }
}
```

| Key | Meaning |
|---|---|
| `id` | Unique profile id. A user file with an existing id overrides that profile. |
| `driver` | `quectel-ec25`, `sierra-wp76`, `nordic-nrf91`, `cinterion-els61` or `generic`. Defaults to `id`. |
| `vendor`, `name` | Shown in the sidebar, Setup and Device pages. |
| `usb` | USB ids that select this profile. |
| `modelPattern` | Regular expression (case-insensitive, multi-line) matched against the ATI answer. |
| `ports` | USB interface number per role: `at`, `nmea`, `dm`, `modem` (secondary AT), `qmi`, `ecm`. `bInterfaceNumber` is hex in sysfs; write the decimal value (0x13 → 19). |
| `library` | Command sets shown on the Commands page: `3gpp`, `quectel`, `sierra`, `qualcomm`, `nordic`, `nordic-slm`, `cinterion`. |
| `quickCommands` | Default quick commands for this modem. Your own edits are stored per modem. |
| `settings` | Driver settings, merged key by key with the bundled profile. EC25 and EG91: `lteBands`, and `noGnssRevision` (a variant without a GNSS receiver, see [EG91.md](EG91.md)); WP76: `cndPassword`, `legatoHost`; Cinterion: supported `lteBands`; Nordic: board band limits. Any modem may define `nmeaStart`. |

### Override a setting

`~/.config/qmodem/modems/sierra-wp76.json`:

```json
{ "id": "sierra-wp76", "settings": { "cndPassword": "1234" } }
```

**Definition** on the Device page then reads `bundled+user`.

### Add a modem that reuses a driver

A sibling module with the same command set needs only a profile. For example, a WP7702
with its own USB id:

```json
{
  "id": "sierra-wp7702", "driver": "sierra-wp76",
  "vendor": "Sierra Wireless", "name": "WP7702",
  "usb": [ { "vid": "1199", "pid": "68c1" } ],
  "modelPattern": "^Model:\\s*WP77",
  "ports": { "nmea": 2, "at": 3, "qmi": 8 },
  "library": [ "3gpp", "qualcomm", "sierra" ]
}
```

The packaged udev rule only knows the bundled modems. For a new USB id, add a rule of your
own (for example `/etc/udev/rules.d/79-qmodem-local.rules`) modelled on `78-qmodem.rules`.

`qmodemctl profiles` lists every profile with its source and the user directory.

A modem with a different command set needs a driver; see
[DEVELOPER.md](DEVELOPER.md#add-a-modem).
