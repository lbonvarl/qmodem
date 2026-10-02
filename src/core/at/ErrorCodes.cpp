#include "at/ErrorCodes.h"

#include <QHash>

namespace ErrorCodes {

QString cmeText(int code)
{
    static const QHash<int, const char *> table = {
        { 0, "Phone failure" },
        { 1, "No connection to phone" },
        { 3, "Operation not allowed" },
        { 4, "Operation not supported" },
        { 5, "PH-SIM PIN required" },
        { 10, "SIM not inserted" },
        { 11, "SIM PIN required" },
        { 12, "SIM PUK required" },
        { 13, "SIM failure" },
        { 14, "SIM busy" },
        { 15, "SIM wrong" },
        { 16, "Incorrect password" },
        { 17, "SIM PIN2 required" },
        { 18, "SIM PUK2 required" },
        { 20, "Memory full" },
        { 21, "Invalid index" },
        { 22, "Not found" },
        { 23, "Memory failure" },
        { 24, "Text string too long" },
        { 25, "Invalid characters in text string" },
        { 26, "Dial string too long" },
        { 27, "Invalid characters in dial string" },
        { 30, "No network service" },
        { 31, "Network timeout" },
        { 32, "Network not allowed - emergency calls only" },
        { 40, "Network personalization PIN required" },
        { 50, "Incorrect parameters" },
        { 100, "Unknown" },
        { 103, "Illegal MS" },
        { 106, "Illegal ME" },
        { 107, "GPRS services not allowed" },
        { 111, "PLMN not allowed" },
        { 112, "Location area not allowed" },
        { 113, "Roaming not allowed in this location area" },
        { 132, "Service option not supported" },
        { 133, "Requested service option not subscribed" },
        { 134, "Service option temporarily out of order" },
        { 148, "Unspecified GPRS error" },
        { 149, "PDP authentication failure" },
        { 150, "Invalid mobile class" },
        // Quectel GNSS
        { 501, "GNSS: invalid parameter" },
        { 502, "GNSS: operation not supported" },
        { 503, "GNSS: subsystem busy" },
        { 504, "GNSS: session is ongoing" },
        { 505, "GNSS: session not active" },
        { 506, "GNSS: operation timeout" },
        { 507, "GNSS: function not enabled" },
        { 508, "GNSS: time information error" },
        { 509, "GNSS: XTRA not enabled" },
        { 512, "GNSS: validity time out of range" },
        { 513, "GNSS: internal resource error" },
        { 514, "GNSS: locked" },
        { 515, "GNSS: end by E911" },
        { 516, "GNSS: no fix yet" },
        { 517, "GNSS: geo-fence ID does not exist" },
        { 549, "GNSS: unknown error" },
        // Quectel TCP/IP
        { 550, "TCP/IP: unknown error" },
        { 551, "TCP/IP: operation blocked" },
        { 552, "TCP/IP: invalid parameters" },
        { 553, "TCP/IP: memory not enough" },
        { 554, "TCP/IP: create socket failed" },
        { 555, "TCP/IP: operation not supported" },
        { 556, "TCP/IP: socket bind failed" },
        { 557, "TCP/IP: socket listen failed" },
        { 558, "TCP/IP: socket write failed" },
        { 559, "TCP/IP: socket read failed" },
        { 560, "TCP/IP: socket accept failed" },
        { 561, "TCP/IP: open PDP context failed" },
        { 562, "TCP/IP: close PDP context failed" },
        { 563, "TCP/IP: socket identity has been used" },
        { 564, "TCP/IP: DNS busy" },
        { 565, "TCP/IP: DNS parse failed" },
        { 566, "TCP/IP: socket connect failed" },
        { 567, "TCP/IP: socket has been closed" },
        { 568, "TCP/IP: operation busy" },
        { 569, "TCP/IP: operation timeout" },
        { 570, "TCP/IP: PDP context broken down" },
        { 571, "TCP/IP: cancel send" },
        { 572, "TCP/IP: operation not allowed" },
        { 573, "TCP/IP: APN not configured" },
        { 574, "TCP/IP: port busy" },
    };
    const auto it = table.constFind(code);
    return it == table.constEnd() ? QStringLiteral("Error %1").arg(code) : QString::fromLatin1(*it);
}

QString cmsText(int code)
{
    static const QHash<int, const char *> table = {
        { 300, "ME failure" },
        { 301, "SMS service of ME reserved" },
        { 302, "Operation not allowed" },
        { 303, "Operation not supported" },
        { 304, "Invalid PDU mode parameter" },
        { 305, "Invalid text mode parameter" },
        { 310, "SIM not inserted" },
        { 311, "SIM PIN required" },
        { 313, "SIM failure" },
        { 314, "SIM busy" },
        { 315, "SIM wrong" },
        { 320, "Memory failure" },
        { 321, "Invalid memory index" },
        { 322, "Memory full" },
        { 330, "SMSC address unknown" },
        { 331, "No network service" },
        { 332, "Network timeout" },
        { 500, "Unknown error" },
    };
    const auto it = table.constFind(code);
    return it == table.constEnd() ? QStringLiteral("Error %1").arg(code) : QString::fromLatin1(*it);
}

QString statusWordText(quint16 sw)
{
    const quint8 sw1 = sw >> 8;
    const quint8 sw2 = sw & 0xff;
    if (sw == 0x9000) return QStringLiteral("Success");
    if (sw1 == 0x61) return QStringLiteral("%1 bytes available (GET RESPONSE)").arg(sw2);
    if (sw1 == 0x6C) return QStringLiteral("Wrong Le, retry with %1").arg(sw2);
    if (sw1 == 0x91) return QStringLiteral("Success, proactive command pending");
    if (sw1 == 0x63 && (sw2 & 0xF0) == 0xC0)
        return QStringLiteral("Verification failed, %1 retries left").arg(sw2 & 0x0F);
    static const QHash<quint16, const char *> table = {
        { 0x6200, "Warning: state unchanged" },
        { 0x6281, "Warning: part of data may be corrupted" },
        { 0x6282, "Warning: end of file reached" },
        { 0x6700, "Wrong length" },
        { 0x6881, "Logical channel not supported" },
        { 0x6882, "Secure messaging not supported" },
        { 0x6981, "Command incompatible with file structure" },
        { 0x6982, "Security status not satisfied" },
        { 0x6983, "Authentication method blocked" },
        { 0x6985, "Conditions of use not satisfied" },
        { 0x6986, "Command not allowed" },
        { 0x6A80, "Incorrect data" },
        { 0x6A81, "Function not supported" },
        { 0x6A82, "File or application not found" },
        { 0x6A84, "Not enough memory" },
        { 0x6A86, "Incorrect P1/P2" },
        { 0x6A88, "Referenced data not found" },
        { 0x6B00, "Wrong parameters P1/P2" },
        { 0x6D00, "Instruction not supported" },
        { 0x6E00, "Class not supported" },
        { 0x6F00, "Technical problem" },
    };
    const auto it = table.constFind(sw);
    return it == table.constEnd() ? QStringLiteral("Status %1").arg(sw, 4, 16, QLatin1Char('0')).toUpper()
                                  : QString::fromLatin1(*it);
}

} // namespace ErrorCodes
