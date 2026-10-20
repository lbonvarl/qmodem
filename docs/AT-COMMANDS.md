# qmodem command catalogue

This is the human-readable companion of `data/commands.json`, the library that drives the
Command Library page, terminal autocomplete and the risk guard. Add your own entries in
`~/.config/qmodem/commands.json` (entries with an existing `id` replace the bundled one).

**Legend**
- **Risk:** `R` read-only · `W` write (reversible, persists or changes state) · `!` dangerous
  (reboot, NV or factory, PIN, eSIM, lock, power). Read-only mode blocks `W` and `!`.
- **EC25:** ✓ = run and parsed on EC25-E `EC25EFAR08A07M4G` during design (2026-10-02).
  ✗ = returned `ERROR` there. Blank = not yet verified. Check the syntax against the
  Quectel EC2x AT Commands Manual for the firmware in use.
- **EG91:** the same entries carry a `quectel-eg91` mark: ✓ answered on an EG91-E
  `EG91EFBR06A06M4G` (2026-10-06), `documented` = the module lists the syntax (`AT+QPING=?`,
  `AT+QGPS=?`) but it was not exercised (GNSS: the -E has no receiver), `unsupported` =
  refused (`AT+QCAINFO`, `AT+CPOL?`). See [EG91.md](EG91.md).
- **WP76:** the Sierra Wireless WP7607 (`SWI9X07Y_02.37.06.05`) has its own section,
  [§12](#12-sierra-wireless-wp76xx). In the library the marks are per modem profile
  (`"support": { "quectel-ec25": …, "sierra-wp76": … }`), and the Commands page shows the
  connected modem's.
- **Cinterion:** ELS61-E R2 entries are marked `documented`; the live AT channels were owned
  by ModemManager during integration. See [CINTERION.md](CINTERION.md) for details.
- **Std:** 3GPP TS 27.007 / 27.005, V.250, or `Q` = Quectel extension.
- **Timeout:** typical upper bound the AT engine should allow (the default is 2 s).

---

## 1. General and identity

| Command | Purpose | Risk | Std | EC25 | Notes |
|---|---|---|---|---|---|
| `AT` | Line check, resync after a timeout | R | V.250 | ✓ | |
| `ATI` | Manufacturer, model, revision | R | V.250 | ✓ | |
| `ATE0` / `ATE1` | Echo off/on | W | V.250 | | qmodem sets `ATE0` on init |
| `AT+CMEE=2` | Verbose `+CME ERROR` text | W | 27.007 | | Set on init |
| `AT+CGMI` / `AT+CGMM` / `AT+CGMR` | Manufacturer / model / revision | R | 27.007 | | |
| `AT+QGMR` | Full firmware version | R | Q | ✓ | e.g. `EC25EFAR08A07M4G_A0.301.A0.301` |
| `AT+CSUB` | Firmware sub-version | R | Q | | |
| `AT+CGSN` / `AT+GSN` | IMEI | R | 27.007 | ✓ | Redact in exports |
| `AT&V` | Show current config | R | V.250 | | |
| `AT&W` | Save user config | W | V.250 | | |
| `ATZ` | Restore the saved user profile | W | V.250 | | |
| `AT&F` | Factory defaults | ! | V.250 | | Typed confirmation |

## 2. Functionality, power and clock

| Command | Purpose | Risk | Std | EC25 | Notes |
|---|---|---|---|---|---|
| `AT+CFUN?` | Functionality level | R | 27.007 | ✓ | 1 full, 0 min, 4 flight |
| `AT+CFUN=0` / `=1` / `=4` | Radio off / on / flight | W | 27.007 | | Drops the connection |
| `AT+CFUN=1,1` | Reboot the module | ! | 27.007 | | Ports disappear, so the session must re-attach |
| `AT+QPOWD=1` | Power down | ! | Q | | Needs a hardware power cycle to return |
| `AT+QSCLK=1` | Allow sleep | W | Q | | Affects USB responsiveness |
| `AT+CCLK?` | Module clock | R | 27.007 | ✓ | TZ in **quarter hours** (`+08` = +2 h) |
| `AT+CTZU=1` | Auto time-zone update | W | 27.007 | | |
| `AT+QLTS=1` / `=2` | Network time, UTC / local | R | Q | ✓ | |
| `AT+QTEMP` | Temperature sensors (°C) | R | Q | ✓ | Three values on EC25 |
| `AT+CBC` | Supply voltage (mV) | R | 27.007 | ✓ | First two fields are meaningless on modules |
| `AT+QADC=0` | ADC input voltage | R | Q | | |
| `AT+QURCCFG="urcport"` | URC output port | R/W | Q | ✓ | Default `usbmodem` (ttyUSB3) |
| `AT+QINDCFG="all"` | URC indication switches | R/W | Q | | |

## 3. Network and radio

| Command | Purpose | Risk | Std | EC25 | Notes |
|---|---|---|---|---|---|
| `AT+CREG?` / `AT+CGREG?` / `AT+CEREG?` | CS / PS / EPS registration | R | 27.007 | ✓ | `5` = registered, roaming |
| `AT+CEREG=2` | Registration URCs with TAC and CI | W | 27.007 | | Enables `+CEREG:` URCs |
| `AT+COPS?` | Current operator, RAT | R | 27.007 | ✓ | `7` = E-UTRAN |
| `AT+COPS=3,2` | Numeric operator format | W | 27.007 | | |
| `AT+COPS=?` | Operator scan | R | 27.007 | | **Up to 180 s.** Use the secondary port |
| `AT+COPS=1,2,"20810",7` | Manual operator selection | W | 27.007 | | `AT+COPS=0` returns to automatic |
| `AT+CSQ` | RSSI / BER | R | 27.007 | ✓ | dBm = -113 + 2·n |
| `AT+QCSQ` | Per-RAT signal | R | Q | ✓ | LTE: `rssi,rsrp,sinr,rsrq`. SINR raw → `v/5-20` dB |
| `AT+QNWINFO` | Access tech, PLMN, band, channel | R | Q | ✓ | |
| `AT+QSPN` | Service provider name | R | Q | | |
| `AT+QENG="servingcell"` | Serving cell engineering data | R | Q | ✓ | LTE: state, mode, duplex, MCC, MNC, CI(hex), PCI, EARFCN, band, UL BW, DL BW, TAC(hex), RSRP, RSRQ, RSSI, SINR, srxlev… |
| `AT+QENG="neighbourcell"` | Neighbour cells (LTE intra/inter, WCDMA, GSM) | R | Q | ✓ | Field sets differ by RAT |
| `AT+QCAINFO` | Carrier aggregation status | R | Q | | If the firmware supports it |
| `AT+QSCAN=…` | Cell scan | R | Q | | Model-dependent |
| `AT+QCFG="band"` | Band masks (GW, LTE, TDS) | R/W | Q | ✓ | LTE `0x1a0000800d5` = B1,3,5,7,8,20,38,40,41 |
| `AT+QCFG="nwscanmode"` | RAT scan mode (0 auto, 1 GSM, 2 UMTS, 3 LTE) | R/W | Q | ✓ | |
| `AT+QCFG="nwscanseq"` | RAT scan order | R/W | Q | | |
| `AT+QCFG="roamservice"` | Roaming allowed | R/W | Q | ✓ | `255` = auto |
| `AT+QCFG="servicedomain"` | CS/PS domain | R/W | Q | | |
| `AT+QNWLOCK="common/4g"` | Lock to EARFCN / PCI | ! | Q | | Can leave you without service. Snapshot and revert |
| `AT+QNWPREFCFG="mode_pref"` | RAT preference (5G modules) | R/W | Q | ✗ | Not on EC25. Use `nwscanmode` |
| `AT+CPOL?` | Preferred PLMN list (SIM) | R | 27.007 | | |

## 4. SIM and UICC

| Command | Purpose | Risk | Std | EC25 | Notes |
|---|---|---|---|---|---|
| `AT+CPIN?` | SIM / PIN state | R | 27.007 | ✓ | |
| `AT+CPIN="xxxx"` | Enter PIN / PUK | ! | 27.007 | | Show retries first. Never log the value |
| `AT+QPINC?` | PIN / PUK retries left | R | Q | | |
| `AT+CLCK="SC",2` | PIN lock status | R | 27.007 | | |
| `AT+CLCK="SC",0/1,"pin"` | Disable / enable PIN | ! | 27.007 | | |
| `AT+CPWD="SC","old","new"` | Change PIN | ! | 27.007 | | |
| `AT+CIMI` | IMSI | R | 27.007 | ✓ | Redact |
| `AT+QCCID` / `AT+CCID` | ICCID | R | Q | ✓ | Redact |
| `AT+CNUM` | MSISDN | R | 27.007 | ✓ | Often empty |
| `AT+QINISTAT` | SIM initialisation status | R | Q | | |
| `AT+QSIMDET?` | SIM hot-plug detection | R/W | Q | ✓ | |
| `AT+QSIMSTAT?` | SIM inserted status URC config | R/W | Q | ✓ | |
| `AT+CRSM=176,28486,0,0,17` | Read EF SPN (restricted SIM access) | R | 27.007 | | Generic EF reader |
| `AT+CSIM=<len>,"<apdu>"` | Raw APDU on the basic channel | R/! | 27.007 | ✓ | Raw console only. MANAGE CHANNEL works through it (`0070000001` → `019000`), and so do SELECT (`61xx`, the FCI) and ES10 with the channel in the class byte |
| `AT+CCHO="<AID>"` | Open a logical channel | R* | 27.007 | ✓ | *Must be closed. Tracked by LogicalChannelManager |
| `AT+CGLA=<ch>,<len>,"<apdu>"` | APDU on a logical channel | R/! | 27.007 | ✓ | `len` = number of hex characters. A SELECT inside it answers `ERROR`, so the SELECT response (FCI) is not available over CCHO. Accepts the channel in the class byte (`81E29100…`, `81C00000xx`) |
| `AT+CCHC=<ch>` | Close a logical channel | R | 27.007 | ✓ | `ERROR` if it's already closed |

### 4.1 eUICC (ES10 over the ISD-R), read-only set

ISD-R AID: `A0000005591010FFFFFFFF8900000100`. Each call is `AT+CCHO` → `AT+CGLA` → (if `61xx`)
GET RESPONSE `00C00000xx` → `AT+CCHC`.

| Function | APDU (STORE DATA) | EC25 | Response |
|---|---|---|---|
| GetEID | `80E2910006BF3E035C015A` | ✓ | `BF3E 12 5A 10 <EID 16 B>` + `9000` |
| GetEuiccInfo1 | `80E2910003BF2000` | | `BF20 …` (SVN, CI PKIDs) |
| GetEuiccInfo2 | `80E2910003BF2200` | | `BF22 …` (versions, free memory, …) |
| GetProfilesInfo | `80E2910003BF2D00` | | `BF2D …` (ICCID, state, name, provider, class per profile) |
| GetEuiccConfiguredAddresses | `80E2910003BF3C00` | | `BF3C …` (default SM-DP+, root SM-DS) |
| ListNotification | `80E2910003BF2800` | | `BF28 …` (seq number, event, address, ICCID per notification) |
| Enable / Disable / Delete profile, download | ES10c `BF31` / `BF32` / `BF33`, ES10b | | **!** Run by the Kigen SDK's `lpa` through the eSIM bridge ([ESIM.md](ESIM.md)) |

Status words: `9000` OK · `61xx` xx bytes available (use GET RESPONSE) · `6Cxx` wrong Le,
retry with xx · `6A82` file or applet not found · `6A88` reference data not found ·
`6D00` INS not supported · `6E00` CLA not supported · `6985` conditions not satisfied.

## 5. Packet data and IP services

| Command | Purpose | Risk | Std | EC25 | Notes |
|---|---|---|---|---|---|
| `AT+CGDCONT?` | PDP context definitions | R | 27.007 | ✓ | |
| `AT+CGDCONT=1,"IP","apn"` | Define a context | W | 27.007 | | Can break the NM/MM profile. Warn |
| `AT+CGACT?` | Context activation state | R | 27.007 | ✓ | |
| `AT+CGACT=1,1` / `=0,1` | Activate / deactivate | W | 27.007 | | Defer to NM/MM if they own the bearer |
| `AT+CGPADDR` | Context IP addresses | R | 27.007 | ✓ | |
| `AT+CGCONTRDP=1` | Dynamic params (DNS, gateway, MTU) | R | 27.007 | | |
| `AT+CGEQOS?` | EPS QoS | R | 27.007 | | |
| `AT+QICSGP=1` | TCP/IP context config (APN, auth) | R/W | Q | | |
| `AT+QIACT?` / `AT+QIACT=1` / `AT+QIDEACT=1` | Quectel TCP/IP context | R/W | Q | ✓ | `QIACT?` was empty while `CGACT` was active |
| `AT+QPING=1,"8.8.8.8",4,4` | Ping from the module | R | Q | ✓ | `OK` first, then URCs `+QPING: 0,…` and the summary `+QPING: 0,sent,rcvd,lost,min,max,avg` |
| `AT+QIDNSCFG=1` | DNS servers | R/W | Q | | |
| `AT+QIDNSGIP=1,"host"` | DNS lookup | R | Q | | Results come as `+QIURC: "dnsgip"` URCs |
| `AT+QNTP=1,"pool.ntp.org"` | NTP sync | W | Q | | URC result |
| `AT+QHTTPURL` / `AT+QHTTPGET` / `AT+QHTTPREAD` | HTTP probe | R | Q | | Multi-step with the `CONNECT` prompt |
| `AT+QGDCNT?` / `AT+QGDCNT=0` | Data counters, read / reset | R/W | Q | | |
| `AT+QCFG="usbnet"` | USB network mode (0 QMI/RmNet, 1 ECM, 2 MBIM, 3 RNDIS) | ! | Q | ✓ | Changes the USB composition, needs a reboot |

## 6. GNSS

| Command | Purpose | Risk | Std | EC25 | Notes |
|---|---|---|---|---|---|
| `AT+QGPS?` | Engine state | R | Q | ✓ | |
| `AT+QGPS=1` | Start the engine | W | Q | | `+CME ERROR: 504` = already running |
| `AT+QGPSEND` | Stop the engine | W | Q | | Only if qmodem started it |
| `AT+QGPSLOC=2` | Fix (decimal degrees) | R | Q | ✓ | UTC, lat, lon, HDOP, alt, fix, COG, spkm, spkn, date, nsat. `516` = no fix |
| `AT+QGPSGNMEA="GGA"` (GGA, RMC, GSV, GSA, VTG) | NMEA sentence through AT | R | Q | ✓ | Needs `nmeasrc` = 1 |
| `AT+QGPSCFG="outport","usbnmea"` | NMEA output port | W | Q | | |
| `AT+QGPSCFG="nmeasrc",1` | Allow NMEA through AT | W | Q | | |
| `AT+QGPSCFG="gpsnmeatype",31` | GPS sentence mask | W | Q | | Also `glonassnmeatype`, `galileonmeatype`, `beidounmeatype`, `gsvextnmeatype` |
| `AT+QGPSCFG="gnssconfig"` | Constellation combination | W | Q | | Value meanings are model-specific |
| `AT+QGPSCFG="autogps"` | Start GNSS at boot | W | Q | | |
| `AT+QGPSCFG="fixfreq"` | Fix rate (Hz) | W | Q | | |
| `AT+QGPSXTRA=1` | Enable XTRA assistance | W | Q | | |
| `AT+QGPSXTRATIME=…` | Inject time for XTRA | W | Q | | |
| `AT+QGPSXTRADATA="UFS:xtra2.bin"` | Inject an XTRA file | W | Q | | Upload with `AT+QFUPL` first |
| `AT+QGPSDEL=0` | Delete assistance data (cold start) | W | Q | | For TTFF tests |

## 7. SMS and USSD

| Command | Purpose | Risk | Std | EC25 | Notes |
|---|---|---|---|---|---|
| `AT+CMGF=1` / `=0` | Text / PDU mode | W | 27.005 | | |
| `AT+CSCS="GSM"` / `"UCS2"` | Character set | W | 27.007 | | |
| `AT+CPMS?` | Message storage and usage | R | 27.005 | | |
| `AT+CMGL="ALL"` (text) / `AT+CMGL=4` (PDU) | List messages | R | 27.005 | | |
| `AT+CMGR=<i>` | Read a message | R* | 27.005 | | *Marks it as read |
| `AT+CMGS="<num>"` | Send (`>` prompt, end with Ctrl-Z) | W | 27.005 | | |
| `AT+CMGD=<i>` | Delete a message | W | 27.005 | | |
| `AT+CNMI=2,1` | New-message URCs (`+CMTI`) | W | 27.005 | | |
| `AT+CSCA?` | SMS centre | R | 27.005 | ✓ | |
| `AT+CUSD=1,"*100#",15` | USSD request | W | 27.007 | | Reply comes as a `+CUSD` URC |

## 8. Module file system (UFS)

| Command | Purpose | Risk | Std | EC25 | Notes |
|---|---|---|---|---|---|
| `AT+QFLDS="UFS"` | Free and total space | R | Q | | |
| `AT+QFLST="*"` | List files | R | Q | | |
| `AT+QFUPL="<name>",<size>` | Upload a file (`CONNECT`, raw bytes) | W | Q | | For XTRA |
| `AT+QFDWL="<name>"` | Download a file | R | Q | | |
| `AT+QFDEL="<name>"` | Delete a file | W | Q | | |

## 9. Dangerous or maintenance (library only, always gated)

| Command | Purpose | Risk | Notes |
|---|---|---|---|
| `AT+QPRTPARA=1/3/4` | Save / restore / clear NV backup | ! | Read the manual first |
| `AT+QCFG="nvrestore",0` | Restore NV to factory | ! | Loses calibration-adjacent config |
| `AT+QFOTADL="<url>"` | FOTA firmware download | ! | Out of scope for v1 (listed for completeness) |
| `AT+QCFG="usbcfg"` | USB composition (VID/PID/interfaces) | ! | Can make ports disappear |

## 10. Error decoding (subset)

| Code | Meaning |
|---|---|
| `+CME ERROR: 3` | Operation not allowed |
| `+CME ERROR: 4` | Operation not supported |
| `+CME ERROR: 10` | SIM not inserted |
| `+CME ERROR: 13` | SIM failure |
| `+CME ERROR: 16` | Incorrect password |
| `+CME ERROR: 30` | No network service |
| `+CME ERROR: 50` | Incorrect parameters |
| `+CME ERROR: 504` | GNSS session is ongoing |
| `+CME ERROR: 505` | GNSS session not active |
| `+CME ERROR: 516` | GNSS not fixed yet |

## 11. Library entry format (`data/commands.json`)

```json
{
  "id": "qping",
  "area": "data",
  "template": "AT+QPING={cid},\"{host}\",{timeout},{count}",
  "summary": "Ping from the module",
  "risk": "R",
  "support": { "quectel-ec25": "verified" },
  "urc": "+QPING",
  "params": [
    { "name": "cid", "type": "int", "default": "1" },
    { "name": "host", "type": "string", "default": "8.8.8.8" },
    { "name": "timeout", "type": "int", "default": "4", "min": 1, "max": 255 },
    { "name": "count", "type": "int", "default": "4", "min": 1, "max": 10 }
  ]
}
```

- `risk`: `R`, `W` or `!`. `match` (optional regex) classifies typed commands. Otherwise the
  template is turned into a pattern (`{param}` matches anything). When several entries match,
  the highest risk wins, and unknown commands that assign a value count as `W`.
- `type`: `int`, `string`, `hex`, `enum` (with `options: [{value, label}]`) or `secret` (masked, never logged).
- `urc`: the command completes on that URC after `OK`. `timeoutMs` overrides the default 15 s.
- `sensitive`: hide the value in history and logs.
- `vendor`: `3gpp`, `quectel`, `sierra`, `qualcomm`, `nordic`, `nordic-slm` or `cinterion`. Derived from the prefix when absent. The
  Commands page shows the sets listed in the connected modem's profile.
- `support`: per modem profile id, `verified`, `documented` or `unsupported`. The v1.0 field `ec25` is still read.
- Macros may carry `"modems": ["<profile id>"]` to appear only for those modems.

## 12. Sierra Wireless WP76xx

Verified on a WP7607 (`SWI9X07Y_02.37.06.05`, Legato 21.05) on a mangOH board, 2026-10-03.
Proprietary `!` commands need `AT!ENTERCND="A710"` first; qmodem sends it when it connects. Read
answers are multi-line text (`Key: value` pairs separated by tabs) rather than `+PREFIX:` fields.

| Command | Purpose | Risk | Notes |
|---|---|---|---|
| `ATI` | Manufacturer, model, revision, IMEI, IMEI SV, FSN | R | `Key: value` lines |
| `AT!PRIID?`, `AT!IMPREF?`, `AT!SKU?`, `AT!HWID?` | Carrier PRI, firmware/carrier image, SKU, hardware revision | R | |
| `AT!USBCOMP?` | USB composition | R | `0008010D (diag,nmea,modem,rmnet0,ecm)` |
| `AT!USBCOMP=<cfg>,<type>,<mask>` | Change the USB composition | ! | Can hide the AT port after reset |
| `AT!RESET` | Reset the module | ! | The USB ports disappear while it restarts |
| `AT!GSTATUS?` | Mode, band, bandwidth, EARFCN, RSSI and RSRP per antenna (RxM/RxD), RSRQ, SINR, Tx power, TAC, cell id, EMM/RRC/PS state, temperature | R | qmodem's fast poll |
| `AT!LTEINFO?` | Serving cell (EARFCN, PLMN, TAC, CID, band, bandwidth, PCI, RSRQ/RSRP/RSSI, RXLV), intra-/inter-frequency LTE and WCDMA neighbours | R | The intra list repeats the serving cell |
| `AT!SELRAT?`, `AT!SELRAT=?` | RAT selection and the modes the module offers | R | 00 Automatic, 01 UMTS, 02 GSM, 05 GSM+UMTS, 06 LTE, 07 GSM+UMTS+LTE, 11 UMTS+LTE, 12 GSM+LTE |
| `AT!SELRAT=<nn>` | Select the RAT | W | |
| `AT!BAND?`, `AT!BAND=?` | Current band preset with masks; presets and the band legend | R | Mask column order differs between the two |
| `AT!BAND=<nn>` | Select a band preset | W | 00 All bands, 06 Europe, 09 LTE ALL… |
| `AT!PCTEMP?`, `AT!PCVOLT?` | Temperature and voltage with thermal/power state | R | |
| `AT+CPINR` | PIN/PUK retries | R | 3GPP |
| `AT+CCID` | ICCID and EID | R | `+CCID: <iccid>,<eid>` |
| `AT+CEREG?` | EPS registration | R | Adds the RAC field: `2,5,"<tac>","<rac>","<ci>",7` |
| `AT+CGPADDR` | PDP addresses | R | Unquoted; zero addresses for inactive contexts |
| `AT+CCHO` / `AT+CGLA` | Logical channels | – | ✗ `Parameters error`: use `AT+CSIM` |
| `AT+CSIM=10,"0070000001"` | MANAGE CHANNEL open | ! | Answer `<channel>9000`; put the channel in the CLA of later APDUs (`8N…`, `0N…`) |
| `AT+CSIM=10,"007080<nn>00"` | MANAGE CHANNEL close | ! | Close only the channel you opened |
| `AT!GPSSTATUS?` | Session and last fix status, TTFF | R | `Fix Session Status = ACTIVE/NONE/FAIL` |
| `AT!GPSTRACK=1,255,50,1000,1` | Start a tracking session (standalone, continuous, 1 s) | W | `ERROR` while a session runs |
| `AT!GPSEND=0` | End the session | W | `OK` even without a session |
| `AT!GPSCLRASSIST=1,1,1,1,1` | Delete ephemeris, almanac, position, time, iono | W | Cold start (syntax from `=?`; qmodem runs it after `AT!GPSEND=0`) |
| `AT!GPSAUTOSTART?` / `=<0-2>` | Auto start: disabled, on boot, when the NMEA port is opened | R/W | Factory default 2 |
| `AT!GPSNMEACONFIG?`, `AT!GPSXTRADATAENABLE?`, `AT!GPSLOC?` | NMEA output, XTRA settings, last position | R | |
| `AT+QCSQ`, `AT+QENG` | Quectel signal and cell | – | ✗ `ERROR` |
| `$GPS_START` / `$GPS_STOP` | Start or stop NMEA output | – | Written to the **NMEA port** (`ttyUSB1`), not the AT port. The port is silent until `$GPS_START` |


## 13. Nordic nRF9151 / Thingy:91 X

The library adds 89 Nordic entries (native, legacy SLM and Serial Modem). Entries
are **documented**, not marked as verified on physical modem firmware. Firmware
requirements, command dialects and the feature matrix are in [NORDIC.md](NORDIC.md).
The `firmware` field filters incompatible serial application templates.

| Command family | Purpose | Risk |
|---|---|---|
| `CGMI`, `CGMM`, `CGMR`, `CGSN=1`, `%HWVERSION`, `%XMODEMUUID` | Identity | R |
| `%XMONITOR`, `CESQ`, `CSQ`, `CSCON?`, `%NCELLMEAS` | Registration, serving/neighbor cells, signal and RRC | R |
| `%XBANDLOCK?`, `%XCBAND`, `%XSYSTEMMODE?` | Band masks, supported bands and technology/GNSS mode | R |
| `%XBANDLOCK=2,"mask"`, `%XSYSTEMMODE=…` | Runtime bands and RAT (set offline) | W |
| `%XBANDLOCK=0`, `%XFACTORYRESET`, `#XRESET`, `#XSLEEP` | Permanent lock clearing, resets, sleep/shutdown | ! |
| `CPSMS`, `CEDRXS`, `CEDRXRDP`, `%XDATAPRFL`, `%RAI` | IoT power and connection preferences | R/W |
| `%XTEMP?`, `%XVBAT`, `%XCONNSTAT?` | Temperature, voltage, data/SMS/packet statistics | R |
| `%XICCID`, `CPINR`, `CCHO`, `CGLA`, `CCHC` | SIM and UICC access | R/! |
| `#XSLMVER` / `#XSMVER`, `#XCLAC` | Application version and compiled commands | R |
| `#XGPS` / `#XGNSS`, `#XGPSDEL` / `#XGNSSDEL` | GNSS status, start/stop and assistance deletion | R/W |
| `#XPING`, `#XGETADDRINFO` | Module ping and DNS | R |
| `#XSOCKET`, `#XSSOCKET`, `#XCONNECT`, `#XSEND`, `#XRECV` | Sockets; parameter layouts depend on firmware | R/W |
| `#XHTTPCCON` + `#XHTTPCREQ` (SLM); handle-based `#XHTTPCREQ` (SM) | HTTP text command templates | W |
| `#XMQTTCON`, `#XMQTTPUB`, `#XMQTTSUB`, `%CMNG` | MQTT and credential management | R/W/! |
| `#XPPP` | Optional PPP firmware control; no host PPP/CMUX implementation | R/W |

Both asynchronous cell measurements and ping use the engine's URC collection.
GNSS position notifications are separated from AT query responses. Socket payload
streaming and binary/transparent data mode require a dedicated transfer tool.

## 14. Cinterion ELS61-E R2 / Zoom 4625

Commands below follow the ELS61-E R2 AT Command Set 02.000a. Library support is marked
`documented` rather than physically verified: ModemManager retained ownership of the USB AT
interfaces while this driver was integrated.

| Command | Purpose | Risk | Notes |
|---|---|---|---|
| `AT^SMONI` | Serving-cell data | R | 2G/3G/4G layouts; qmodem polls and normalizes the result |
| `AT^SMONP` | Neighbor cells | R | qmodem polls only when registered; do not run while deregistered |
| `AT^SXRAT?` / `AT^SXRAT=<0-6>` | Read / select GSM, UMTS and LTE combinations | R/W | May cause cell reselection or detachment |
| `AT^SCFG="Radio/Band/2G|3G|4G"` | Read the band masks | R | Hex bit masks; GSM 900/1800, UMTS B1/B8, LTE B1/B3/B8/B20/B28 |
| `AT^SCFG="Radio/Band/2G|3G","0x…"` | Set GSM or UMTS bands | W | `0x04`/`0x10` for GSM 900/1800; `0x01`/`0x80` for UMTS B1/B8 |
| `AT^SCFG="Radio/Band/4G","0x…"` | Set LTE band mask | W | Immediate; zero and unsupported masks are rejected by the UI |
| `AT+CPINR`, `AT+CCID`, `AT+CCHO`, `AT+CGLA`, `AT+CCHC` | SIM retries/ICCID and logical-channel APDUs | R/! | `CCHO/CGLA` is the eUICC transport; card contents determine whether ISD-R exists |
| `AT^SBV`, `AT^SCTM?` | Supply voltage and thermal status | R | Temperature value only when `tempCtrl=1`; qmodem does not enable it |
| `AT^SICS?`, `AT^SICI?` | Embedded data profiles and connection state | R | Separate from the host's ECM bearer |
| `AT^SIPS="connection","save",<id>` | Persist one embedded data profile | W | Writes the selected connection profile to non-volatile storage |
| `AT^SICS=<id>,conType,GPRS0` / `none`, `AT^SICS=<id>,apn,"<apn>"` | Define / remove an internet connection profile | W | Volatile; refused while the profile's connection is up |
| `AT^SISX=Ping,<profile>,<address>,<count>,<timelimit>`, `AT^SISX=HostByName,<profile>,"<name>"` | Module-side ping and DNS | W | Need a configured profile (else `invalid index`); do not quote an IP address in Ping; data charges |
| `AT+CMUX=0` | Enter 3GPP 27.010 basic-mode multiplexing | ! | Host initiates within five seconds; default maximum frame size 98 bytes. qmodem keeps CMUX off because multiple AT and ECM USB interfaces are already present. |
| `AT^SSRVSET="actSrvSet"` | Read ECM/MBIM service set | R | Writing a different set requires restart and changes the USB composition |

The ELS61-E R2 documentation does not specify a GNSS receiver or module-side NTP service.
Its auxiliary ACM port labels are not evidence of NMEA output. The full feature scope and
USB layout are in [CINTERION.md](CINTERION.md).
