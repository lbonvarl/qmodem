#include "serial/Cmux.h"
#include "serial/Pty.h"

#include <QSocketNotifier>
#include <QVariantMap>
#include <cerrno>
#ifndef Q_OS_WIN
#include <unistd.h>
#endif

namespace {
constexpr int mtu = 127, limit = 128 * 1024;
constexpr quint8 flag = 0xf9, sabm = 0x2f, ua = 0x63, disc = 0x43, dm = 0x0f, uih = 0xef;
QByteArray msc(int dlci, bool pause = false)
{
    return QByteArray::fromHex("e305") + char((dlci << 2) | 3) + char(pause ? 0x8f : 0x8d);
}
}

quint8 CmuxWire::fcs(const QByteArray &bytes)
{
    quint8 crc = 0xff;
    for (quint8 byte : bytes) {
        crc ^= byte;
        for (int bit = 0; bit < 8; ++bit) crc = (crc >> 1) ^ ((crc & 1) ? 0xe0 : 0);
    }
    return 0xff - crc;
}

QByteArray CmuxWire::frame(int dlci, quint8 control, const QByteArray &data)
{
    if (dlci < 0 || dlci > 63 || data.size() > 4096) return {};
    QByteArray header(1, char((dlci << 2) | 3)); header.append(char(control));
    if (data.size() <= 127) header.append(char((data.size() << 1) | 1));
    else { header.append(char((data.size() & 127) << 1)); header.append(char(data.size() >> 7)); }
    const quint8 checksum = fcs((control & ~0x10) == uih ? header : header + data);
    return QByteArray(1, char(flag)) + header + data + char(checksum) + char(flag);
}

QList<CmuxWire::Frame> CmuxWire::Decoder::feed(const QByteArray &bytes)
{
    buffer.append(bytes);
    QList<Frame> out;
    while (true) {
        const qsizetype start = buffer.indexOf(char(flag));
        if (start < 0) { buffer.clear(); break; }
        if (start > 0) buffer.remove(0, start);
        if (buffer.size() < 6) break;
        if (quint8(buffer[1]) == flag) { buffer.remove(0, 1); continue; }
        int header = 4;
        int size = quint8(buffer[3]) >> 1;
        if (!(quint8(buffer[3]) & 1)) { header = 5; size |= quint8(buffer[4]) << 7; }
        if (!(quint8(buffer[1]) & 1) || size > 4096) { ++errors; buffer.remove(0, 1); continue; }
        const int total = header + size + 2;
        if (buffer.size() < total) break;
        const quint8 type = quint8(buffer[2]) & ~0x10;
        const QByteArray protectedBytes = buffer.mid(1, header - 1 + (type == uih ? 0 : size));
        if (quint8(buffer[total - 1]) != flag || fcs(protectedBytes) != quint8(buffer[total - 2])) {
            ++errors; buffer.remove(0, 1); continue;
        }
        out.append({quint8(buffer[1]) >> 2, quint8(buffer[2]), buffer.mid(header, size)});
        // Retain EOF: peers may share the delimiter with the next frame.
        buffer.remove(0, total - 1);
    }
    return out;
}

Cmux::Cmux(QObject *parent) : QObject(parent)
{
    m_retry.setInterval(500);
    connect(&m_retry, &QTimer::timeout, this, [this] {
        if (m_state != Connecting) return;
        if (++m_tries >= 4) { fail(QStringLiteral("CMUX channel %1 did not acknowledge opening").arg(m_opening)); return; }
        send(m_opening, sabm | 0x10);
    });
}

Cmux::~Cmux() { closePty(); }

void Cmux::start(int atDlci, int channelCount, std::function<bool(const QByteArray &)> transmit)
{
    reset();
    m_transmit = std::move(transmit);
    if (atDlci < 1 || atDlci > channelCount || channelCount > 63) { fail(QStringLiteral("Invalid CMUX channel layout")); return; }
    m_at = atDlci; m_count = channelCount;
#ifdef Q_OS_WIN
    // No PTY to hand the PPP channel to (docs/WINDOWS-PORT.md): it stays closed,
    // and the modem's SABM for it gets DM. AT and GNSS share the AT channel.
    m_ppp = -1;
#else
    m_ppp = channelCount >= 2 ? (atDlci == 1 ? 2 : 1) : -1;
#endif
    m_state = Connecting;
    m_opening = 0; m_tries = 0;
    m_retry.start();
    emit changed();
    send(0, sabm | 0x10);
}

bool Cmux::send(int dlci, quint8 type, const QByteArray &bytes)
{
    if (!m_transmit || !m_transmit(CmuxWire::frame(dlci, type, bytes))) {
        fail(QStringLiteral("CMUX serial write failed")); return false;
    }
    ++m_txFrames;
    return true;
}

void Cmux::receive(const QByteArray &bytes)
{
    const auto frames = m_decoder.feed(bytes);
    for (const auto &f : frames) {
        if (m_state == Idle) break;
        ++m_rxFrames; handle(f);
    }
    if (!frames.isEmpty()) emit changed();
}

void Cmux::openNext()
{
    if (m_state != Connecting) return; // a failed write ended the negotiation
    if (!m_open.contains(m_at)) m_opening = m_at;
    else if (m_ppp > 0 && !m_open.contains(m_ppp)) m_opening = m_ppp;
    else {
        m_retry.stop();
        if (m_ppp > 0 && !openPty()) { fail(QStringLiteral("Cannot create CMUX PPP serial port")); return; }
        m_state = Connected; emit changed(); emit connected(); return;
    }
    m_tries = 0; m_retry.start(); send(m_opening, sabm | 0x10);
}

void Cmux::handle(const CmuxWire::Frame &f)
{
    const quint8 type = f.control & ~0x10;
    if (type == ua && m_state == Connecting && f.dlci == m_opening) {
        m_open.insert(f.dlci);
        if (f.dlci) send(0, uih, msc(f.dlci));
        openNext();
    } else if (type == sabm) {
        if (f.dlci == 0 || f.dlci == m_at || (m_ppp > 0 && f.dlci == m_ppp)) {
            m_open.insert(f.dlci); send(f.dlci, ua | 0x10);
            if (f.dlci == m_ppp && m_state == Connected && m_master < 0) {
                if (!openPty()) { fail(QStringLiteral("Cannot reopen CMUX PPP serial port")); return; }
                send(0, uih, msc(m_ppp)); emit changed();
            }
        }
        else send(f.dlci, dm | 0x10);
    } else if (type == disc || type == dm) {
        if (type == disc) send(f.dlci, ua | 0x10);
        if (m_ppp > 0 && f.dlci == m_ppp && m_state == Connected) {
            m_open.remove(m_ppp); m_pending.remove(m_ppp); closePty(); m_rxPaused = false; emit changed();
        } else if (m_state != Closing) fail(QStringLiteral("CMUX channel %1 was closed by the modem").arg(f.dlci));
    } else if (type == uih) {
        if (!f.dlci) control(f.data);
        else if (m_open.contains(f.dlci)) {
            if (f.dlci == m_at) emit atData(f.data);
            else if (f.dlci == m_ppp) {
                if (m_ptyPending.size() + f.data.size() > limit) { fail(QStringLiteral("CMUX PPP receive buffer full")); return; }
                m_ptyPending.append(f.data); flushPty();
            }
        }
    }
}

void Cmux::control(const QByteArray &bytes)
{
    if (bytes.size() < 2 || !(quint8(bytes[0]) & 1) || !(quint8(bytes[1]) & 1)) return;
    const int length = quint8(bytes[1]) >> 1;
    if (length != bytes.size() - 2) return;
    const quint8 type = quint8(bytes[0]) & ~3;
    const bool command = quint8(bytes[0]) & 2;
    if (command) {
        QByteArray reply = bytes; reply[0] = char(quint8(reply[0]) & ~2);
        if (type == 0xe0 || type == 0xc0 || type == 0xa0 || type == 0x60 || type == 0x20 || type == 0x40)
            send(0, uih, reply); // MSC, CLD, FCON/FCOFF, TEST and PSC.
        else send(0, uih, QByteArray::fromHex("1103") + bytes[0]); // NSC
    }
    if (type == 0xc0) {
        if (m_state == Closing) { m_state = Idle; m_retry.stop(); closePty(); emit changed(); emit closed(); }
        else fail(QStringLiteral("The modem closed the CMUX link"));
    } else if (command && type == 0xe0 && length >= 2) {
        const int dlci = quint8(bytes[2]) >> 2;
        if (quint8(bytes[3]) & 2) m_paused.insert(dlci); else { m_paused.remove(dlci); drain(dlci); }
        updatePtyReader();
    } else if (command && (type == 0xa0 || type == 0x60)) {
        m_flow = type == 0xa0;
        if (m_flow) for (int dlci : m_open) drain(dlci);
        updatePtyReader();
    }
}

bool Cmux::queue(int dlci, const QByteArray &bytes)
{
    if (m_state != Connected || !m_open.contains(dlci)) return false;
    auto &pending = m_pending[dlci];
    if (pending.size() + bytes.size() > limit) { fail(QStringLiteral("CMUX transmit buffer full")); return false; }
    pending.append(bytes); drain(dlci); return m_state == Connected;
}

void Cmux::drain(int dlci)
{
    if (!m_flow || m_paused.contains(dlci)) return;
    auto &pending = m_pending[dlci];
    while (!pending.isEmpty() && m_state == Connected) {
        const auto part = pending.left(mtu); pending.remove(0, part.size());
        if (!send(dlci, uih, part)) return;
    }
}

bool Cmux::writeAt(const QByteArray &bytes) { return queue(m_at, bytes); }

void Cmux::stop()
{
    if (m_state == Idle) { emit closed(); return; }
    m_retry.stop(); m_state = Closing;
    send(0, uih, QByteArray::fromHex("c301"));
}

void Cmux::fail(const QString &reason)
{
    if (m_state == Failed) return;
    m_retry.stop(); m_state = Failed; m_error = reason; closePty(); emit changed(); emit failed(reason);
}

void Cmux::reset()
{
    m_retry.stop(); closePty(); m_decoder.reset(); m_open.clear(); m_pending.clear(); m_paused.clear();
    m_transmit = {}; m_flow = true; m_rxPaused = false; m_rxFrames = m_txFrames = 0;
    m_state = Idle; m_error.clear(); emit changed();
}

QVariantMap Cmux::status() const
{
    return {{"state", m_state == Connected ? "cmux" : m_state == Connecting ? "connecting" : m_state == Closing ? "closing" : m_state == Failed ? "failed" : "plain"},
            {"atChannel", m_at}, {"channels", m_count}, {"pppChannel", qMax(0, m_ppp)}, {"pppPort", m_pty},
            {"rxFrames", QVariant::fromValue(m_rxFrames)}, {"txFrames", QVariant::fromValue(m_txFrames)},
            {"frameErrors", m_decoder.errors}, {"error", m_error}};
}

// Stop reading the PPP client while the modem holds the channel, instead of
// buffering until the transmit limit tears down the whole link.
void Cmux::updatePtyReader()
{
    if (m_read) m_read->setEnabled(m_flow && !m_paused.contains(m_ppp));
}

void Cmux::receiveFlow(bool paused)
{
    if (m_rxPaused == paused) return;
    m_rxPaused = paused; send(0, uih, msc(m_ppp, paused));
}

#ifdef Q_OS_WIN

// No PTY on Windows (docs/WINDOWS-PORT.md: the PPP port over CMUX is left out):
// start() opens no PPP channel there, so none of these is reached.
bool Cmux::openPty() { return false; }
void Cmux::closePty() { m_pty.clear(); m_ptyPending.clear(); }
void Cmux::readPty() {}
void Cmux::flushPty() {}

#else

bool Cmux::openPty()
{
    if (!openRawPty(m_master, m_slave, m_pty)) return false;
    m_read = new QSocketNotifier(m_master, QSocketNotifier::Read, this);
    m_write = new QSocketNotifier(m_master, QSocketNotifier::Write, this); m_write->setEnabled(false);
    connect(m_read, &QSocketNotifier::activated, this, &Cmux::readPty);
    connect(m_write, &QSocketNotifier::activated, this, &Cmux::flushPty);
    flushPty();
    return true;
}

void Cmux::closePty()
{
    for (auto *n : {m_read, m_write}) if (n) { n->setEnabled(false); n->deleteLater(); }
    m_read = m_write = nullptr;
    if (m_master >= 0) ::close(m_master);
    if (m_slave >= 0) ::close(m_slave);
    m_master = m_slave = -1; m_pty.clear(); m_ptyPending.clear();
}

void Cmux::readPty()
{
    if (!m_flow || m_paused.contains(m_ppp)) { updatePtyReader(); return; }
    char data[4096];
    while (m_master >= 0) {
        const ssize_t n = ::read(m_master, data, sizeof data);
        if (n > 0) { if (!queue(m_ppp, QByteArray(data, n))) return; }
        else if (n < 0 && errno == EINTR) continue;
        else if (n < 0 && errno != EAGAIN) fail(QStringLiteral("CMUX PPP serial read failed"));
        else return;
    }
}

void Cmux::flushPty()
{
    if (m_master < 0) return;
    while (!m_ptyPending.isEmpty()) {
        const ssize_t n = ::write(m_master, m_ptyPending.constData(), m_ptyPending.size());
        if (n > 0) m_ptyPending.remove(0, n);
        else if (n < 0 && errno == EINTR) continue;
        else if (n < 0 && errno != EAGAIN) { fail(QStringLiteral("CMUX PPP serial write failed")); return; }
        else break;
    }
    m_write->setEnabled(!m_ptyPending.isEmpty());
    if (m_ptyPending.size() >= 32768) receiveFlow(true);
    else if (m_ptyPending.size() < 16384) receiveFlow(false);
}

#endif // Q_OS_WIN
