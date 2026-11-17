#pragma once

#include "esim/Ndxml.h"

#include <QObject>
#include <QStringList>
#include <QTimer>
#include <QVariantMap>

class QProcess;

// Outcome of one run of a Kigen SDK tool.
struct LpaResult
{
    QString program;    // the executable
    QStringList arguments; // redacted (LpaRunner::redactedArguments)
    QString command;    // from <request>
    QString sdkVersion; // from <request>
    bool started = false;
    bool ok = false;        // <response result="OK"> and exit code 0
    bool cancelled = false; // stopped on request
    bool timedOut = false;
    bool crashed = false;   // ended without its <exit> record
    int exitCode = -1;      // <exit code>, else the process exit status
    QString exitDescription; // OK, USAGE, TRANSPORT, APDU, NETWORK, TLS, RSP_PROTOCOL, CANCELLED…
    QString message;         // <response message>
    QList<Ndxml::Record> records; // everything, in order

    QList<Ndxml::Record> recordsOf(const QString &element) const;
    // One line for the UI: the response message, else the first error, else the exit.
    QString summary() const;
    QVariantMap toMap() const;
};

// Runs `lpa`/`ipa` against the APDU bridge with machine-readable output and
// relays its prompts. One run at a time.
class LpaRunner : public QObject
{
    Q_OBJECT

public:
    explicit LpaRunner(QObject *parent = nullptr);
    ~LpaRunner() override;

    // The tool ("lpa", "ipa") on PATH, else in the usual install directories (a
    // Finder-launched app has a minimal PATH); empty when it is not installed.
    // `extraDirs` replaces those fallback directories.
    // On Windows: PATH, the app's folder, then the folder KIGEN_SDK names.
    static QString locate(const QString &tool, const QStringList &extraDirs = {});
    // "lpa is not installed (package kigen-sdk)", or how to install it on Windows.
    static QString notInstalled(const QString &tool);
    // "0.7.0" from `<program> --version`; the whole banner in `banner`.
    static QString versionOf(const QString &program, QString *banner = nullptr);
    // Whether `<tool> <command>` takes --no-notifications: every lpa command,
    // and the ipa commands that can deliver notifications.
    static bool takesNoNotifications(const QString &tool, const QString &command);
    // `args` as they may be shown or logged: confirmation codes and activation
    // codes (any argument with a '$') replaced.
    static QStringList redactedArguments(const QStringList &args);

    void setProgram(const QString &program) { m_program = program; }
    QString program() const { return m_program; }
    // The run is cancelled after this long (0: never).
    void setTimeout(int ms) { m_timeoutMs = ms; }

    // Starts `<program> <args> --tcp=127.0.0.1:<port> --no-terminal-emulation`
    // with KDM_OUTPUT_FORMAT=xml.
    bool start(const QStringList &args, quint16 port, QString *error = nullptr);
    bool isRunning() const;
    qint64 processId() const;

    // A line for the tool's standard input (the answer to a prompt).
    void answer(const QString &line);
    // Declines a pending confirmation, otherwise terminates the tool.
    void cancel();

signals:
    void started(qint64 pid);
    void recordReceived(const Ndxml::Record &record);
    // id: confirm-download, confirm-delete, … or "confirmation-code" (text).
    void promptRequested(const QString &id, const QString &expects, const QString &text);
    void finished(const LpaResult &result);

private:
    void onOutput(bool fromStderr);
    void handle(const QList<Ndxml::Record> &records);
    void checkPendingPrompt();
    void onFinished();
    void terminate();

    QString m_program;
    int m_timeoutMs = 180000;
    QProcess *m_process = nullptr;
    Ndxml::Reader m_out { false };
    Ndxml::Reader m_err { true };
    LpaResult m_result;
    QString m_promptId; // the prompt waiting for an answer
    QTimer m_watchdog;
    QTimer m_promptTimer; // a text prompt has no newline: look at it once output pauses
};
