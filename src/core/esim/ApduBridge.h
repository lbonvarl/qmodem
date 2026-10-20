#pragma once

#include <QByteArray>
#include <QMap>
#include <QObject>
#include <QPointer>
#include <QString>

#include <functional>

class EuiccLink;
class QTcpServer;
class QTcpSocket;

// Serves the Kigen SDK's TCP eUICC transport (`lpa --tcp`, `simlink`) on
// 127.0.0.1 and carries the APDUs over the modem session, so the SDK tools
// run while qmodem keeps the AT port.
//
// Frames are a type byte, a 16-bit big-endian length and the payload:
//   'C' connect, 'W' warm reset  ->  'R' + ATR (a 1-byte placeholder: AT has no ATR)
//   'A' command APDU             ->  'R' + response (data + status word)
//
// The modem owns the basic channel and the SIM Toolkit, so the bridge only
// lends logical channels. MANAGE CHANNEL is answered locally with a virtual
// channel (1-3); the SELECT that follows opens a real one through EuiccLink;
// later APDUs move to it. A client closes only channels it opened, and all of
// them are closed when it goes. Failures the TCP protocol cannot express
// become status words: 6F00 (modem error), 6881 (channel not available),
// 6A82 (application not found), 6982 (blocked in read-only mode).
//
// A REFRESH after a profile switch makes the modem reset the card, which
// ends every logical channel; the protocol has no way to tell the client.
// When the modem refuses an APDU on a channel, the bridge opens the
// application again (retrying while the SIM restarts) and resends the APDU
// if it starts a new command, so the client carries on (`ipa poll` delivers
// the result of an enable to the eIM after the reset).
class ApduBridge : public QObject
{
    Q_OBJECT

public:
    // `link` must outlive the answers to the bridge's requests: one that comes
    // after the bridge is gone closes the channel it opened through the link.
    explicit ApduBridge(EuiccLink *link, QObject *parent = nullptr);
    ~ApduBridge() override;

    // Listens on 127.0.0.1; port 0 picks a free one.
    bool listen(quint16 port = 0, QString *error = nullptr);
    // Stops listening and drops the client, closing its channels.
    void stop(std::function<void()> done = {});
    bool isListening() const;
    quint16 port() const;

    // Read-only: only ES10 requests that read the eUICC go through.
    void setReadOnly(bool readOnly) { m_readOnly = readOnly; }
    bool readOnly() const { return m_readOnly; }
    // Accept only a connection owned by this process (0: any process of this user).
    void setExpectedPid(qint64 pid) { m_expectedPid = pid; }
    // Stop listening once a client has been accepted.
    void setSingleClient(bool single) { m_singleClient = single; }

    bool hasClient() const { return !m_client.isNull(); }
    // Real channels currently open for the client.
    int channelCount() const;

signals:
    void clientConnected();
    void clientDisconnected();
    void clientRejected(const QString &reason);
    // Every exchange as the client saw it, with what the bridge did ("blocked…", "AT error…").
    void exchanged(const QByteArray &command, const QByteArray &response, const QString &note);
    // An ES10 request began (first STORE DATA block), e.g. 0xBF2D.
    void es10Request(quint32 tag);
    // The card was reset under a channel: the application was opened again.
    void channelReopened(int virtualChannel, int realChannel);
    // Bytes of a Bound Profile Package sent so far, against its announced size.
    void bppProgress(qint64 sent, qint64 total);
    void blocked(const QString &reason);
    void linkFailed(const QString &error);

protected:
    // Why a connection is refused, empty to accept it (Linux /proc; tests stand in).
    virtual QString checkPeer(QTcpSocket *socket) const;

private:
    struct Channel
    {
        int real = 0;          // 0 while only reserved by MANAGE CHANNEL
        quint32 seriesTag = 0; // ES10 request of the STORE DATA series in progress
        QByteArray aid;        // the application selected, to open it again after a card reset
    };

    void onNewConnection();
    void onReadyRead();
    void onDisconnected();
    void processBuffer();
    void handleFrame(char type, const QByteArray &payload);
    void handleApdu(const QByteArray &apdu);
    void manageChannel(const QByteArray &apdu, quint8 p1, quint8 p2);
    void select(int virtualChannel, const QByteArray &apdu, const QByteArray &aid);
    void forward(int virtualChannel, const QByteArray &apdu, bool mayRecover = true);
    // Closes the lost channel and opens the application again, retrying while
    // the card restarts; `done(true)` once it is open.
    void reopen(int virtualChannel, std::function<void(bool)> done, int attempt = 0);
    // Answers the frame in progress and moves on to the next one.
    void reply(const QByteArray &payload, const QByteArray &command = {}, const QString &note = {});
    void replySw(quint16 sw, const QByteArray &command, const QString &note);
    // Closes every real channel of the client (resets, disconnect).
    void closeChannels(std::function<void()> done = {});
    bool trackStoreData(Channel &channel, const QByteArray &apdu, quint32 *series);

    EuiccLink *m_link;
    QTcpServer *m_server;
    QPointer<QTcpSocket> m_client;
    QByteArray m_buffer;
    bool m_busy = false;           // a frame is being answered
    quint64 m_generation = 0;      // bumps per client, so late answers are dropped
    QMap<int, Channel> m_channels; // virtual channel -> state
    bool m_readOnly = true;
    qint64 m_expectedPid = 0;
    bool m_singleClient = false;
    bool m_inBpp = false;
    qint64 m_bppSent = 0, m_bppTotal = 0;
};
