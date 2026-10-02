#pragma once

#include <QString>

namespace ErrorCodes {

// 3GPP TS 27.007 +CME ERROR codes plus Quectel extensions (GNSS 5xx, TCP/IP 5xx).
QString cmeText(int code);
// 3GPP TS 27.005 +CMS ERROR codes.
QString cmsText(int code);
// ISO 7816-4 status words for APDU responses ("9000", "6A82", ...).
QString statusWordText(quint16 sw);

} // namespace ErrorCodes
