#include "system/SystemStatus.h"

#include "system/Process.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>

#ifdef Q_OS_WIN
#include <iterator>
#include <windows.h>
#else
#include <grp.h>
#include <pwd.h>
#include <unistd.h>
#endif

namespace {

#ifdef Q_OS_WIN

// The uucp group, the udev rule and the polkit helper are Linux setup: on Windows,
// as on macOS, the Setup page hides them (Qt.platform.os).
QString currentUser()
{
    return qEnvironmentVariable("USERNAME");
}

bool processInGroup(const char *)
{
    return false;
}

bool userListedInGroup(const char *, const QString &)
{
    return false;
}

#else

QString currentUser()
{
    const passwd *pw = getpwuid(getuid());
    return pw ? QString::fromLocal8Bit(pw->pw_name) : QString();
}

bool processInGroup(const char *name)
{
    const group *g = getgrnam(name);
    if (!g) return false;
    const gid_t target = g->gr_gid;
    if (getegid() == target) return true;
    const int n = getgroups(0, nullptr);
    if (n <= 0) return false;
    QList<gid_t> groups(n);
    if (getgroups(n, groups.data()) < 0) return false;
    return groups.contains(target);
}

bool userListedInGroup(const char *groupName, const QString &user)
{
    const group *g = getgrnam(groupName);
    if (!g || !g->gr_mem) return false;
    for (char **m = g->gr_mem; *m; ++m)
        if (QString::fromLocal8Bit(*m) == user) return true;
    return false;
}

#endif // Q_OS_WIN

} // namespace

SystemStatus::SystemStatus(QObject *parent)
    : QObject(parent)
{
    m_user = currentUser();
    m_helper = findHelper();
    m_pkexec = Process::exists(QStringLiteral("pkexec"));
    refresh();
}

QString SystemStatus::findHelper()
{
    const QStringList candidates = {
        QStringLiteral("/usr/lib/qmodem/qmodem-setup"),
        QStringLiteral("/usr/local/lib/qmodem/qmodem-setup"),
        QCoreApplication::applicationDirPath() + QStringLiteral("/../lib/qmodem/qmodem-setup"),
        QStringLiteral(QMODEM_SOURCE_DIR "/packaging/qmodem-setup"),
    };
    for (const QString &c : candidates) {
        const QFileInfo fi(c);
        if (fi.exists() && fi.isExecutable()) return fi.canonicalFilePath();
    }
    return {};
}

bool SystemStatus::portRuleInstalled() const
{
    return QFile::exists(QStringLiteral("/etc/udev/rules.d/78-qmodem.rules"))
        || QFile::exists(QStringLiteral("/usr/lib/udev/rules.d/78-qmodem.rules"));
}

bool SystemStatus::ruleTextCovers(const QString &ruleText, const QString &vid, const QString &pid)
{
    const QString needle = QStringLiteral("ATTRS{idVendor}==\"%1\", ATTRS{idProduct}==\"%2\"").arg(vid.toLower(), pid.toLower());
    for (const QString &line : ruleText.split(u'\n'))
        if (!line.trimmed().startsWith(u'#') && line.contains(needle, Qt::CaseInsensitive)) return true;
    return false;
}

bool SystemStatus::portRuleCovers(const QString &vid, const QString &pid) const
{
    if (vid.isEmpty()) return false;
    for (const char *path : { "/etc/udev/rules.d/78-qmodem.rules", "/usr/lib/udev/rules.d/78-qmodem.rules" }) {
        QFile f(QString::fromLatin1(path));
        if (!f.open(QIODevice::ReadOnly)) continue;
        return ruleTextCovers(QString::fromUtf8(f.readAll()), vid, pid); // the first one found wins
    }
    return false;
}

bool SystemStatus::canAccess(const QString &devicePath)
{
    if (devicePath.isEmpty()) return false;
#ifdef Q_OS_WIN
    // Any user may open a COM port on Windows; there is no group to be in. Check
    // only that the device exists: opening it to find out would take it from
    // whoever holds it, and toggle its DTR.
    QString name = devicePath;
    if (name.startsWith(QLatin1String("\\\\.\\"))) name = name.mid(4);
    wchar_t target[512];
    return QueryDosDeviceW(reinterpret_cast<const wchar_t *>(name.utf16()), target, DWORD(std::size(target))) != 0;
#else
    return ::access(QFile::encodeName(devicePath).constData(), R_OK | W_OK) == 0;
#endif
}

void SystemStatus::refresh()
{
    m_inUucp = processInGroup("uucp");
    m_uucpPending = !m_inUucp && userListedInGroup("uucp", m_user);
    emit changed();
}

QString SystemStatus::manualCommand(const QString &action) const
{
    const QString helper = m_helper.isEmpty() ? QStringLiteral("qmodem-setup") : m_helper;
    return QStringLiteral("sudo %1 %2").arg(helper, action);
}

void SystemStatus::runHelper(const QString &action)
{
    static const QStringList allowed = { QStringLiteral("install-rule"), QStringLiteral("remove-rule"),
                                         QStringLiteral("enable-mm"), QStringLiteral("start-mm"),
                                         QStringLiteral("stop-mm"), QStringLiteral("add-uucp") };
    if (!allowed.contains(action)) return;
    if (m_helper.isEmpty() || !m_pkexec) {
        emit helperFinished(action, false,
                            QStringLiteral("Run in a terminal: %1").arg(manualCommand(action)));
        return;
    }
    m_busy = true;
    emit changed();
    Process::run(this, QStringLiteral("pkexec"), { m_helper, action }, [this, action](const ProcessResult &r) {
        m_busy = false;
        refresh();
        QString message = r.ok() ? QString::fromUtf8(r.out).trimmed() : r.errorText();
        if (r.exitCode == 126 || r.exitCode == 127)
            message = QStringLiteral("Authorization was cancelled or denied.");
        emit helperFinished(action, r.ok(), message);
    }, 120000);
}
