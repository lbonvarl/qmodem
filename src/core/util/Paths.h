#pragma once

#include <QDir>
#include <QStandardPaths>

namespace Paths {

inline QString genericStateLocation()
{
    // XDG_STATE_HOME wins on every platform, as XDG_CONFIG_HOME does for QSettings'
    // INI files on macOS: tests and tools isolate state (and child processes) through
    // it. Relative XDG paths are invalid. Qt's test mode keeps its own location.
    const QString xdg = qEnvironmentVariable("XDG_STATE_HOME");
    if (QDir::isAbsolutePath(xdg) && !QStandardPaths::isTestModeEnabled()) return QDir::cleanPath(xdg);
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
    return QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation);
#else
    // GenericStateLocation was added in Qt 6.7; use the same locations before it.
    if (QStandardPaths::isTestModeEnabled()) return QDir::homePath() + QStringLiteral("/.qttest/state");
#ifdef Q_OS_MACOS
    return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + QStringLiteral("/State");
#else
    return QDir::homePath() + QStringLiteral("/.local/state");
#endif
#endif
}

} // namespace Paths
