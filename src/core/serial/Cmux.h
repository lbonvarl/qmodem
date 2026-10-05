#pragma once

#include <QObject>
#include <QHash>
#include <QSet>
#include <QTimer>
#include <QVariantMap>
#include <functional>

class QSocketNotifier;

// GSM 07.10 basic mode, interoperable with Nordic's Zephyr modem_cmux.
// Independent implementation; references and protocol scope are in docs/NORDIC.md.
namespace CmuxWire {
struct Frame { int dlci; quint8 control; QByteArray data; };
quint8 fcs(const QByteArray &bytes);
QByteArray frame(int dlci, quint8 control, const QByteArray &data = {});
class Decoder {
public:
    QList<Frame> feed(const QByteArray &bytes);
    void reset() { buffer.clear(); errors = 0; }
    int errors = 0;
private:
    QByteArray buffer;
};
}

class Cmux : public QObject
{
    Q_OBJECT
public:
    enum State { Idle, Connecting, Connected, Closing, Failed };
    explicit Cmux(QObject *parent = nullptr);
    ~Cmux() override;
    void start(int atDlci, int channelCount, std::function<bool(const QByteArray &)> transmit);
    void receive(const QByteArray &bytes);
    bool writeAt(const QByteArray &bytes);
    void discardAt() { m_pending.remove(m_at); }
    void stop();
    void reset();
    State state() const { return m_state; }
    QVariantMap status() const;

signals:
    void atData(const QByteArray &data);
    void connected();
    void closed();
    void failed(const QString &reason);
    void changed();

private:
    bool send(int dlci, quint8 control, const QByteArray &bytes = {});
    bool queue(int dlci, const QByteArray &bytes);
    void drain(int dlci);
    void handle(const CmuxWire::Frame &frame);
    void control(const QByteArray &data);
    void openNext();
    void fail(const QString &reason);
    bool openPty();
    void closePty();
    void readPty();
    void updatePtyReader();
    void flushPty();
    void receiveFlow(bool paused);

    State m_state = Idle;
    int m_at = 1, m_count = 1, m_opening = 0, m_tries = 0;
    QTimer m_retry;
    CmuxWire::Decoder m_decoder;
    std::function<bool(const QByteArray &)> m_transmit;
    QSet<int> m_open, m_paused;
    QHash<int, QByteArray> m_pending;
    bool m_flow = true, m_rxPaused = false;
    int m_master = -1, m_slave = -1, m_ppp = -1; // -1: no PPP channel
    QString m_pty, m_error;
    QSocketNotifier *m_read = nullptr, *m_write = nullptr;
    QByteArray m_ptyPending;
    quint64 m_rxFrames = 0, m_txFrames = 0;
};
