#include "esim/LpaRunner.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>

QList<Ndxml::Record> LpaResult::recordsOf(const QString &element) const
{
    QList<Ndxml::Record> out;
    for (const Ndxml::Record &r : records)
        if (r.element == element) out << r;
    return out;
}

QString LpaResult::summary() const
{
    if (!started) return message.isEmpty() ? QObject::tr("The tool did not start") : message;
    if (timedOut) return QObject::tr("Timed out");
    if (cancelled) return QObject::tr("Cancelled");
    if (!message.isEmpty()) return message;
    for (const Ndxml::Record &r : records) {
        if (r.element != QLatin1String("error")) continue;
        QStringList parts;
        if (!r.attribute(QStringLiteral("stage")).isEmpty()) parts << r.attribute(QStringLiteral("stage"));
        if (!r.attribute(QStringLiteral("strerrHigh")).isEmpty()) parts << r.attribute(QStringLiteral("strerrHigh"));
        if (!r.attribute(QStringLiteral("strerrLow")).isEmpty()) parts << r.attribute(QStringLiteral("strerrLow"));
        if (!parts.isEmpty()) return parts.join(QStringLiteral(": "));
    }
    if (crashed) return QObject::tr("The tool ended unexpectedly (status %1)").arg(exitCode);
    return ok ? QObject::tr("OK") : exitDescription;
}

QVariantMap LpaResult::toMap() const
{
    QVariantList recs;
    for (const Ndxml::Record &r : records) recs << r.toMap();
    QVariantMap m{ { QStringLiteral("program"), program },
                   { QStringLiteral("arguments"), arguments },
                   { QStringLiteral("command"), command },
                   { QStringLiteral("sdkVersion"), sdkVersion },
                   { QStringLiteral("ok"), ok },
                   { QStringLiteral("exitCode"), exitCode },
                   { QStringLiteral("exitDescription"), exitDescription },
                   { QStringLiteral("message"), message },
                   { QStringLiteral("summary"), summary() },
                   { QStringLiteral("records"), recs } };
    if (cancelled) m.insert(QStringLiteral("cancelled"), true);
    if (timedOut) m.insert(QStringLiteral("timedOut"), true);
    if (crashed) m.insert(QStringLiteral("crashed"), true);
    return m;
}

LpaRunner::LpaRunner(QObject *parent)
    : QObject(parent)
{
    m_watchdog.setSingleShot(true);
    connect(&m_watchdog, &QTimer::timeout, this, [this] {
        m_result.timedOut = true;
        terminate();
    });
    m_promptTimer.setSingleShot(true);
    m_promptTimer.setInterval(150);
    connect(&m_promptTimer, &QTimer::timeout, this, &LpaRunner::checkPendingPrompt);
}

LpaRunner::~LpaRunner()
{
    if (m_process) {
        m_process->disconnect(this);
        m_process->kill();
        m_process->waitForFinished(1000);
    }
}

QString LpaRunner::locate(const QString &tool, const QStringList &extraDirs)
{
    const QString onPath = QStandardPaths::findExecutable(tool);
    if (!onPath.isEmpty()) return onPath;
    // An app started from Finder or the Dock gets launchd's minimal PATH
    // (/usr/bin:/bin:...), without /usr/local/bin or Homebrew's directory.
    QStringList dirs = extraDirs;
    if (dirs.isEmpty()) {
#ifdef Q_OS_WIN
        // The Windows SDK is a ZIP unpacked anywhere: next to qmodem, or the folder
        // KIGEN_SDK names. findExecutable adds .exe.
        dirs = { QCoreApplication::applicationDirPath() };
        const QString sdk = qEnvironmentVariable("KIGEN_SDK");
        if (!sdk.isEmpty()) dirs << sdk;
#else
        dirs = { QStringLiteral("/usr/local/bin"), QStringLiteral("/opt/homebrew/bin"),
                 QStringLiteral("/opt/kigen-sdk/bin"), QDir::homePath() + QStringLiteral("/.local/bin"),
                 QCoreApplication::applicationDirPath() };
#endif
    }
    return QStandardPaths::findExecutable(tool, dirs);
}

QString LpaRunner::notInstalled(const QString &tool)
{
#ifdef Q_OS_WIN
    return tr("%1.exe was not found: unpack the Kigen SDK for Windows and put its folder on PATH or in KIGEN_SDK").arg(tool);
#else
    return tr("%1 is not installed (package kigen-sdk)").arg(tool);
#endif
}

QString LpaRunner::versionOf(const QString &program, QString *banner)
{
    if (program.isEmpty()) return {};
    QProcess p;
    p.start(program, { QStringLiteral("--version") });
    if (!p.waitForFinished(5000)) {
        p.kill();
        return {};
    }
    const QString out = QString::fromUtf8(p.readAllStandardOutput() + p.readAllStandardError()).trimmed();
    if (banner) *banner = out;
    static const QRegularExpression re(QStringLiteral("version\\s+(\\d+\\.\\d+(?:\\.\\d+)?)"));
    return re.match(out).captured(1);
}

bool LpaRunner::takesNoNotifications(const QString &tool, const QString &command)
{
#ifdef Q_OS_WIN
    if (QFileInfo(tool).completeBaseName().compare(QLatin1String("ipa"), Qt::CaseInsensitive) != 0) return true; // ipa.exe
#else
    if (QFileInfo(tool).fileName() != QLatin1String("ipa")) return true;
#endif
    static const QStringList commands = { QStringLiteral("listProfiles"), QStringLiteral("getEid"), QStringLiteral("poll"),
                                          QStringLiteral("emergency"), QStringLiteral("fallback"),
                                          QStringLiteral("rollback"), QStringLiteral("reset") };
    return commands.contains(command);
}

QStringList LpaRunner::redactedArguments(const QStringList &args)
{
    QStringList shown;
    for (qsizetype i = 0; i < args.size(); ++i) {
        const QString &arg = args.at(i);
        if (arg == QLatin1String("--confirmation-code")) {
            shown << arg;
            if (++i < args.size()) shown << QStringLiteral("…");
        } else if (arg.startsWith(QLatin1String("--confirmation-code"))) {
            shown << QStringLiteral("--confirmation-code=…");
        } else if (arg.contains(u'$')) {
            shown << tr("<activation code>");
        } else {
            shown << arg;
        }
    }
    return shown;
}

bool LpaRunner::start(const QStringList &args, quint16 port, QString *error)
{
    if (isRunning()) {
        if (error) *error = tr("Another operation is running");
        return false;
    }
    if (m_program.isEmpty()) {
        if (error) *error = notInstalled(QStringLiteral("lpa"));
        return false;
    }
    delete m_process;
    m_process = new QProcess(this);
    m_out = Ndxml::Reader(false);
    m_err = Ndxml::Reader(true);
    m_promptId.clear();
    m_result = LpaResult();
    m_result.program = m_program;
    const QStringList transport = { QStringLiteral("--tcp=127.0.0.1:%1").arg(port), QStringLiteral("--no-terminal-emulation") };
    // The codes go to the tool only, not into the result.
    m_result.arguments = redactedArguments(args) + transport;

    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("KDM_OUTPUT_FORMAT"), QStringLiteral("xml"));
    env.remove(QStringLiteral("KIGEN_APDU_TRACE")); // the bridge traces APDUs itself
    m_process->setProcessEnvironment(env);
    connect(m_process, &QProcess::readyReadStandardOutput, this, [this] { onOutput(false); });
    connect(m_process, &QProcess::readyReadStandardError, this, [this] { onOutput(true); });
    connect(m_process, &QProcess::finished, this, &LpaRunner::onFinished);

    m_process->start(m_program, args + transport);
    if (!m_process->waitForStarted(5000)) {
        if (error) *error = tr("Cannot run %1: %2").arg(m_program, m_process->errorString());
        m_process->disconnect(this);
        m_process->deleteLater();
        m_process = nullptr;
        return false;
    }
    m_result.started = true;
    if (m_timeoutMs > 0) m_watchdog.start(m_timeoutMs);
    emit started(m_process->processId());
    return true;
}

bool LpaRunner::isRunning() const
{
    return m_process && m_process->state() != QProcess::NotRunning;
}

qint64 LpaRunner::processId() const
{
    return m_process ? m_process->processId() : 0;
}

void LpaRunner::answer(const QString &line)
{
    if (!isRunning()) return;
    m_promptId.clear();
    m_process->write((line + u'\n').toUtf8());
}

void LpaRunner::cancel()
{
    if (!isRunning()) return;
    m_result.cancelled = true;
    // Declining the download is the clean way out: the SDK cancels the session.
    if (m_promptId.startsWith(QLatin1String("confirm-"))) {
        answer(QStringLiteral("n"));
        return;
    }
    terminate();
}

void LpaRunner::terminate()
{
    if (!isRunning()) return;
    m_process->terminate();
    QTimer::singleShot(3000, m_process, [p = m_process] {
        if (p->state() != QProcess::NotRunning) p->kill();
    });
}

void LpaRunner::onOutput(bool fromStderr)
{
    if (!m_process) return;
    Ndxml::Reader &reader = fromStderr ? m_err : m_out;
    handle(reader.feed(fromStderr ? m_process->readAllStandardError() : m_process->readAllStandardOutput()));
    if (!reader.pendingText().isEmpty()) m_promptTimer.start();
}

void LpaRunner::handle(const QList<Ndxml::Record> &records)
{
    for (const Ndxml::Record &r : records) {
        m_result.records << r;
        if (r.element == QLatin1String("request")) {
            m_result.command = r.attribute(QStringLiteral("command"));
            m_result.sdkVersion = r.attribute(QStringLiteral("sdkVersion"));
        } else if (r.element == QLatin1String("response")) {
            m_result.ok = r.attribute(QStringLiteral("result")) == QLatin1String("OK");
            m_result.message = r.attribute(QStringLiteral("message"));
        } else if (r.element == QLatin1String("exit")) {
            m_result.exitCode = r.attribute(QStringLiteral("code")).toInt();
            m_result.exitDescription = r.attribute(QStringLiteral("description"));
        } else if (r.element == QLatin1String("prompt")) {
            m_promptId = r.attribute(QStringLiteral("id"));
            emit promptRequested(m_promptId, r.attribute(QStringLiteral("expects")), r.attribute(QStringLiteral("text")));
        }
        emit recordReceived(r);
    }
}

// `lpa download` asks for a confirmation code in plain text, without a
// newline, even in XML mode.
void LpaRunner::checkPendingPrompt()
{
    for (Ndxml::Reader *reader : { &m_out, &m_err }) {
        const QString text = reader->pendingText().trimmed();
        if (!text.contains(QLatin1String("confirmation code"), Qt::CaseInsensitive) || !text.endsWith(u':')) continue;
        reader->dropPendingText();
        Ndxml::Record r;
        r.element = QStringLiteral("prompt");
        r.attributes = { { QStringLiteral("id"), QStringLiteral("confirmation-code") },
                         { QStringLiteral("expects"), QStringLiteral("text") },
                         { QStringLiteral("text"), text } };
        handle({ r });
    }
}

void LpaRunner::onFinished()
{
    if (!m_process) return;
    m_watchdog.stop();
    m_promptTimer.stop();
    handle(m_out.feed(m_process->readAllStandardOutput()) + m_out.finish());
    handle(m_err.feed(m_process->readAllStandardError()) + m_err.finish());
    if (m_result.recordsOf(QStringLiteral("exit")).isEmpty()) {
        m_result.crashed = m_result.started;
        m_result.exitCode = m_process->exitStatus() == QProcess::NormalExit ? m_process->exitCode() : -1;
        m_result.ok = false;
        if (!m_result.started) m_result.message = m_process->errorString();
    } else if (m_result.exitCode != 0) {
        m_result.ok = false;
    }
    m_process->disconnect(this);
    m_process->deleteLater();
    m_process = nullptr;
    m_promptId.clear();
    emit finished(m_result);
}
