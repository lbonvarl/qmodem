#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <QVariantMap>

#include <deque>
#include <functional>
#include <memory>

class SerialPort;
class Cmux;

struct AtResult
{
    enum class Status { Ok, Error, CmeError, CmsError, Timeout, NoCarrier, Connect, Aborted, PortClosed };

    QString command;
    Status status = Status::Aborted;
    int errorCode = -1;
    QString errorText;   // decoded or verbatim error text
    QStringList lines;   // intermediate response lines (no echo, no final code)
    QStringList urcLines; // URC lines collected for URC-completed commands
    qint64 elapsedMs = 0;
    QString tag;

    bool ok() const { return status == Status::Ok || status == Status::Connect; }
    QString statusText() const;
    QString finalLine() const; // "OK", "+CME ERROR: 3", "TIMEOUT", ...
};

struct AtRequest
{
    enum Priority { Interactive = 0, Action = 1, Poll = 2 };

    QString command;
    int timeoutMs = 3000;
    Priority priority = Poll;
    QString tag; // e.g. "terminal", "poll:radio"
    bool sensitive = false; // PINs: masked in lineSent and in the result

    // Commands such as AT+QPING answer OK first and deliver their results as
    // URCs. When set, the command completes once `urcDone` returns true for
    // the URC lines (with prefix `urcPrefix`) collected after the final code.
    QString urcPrefix;
    std::function<bool(const QStringList &)> urcDone;

    std::function<void(const AtResult &)> callback;
};

// Serialises AT commands on one port: a single command in flight, priority
// queue, per-command timeout followed by a line resync, and URC routing.
class AtEngine : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool open READ isOpen NOTIFY openChanged)
    Q_PROPERTY(QString portPath READ portPath NOTIFY openChanged)
    Q_PROPERTY(int queueLength READ queueLength NOTIFY queueLengthChanged)
    // Port activity for the UI indicator: 0 idle, 1 sending (command
    // written, awaiting the answer), 2 receiving (bytes arriving).
    Q_PROPERTY(int activity READ activity NOTIFY activityChanged)

public:
    enum Activity { Idle = 0, Sending = 1, Receiving = 2 };
    Q_ENUM(Activity)

    explicit AtEngine(QObject *parent = nullptr);
    ~AtEngine() override;

    bool open(const QString &path, bool exclusive, QString *error = nullptr);
    void close();
    bool isOpen() const;
    QString portPath() const;
    // Negotiates CMUX after the modem's plain-AT enable command. attachCmux
    // recovers a link left multiplexed after a host process exited unexpectedly.
    void startCmux(const QString &command, int atDlci, int channels,
                   std::function<void(bool, const QString &)> done = {});
    void attachCmux(int atDlci, int channels, std::function<void(bool, const QString &)> done = {});
    QVariantMap transport() const;

    // Enqueue a command. Returns an id usable with cancel().
    quint64 send(AtRequest request);
    quint64 send(const QString &command, AtRequest::Priority priority,
                 std::function<void(const AtResult &)> callback, int timeoutMs = 3000,
                 const QString &tag = {});
    void cancelTag(const QString &tag);
    int queueLength() const { return int(m_queue.size()) + (m_current ? 1 : 0); }
    bool hasPendingTag(const QString &tag) const;
    int activity() const { return m_activity; }

    // Prefixes treated as unsolicited when they do not belong to the
    // command currently in flight.
    static const QSet<QString> &urcPrefixes();
    static bool looksLikeUrc(const QString &line, const QString &currentPrefix);
    // Replaces assignment arguments with **** ("AT+CPIN=\"1234\"" -> "AT+CPIN=\"****\"").
    static QString maskSecrets(const QString &command);

signals:
    void openChanged();
    void queueLengthChanged();
    void activityChanged();
    void urc(const QString &line);
    void nmeaSentence(const QString &line); // in-band NMEA, never part of an AT answer
    void lineSent(const QString &command, const QString &tag);
    void lineReceived(const QString &line);
    void commandFinished(const AtResult &result);
    void portLost(const QString &reason);
    void transportChanged();

private:
    struct Pending
    {
        quint64 id = 0;
        AtRequest request;
        AtResult result;
        QString responsePrefix;
        bool awaitingUrc = false;
        bool resync = false; // internal "AT" after a timeout
    };

    // fromPort: raw serial bytes (may switch transport mid-read), not text
    // already decoded from the CMUX AT channel.
    void onData(const QByteArray &data, bool fromPort = false);
    void handleLine(const QString &line);
    void startNext();
    void finish(AtResult::Status status);
    void onTimeout();
    void failAll(AtResult::Status status);
    void setActivity(int activity);
    void beginCmux(int atDlci, int channels, std::function<void(bool, const QString &)> done, bool recover);
    void stopCmux();

    SerialPort *m_port = nullptr;
    Cmux *m_cmux = nullptr;
    bool m_closing = false, m_cmuxStarting = false, m_destroying = false;
    bool m_cmuxRecover = false;
    quint64 m_session = 0; // bumped by open() and close(): deferred CMUX handlers check it
    int m_cmuxAt = 1, m_cmuxChannels = 2;
    QString m_transportError;
    std::function<void(bool, const QString &)> m_cmuxDone;
    QByteArray m_buffer;
    std::deque<Pending> m_queue;
    std::unique_ptr<Pending> m_current;
    QTimer m_timeout;
    QTimer m_gap;
    QTimer m_receiveHold; // keeps "receiving" visible briefly after the last byte
    int m_activity = Idle;
    QElapsedTimer m_elapsed;
    quint64 m_nextId = 1;
    bool m_needResync = false;
};
