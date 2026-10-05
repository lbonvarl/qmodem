# Cinterion ELS61-E R2 / Zoom 4625

qmodem 1.4.0 adds a profile and driver for the USB modem `1e2d:005b`. The attached sample
was identified by ModemManager as **ELS61-E R2**, firmware `02.000`, and enumerated as a
multi-interface USB device. The driver and parsers follow the ELS61-E R2 AT Command Set
02.000 and Hardware Interface Description 02.000b. The USB product string calls this device
“Zoom 4625”; the modem itself reports ELS61-E R2.

## Radio and supported features

The ELS61-E R2 is an LTE Cat 1 module with GSM/EDGE, UMTS/HSPA+ and LTE. The E variant
supports GSM 900/1800, UMTS bands 1 and 8, and LTE bands 1, 3, 8, 20 and 28. qmodem reads
all three native hexadecimal masks, provides an LTE band editor, and lists documented GSM
and UMTS mask writes in the Commands page. It also offers the module's seven `AT^SXRAT`
radio modes. A band or RAT change can detach the modem or force cell reselection.

The Radio page reads serving-cell details on GSM, UMTS and LTE from `AT^SMONI`, plus
`AT+CSQ`; it also polls `AT^SMONP` neighbor cells while registered. The modem's 2G/3G/4G
serving-cell formats differ, so qmodem normalizes their identifiers and signal values. The
driver also polls 3GPP registration/operator/PDP state, SIM lock and retry information,
ICCID, IMSI, clock, supply voltage (`AT^SBV`), thermal state and board temperature
(`AT^SCTM?`). The temperature is only reported with `tempCtrl` enabled, so qmodem sends
`AT^SCTM=0,1` when it connects (URC presentation stays off; the setting is not stored).
`AT+CPINR` is not supported on firmware 02.000: PIN/PUK counters come from `AT^SPIC`.

The SIM page can use the standard logical-channel APDU path (`AT+CCHO`, `AT+CGLA`,
`AT+CCHC`) for read-only eUICC inspection. The card must itself contain the ISD-R applet.
`AT+CCHO` returns an opaque session id (257), and STORE DATA answers a bare `9000` with the
response kept for GET RESPONSE instead of `61xx`; qmodem fetches it. Validated on hardware:
EID, profile list and EuiccInfo2.
The module supplies APDU transport; it is not an eUICC. Profile changes remain outside
qmodem and are delegated to lpac.

The Data page shows 3GPP PDP contexts and the module's embedded connection profiles and
live connection information (`AT^SICS?`, `AT^SICI?`). Module-side ping and DNS use
`AT^SISX`; when no bearer is open, the module may implicitly open a default-APN bearer.
That embedded IP path is distinct from host networking. Host traffic uses the USB ECM
network interfaces through ModemManager and NetworkManager. If you configure a module-side
APN with `AT^SICS`, `AT^SIPS="connection","save",<id>` saves it to non-volatile memory.
The Commands page has this persistence operation. These diagnostics
can create billable data traffic.

## USB ownership and CMUX

The observed USB layout includes a primary AT interface (if00), a secondary AT interface
(if02), auxiliary ACM interfaces, and two ECM network interfaces (if0a and if0c). qmodem
opens the secondary AT interface, normally `/dev/ttyACM1`. Its udev rule reserves only
if02 for qmodem; ModemManager retains the primary interface and both ECM interfaces. This
keeps host data available and avoids taking the primary management channel away from
ModemManager. Interface numbering is the stable selector; the `/dev/ttyACM*` number can
change after reconnect.

The ELS61-E R2 manual documents 3GPP TS 27.010 CMUX, basic mode. The terminal is the initiator
and must establish the control channel within five seconds; the default maximum frame size
is 98 bytes. qmodem does not switch this device into CMUX: its USB composition already
provides separate AT channels, and the host ECM links carry data. The Commands page lists
`AT+CMUX=0` for manual use and marks it dangerous because entering CMUX without a host
multiplexer session interrupts normal AT access.

## Limitations and validation

The ELS61-E R2 hardware and AT manuals do not document a GNSS/GPS receiver. ModemManager
may label one auxiliary ACM port as “GPS” based on interface classification, but that label
does not establish that this modem can produce GNSS fixes or NMEA. qmodem therefore hides
GNSS controls for this profile. There is no native module NTP integration; qmodem displays
the module clock and leaves network time-zone updates to standard AT commands.

The USB ID and reported model/firmware were observed on the connected modem. ModemManager
owned the AT interfaces during integration, so qmodem's live polling and write actions
could not be exercised without changing ownership. Release 1.4.0 has automated profile,
discovery, parser, action, and UI-build coverage; the first direct UI run on the modem is
still needed to validate polling and the ECM data path. Install/update the qmodem udev rule
from Setup before testing, then close ModemManager's claim on if02 if it is still present.

## Vendor documents

- [ELS61-E R2 Hardware Interface Description 02.000b](https://www.gs-m2m.de/fileadmin/Bilder/GSM_Module/Module/ELS61/els61_er2_hid_v02000b.pdf)
- [ELS61-E R2 AT Command Set 02.000a](https://www.esea.cz/support/cinterion/els61/doc/v02-000/els61-er2_atc_v02000a.pdf)
