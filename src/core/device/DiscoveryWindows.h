#pragma once

#include "device/Discovery.h"

namespace Discovery {
QVariantList windowsSerialPorts();
ModemPorts windowsModem(const QVariantList &ports, const QString &path = {});
}
