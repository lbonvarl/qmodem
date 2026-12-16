#include "system/SystemStatus.h"

#include "system/Process.h"

#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

#ifndef Q_OS_WIN
#include <grp.h>
#include <pwd.h>
#include <unistd.h>

namespace {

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

} // namespace
#endif

SystemStatus::SystemStatus(QObject *parent)
    : QObject(parent)
{
#ifdef Q_OS_WIN
    m_user = qEnvironmentVariable("USERNAME");
#else
    if (const passwd *pw = getpwuid(getuid())) m_user = QString::fromLocal8Bit(pw->pw_name);
    m_helper = findHelper();
    m_pkexec = Process::exists(QStringLiteral("pkexec"));
#endif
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
    return QRegularExpression(QStringLiteral("^COM[1-9][0-9]*$"),
                              QRegularExpression::CaseInsensitiveOption).match(devicePath).hasMatch();
#else
    return ::access(QFile::encodeName(devicePath).constData(), R_OK | W_OK) == 0;
#endif
}

void SystemStatus::refresh()
{

#ifndef Q_OS_WIN
    m_inUucp = processInGroup("uucp");
    m_uucpPending = !m_inUucp && userListedInGroup("uucp", m_user);
#endif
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
