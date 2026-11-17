#pragma once

#include <QDir>
#include <QFile>
#include <QSettings>
#include <QStandardPaths>

namespace Paths {

// QSettings' INI files follow XDG_CONFIG_HOME on Linux and macOS, not on Windows
// (%APPDATA%). Make them follow it there too, so tools and screenshot runs can use
// a clean settings file. Call before the first Settings is created.
inline void followConfigHome()
{
#ifdef Q_OS_WIN
    const QString xdg = qEnvironmentVariable("XDG_CONFIG_HOME");
    if (QDir::isAbsolutePath(xdg)) QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, QDir::cleanPath(xdg));
#endif
}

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

// What qmodem writes can hold PINs (quick commands), identifiers and positions: its
// directories are 0700 and its files 0600, whatever the umask.
inline void restrictDir(const QString &dir)
{
    QDir().mkpath(dir);
    QFile::setPermissions(dir, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
}

inline void restrictFile(const QString &path)
{
    QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
}

inline QString privateStateDir()
{
    const QString dir = genericStateLocation() + QStringLiteral("/qmodem");
    restrictDir(dir);
    return dir;
}

} // namespace Paths
