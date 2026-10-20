#pragma once

#include <QString>

// Redaction mode for free text (terminal lines, event log, job titles): masks
// ICCID/EID/IMEI/IMSI-like digit runs, cell identity and TAC/LAC fields of the
// serving-cell and registration responses, IP addresses and coordinates. The
// per-field kinds ("imsi", "ip", "cell", …) are AppContext::redact.
namespace Redact {

QString text(const QString &s);

} // namespace Redact
