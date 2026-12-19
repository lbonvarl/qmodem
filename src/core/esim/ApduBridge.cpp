#include "esim/ApduBridge.h"

#include "uicc/Euicc.h"
#include "uicc/EuiccLink.h"

#include <QDir>
#include <QFile>
#include <QHostAddress>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>

#include <memory>

#ifdef Q_OS_WIN
#include <vector>

#include <winsock2.h>
#include <windows.h>
#include <iphlpapi.h>
#elif defined(Q_OS_LINUX)
#include <unistd.h>
#endif

namespace {

// A short APDU is at most 261 bytes; anything far larger is not this protocol.
constexpr int kMaxPayload = 4096;
// After a REFRESH the EC25 has the SIM back in about 8 s.
constexpr int kReopenAttempts = 25;
constexpr int kReopenIntervalMs = 1000;

// A command the card can take again from the start after a reset: the first
// block of an ES10 request (STORE DATA, P2 counts blocks from 0), SELECT or
// GET DATA. Not GET RESPONSE: the answer it fetches went with the reset.
bool startsCommand(const QByteArray &apdu)
{
    const Euicc::Apdu a = Euicc::parseApdu(apdu);
    if (!a.valid) return false;
    if (a.ins == 0xE2) return a.p2 == 0;
    return a.ins == 0xA4 || a.ins == 0xCA || a.ins == 0xCB;
}

QByteArray swBytes(quint16 sw)
{
    return QByteArray(1, char(sw >> 8)) + QByteArray(1, char(sw & 0xff));
}

// AT gives no access to the ATR; the SDK's own AT transport sends one byte too.
QByteArray placeholderAtr()
{
    return QByteArray(1, '\0');
}

#ifdef Q_OS_WIN
// The process at the client end of a loopback TCP connection, from the TCP table
// (the bridge listens on 127.0.0.1 only). 0 when it is not listed.
DWORD tcpClientProcess(quint16 clientPort, quint16 serverPort)
{
    std::vector<char> buffer;
    ULONG size = 16384;
    DWORD rc = ERROR_INSUFFICIENT_BUFFER;
    for (int attempt = 0; attempt < 4 && rc == ERROR_INSUFFICIENT_BUFFER; ++attempt) {
        buffer.resize(size);
        rc = GetExtendedTcpTable(buffer.data(), &size, FALSE, AF_INET, TCP_TABLE_OWNER_PID_CONNECTIONS, 0);
    }
    if (rc != NO_ERROR) return 0;
    // Ports are in network byte order in the low 16 bits.
    const auto port = [](DWORD p) { return quint16(((p & 0xff) << 8) | ((p >> 8) & 0xff)); };
    const auto *table = reinterpret_cast<const MIB_TCPTABLE_OWNER_PID *>(buffer.data());
    for (DWORD i = 0; i < table->dwNumEntries; ++i) {
        const MIB_TCPROW_OWNER_PID &row = table->table[i];
        if (port(row.dwLocalPort) == clientPort && port(row.dwRemotePort) == serverPort) return row.dwOwningPid;
    }
    return 0;
}

// The user a process runs as, as the SID of its token.
std::vector<char> processUser(HANDLE process)
{
    std::vector<char> user;
    HANDLE token = nullptr;
    if (!OpenProcessToken(process, TOKEN_QUERY, &token)) return user;
    DWORD size = 0;
    GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    user.resize(size);
    if (!size || !GetTokenInformation(token, TokenUser, user.data(), size, &size)) user.clear();
    CloseHandle(token);
    return user;
}

// Whether the process runs as this user. A process we may not even query (another
// user's, or an elevated one) is not.
bool sameUser(DWORD pid)
{
    const HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!process) return false;
    const std::vector<char> theirs = processUser(process);
    CloseHandle(process);
    const std::vector<char> mine = processUser(GetCurrentProcess());
    if (theirs.empty() || mine.empty()) return false;
    return EqualSid(reinterpret_cast<const TOKEN_USER *>(theirs.data())->User.Sid,
                    reinterpret_cast<const TOKEN_USER *>(mine.data())->User.Sid);
}
#elif defined(Q_OS_LINUX)
QString readLink(const QString &path)
{
    char buf[256];
    const ssize_t n = ::readlink(QFile::encodeName(path).constData(), buf, sizeof(buf) - 1);
    return n > 0 ? QString::fromLatin1(buf, int(n)) : QString();
}
#endif

} // namespace

ApduBridge::ApduBridge(EuiccLink *link, QObject *parent)
    : QObject(parent)
    , m_link(link)
    , m_server(new QTcpServer(this))
{
    connect(m_server, &QTcpServer::newConnection, this, &ApduBridge::onNewConnection);
}

ApduBridge::~ApduBridge()
{
    if (m_client) m_client->disconnect(this);
    m_generation++;
    // Channels still open are closed by the modem session's channel tracking
    // on shutdown; the link may already be gone here. Link answers that come
    // later find the bridge gone (QPointer) and close a channel opened for it
    // through the link, which outlives them: its callbacks run from the modem
    // session's AT queue, which drops them when the session is destroyed.
}

bool ApduBridge::listen(quint16 port, QString *error)
{
    if (m_server->isListening()) return true;
    if (!m_server->listen(QHostAddress::LocalHost, port)) {
        if (error) *error = m_server->errorString();
        return false;
    }
    return true;
}

bool ApduBridge::isListening() const
{
    return m_server->isListening();
}

quint16 ApduBridge::port() const
{
    return m_server->serverPort();
}

int ApduBridge::channelCount() const
{
    int n = 0;
    for (const Channel &c : m_channels)
        if (c.real > 0) ++n;
    return n;
}

void ApduBridge::stop(std::function<void()> done)
{
    m_server->close();
    if (!m_client) {
        if (done) done();
        return;
    }
    QTcpSocket *client = m_client;
    client->disconnect(this);
    client->abort();
    client->deleteLater();
    m_client = nullptr;
    m_generation++;
    m_buffer.clear();
    m_busy = false;
    closeChannels(std::move(done));
    emit clientDisconnected();
}

void ApduBridge::onNewConnection()
{
    while (QTcpSocket *socket = m_server->nextPendingConnection()) {
        QString reason = m_client ? tr("another client is connected") : checkPeer(socket);
        if (!reason.isEmpty()) {
            emit clientRejected(reason);
            socket->abort();
            socket->deleteLater();
            continue;
        }
        m_client = socket;
        m_generation++;
        m_buffer.clear();
        m_busy = false;
        m_inBpp = false;
        connect(socket, &QTcpSocket::readyRead, this, &ApduBridge::onReadyRead);
        connect(socket, &QTcpSocket::disconnected, this, &ApduBridge::onDisconnected);
        if (m_singleClient) m_server->close();
        emit clientConnected();
    }
}

void ApduBridge::onDisconnected()
{
    QTcpSocket *client = m_client;
    if (!client) return;
    client->disconnect(this);
    client->deleteLater();
    m_client = nullptr;
    m_generation++;
    m_buffer.clear();
    m_busy = false;
    closeChannels();
    emit clientDisconnected();
}

void ApduBridge::onReadyRead()
{
    if (!m_client) return;
    m_buffer += m_client->readAll();
    processBuffer();
}

void ApduBridge::processBuffer()
{
    while (!m_busy && m_client && m_buffer.size() >= 3) {
        const int len = (quint8(m_buffer.at(1)) << 8) | quint8(m_buffer.at(2));
        if (len > kMaxPayload) {
            emit clientRejected(tr("frame of %1 bytes").arg(len));
            m_client->abort();
            return;
        }
        if (m_buffer.size() < 3 + len) return;
        const char type = m_buffer.at(0);
        const QByteArray payload = m_buffer.mid(3, len);
        m_buffer.remove(0, 3 + len);
        m_busy = true;
        handleFrame(type, payload);
    }
}

void ApduBridge::handleFrame(char type, const QByteArray &payload)
{
    switch (type) {
    case 'C':
    case 'W': {
        // A (re)connect or reset ends every channel of the client, as on a card.
        const quint64 gen = m_generation;
        closeChannels([this, self = QPointer<ApduBridge>(this), gen, type] {
            if (!self || gen != m_generation) return;
            reply(placeholderAtr(), {}, type == 'C' ? tr("connect") : tr("warm reset"));
        });
        return;
    }
    case 'A':
        handleApdu(payload);
        return;
    default:
        emit clientRejected(tr("unknown frame type 0x%1").arg(quint8(type), 2, 16, QLatin1Char('0')));
        m_client->abort();
        return;
    }
}

void ApduBridge::handleApdu(const QByteArray &apdu)
{
    const Euicc::Apdu a = Euicc::parseApdu(apdu);
    if (!a.valid) {
        replySw(0x6700, apdu, tr("malformed APDU"));
        return;
    }
    const int vch = Euicc::claChannel(a.cla);
    if (a.ins == 0x70) {
        // MANAGE CHANNEL: open on the basic channel, close with P2 or on the channel itself.
        manageChannel(apdu, a.p1, a.p2 ? a.p2 : quint8(vch));
        return;
    }
    if (vch == 0) {
        replySw(0x6881, apdu, tr("blocked: the basic channel belongs to the modem"));
        return;
    }
    auto it = m_channels.find(vch);
    if (it == m_channels.end()) {
        replySw(0x6881, apdu, tr("channel %1 is not open").arg(vch));
        return;
    }
    if (it->real == 0) {
        if (a.ins == 0xA4 && a.p1 == 0x04 && !a.data.isEmpty()) {
            select(vch, apdu, a.data);
            return;
        }
        replySw(0x6985, apdu, tr("no application selected on channel %1").arg(vch));
        return;
    }

    bool allowed = !m_readOnly;
    quint32 series = 0;
    if (a.ins == 0xE2) {
        allowed = trackStoreData(it.value(), apdu, &series) || allowed;
    } else if (a.ins == 0xA4 || a.ins == 0xC0 || a.ins == 0xCA || a.ins == 0xCB) {
        allowed = true; // SELECT, GET RESPONSE, GET DATA
    }
    if (!allowed) {
        const QString what = a.ins != 0xE2 ? QStringLiteral("INS %1").arg(a.ins, 2, 16, QLatin1Char('0')).toUpper()
                             : series ? Euicc::es10Name(series)
                                      : tr("STORE DATA block %1 without its first block").arg(a.p2);
        const QString reason = tr("blocked in read-only mode: %1").arg(what);
        emit blocked(reason);
        replySw(0x6982, apdu, reason);
        return;
    }
    forward(vch, apdu);
}

// Follows ES10 requests across STORE DATA blocks (P2 counts blocks from 0,
// P1 b8 marks the last one) and the segments of a Bound Profile Package.
// True when the request only reads the eUICC; `series` is its tag, 0 for a
// later block with no request begun.
bool ApduBridge::trackStoreData(Channel &channel, const QByteArray &apdu, quint32 *series)
{
    const Euicc::Apdu a = Euicc::parseApdu(apdu);
    if (a.p2 == 0) {
        channel.seriesTag = Euicc::es10Tag(a.data);
        if (channel.seriesTag == 0xBF36) {
            int header = 0;
            qint64 value = 0;
            Euicc::tlvHeader(a.data, nullptr, &header, &value);
            m_inBpp = true;
            m_bppSent = 0;
            m_bppTotal = header + value;
            emit es10Request(channel.seriesTag);
        } else if ((channel.seriesTag >> 8) == 0xBF) {
            m_inBpp = false;
            emit es10Request(channel.seriesTag);
        }
        // Otherwise a later segment of the package (A0, A1, 88, A2, A3, 86…).
    }
    if (m_inBpp) {
        m_bppSent += a.data.size();
        emit bppProgress(m_bppSent, m_bppTotal);
    }
    *series = channel.seriesTag;
    // The last block ends the request: a block after it starts nothing.
    if (a.p1 & 0x80) channel.seriesTag = 0;
    return Euicc::es10IsRead(*series);
}

void ApduBridge::manageChannel(const QByteArray &apdu, quint8 p1, quint8 p2)
{
    if (p1 == 0x00) {
        int vch = 0;
        if (p2 == 0) {
            for (int c = 1; c <= 3 && !vch; ++c)
                if (!m_channels.contains(c)) vch = c;
        } else if (p2 <= 3 && !m_channels.contains(p2)) {
            vch = p2;
        }
        if (!vch) {
            replySw(0x6A81, apdu, tr("no free logical channel"));
            return;
        }
        m_channels.insert(vch, Channel());
        if (p2 == 0)
            reply(QByteArray(1, char(vch)) + swBytes(0x9000), apdu, tr("reserved channel %1").arg(vch));
        else
            replySw(0x9000, apdu, tr("reserved channel %1").arg(vch));
        return;
    }
    if (p1 == 0x80) {
        auto it = m_channels.find(p2);
        if (it == m_channels.end()) {
            // The SDK closes channel 1 on every connect; never touch a channel we did not open.
            replySw(0x9000, apdu, tr("channel %1 was not opened here: left alone").arg(p2));
            return;
        }
        const int real = it->real;
        m_channels.erase(it);
        if (real <= 0) {
            replySw(0x9000, apdu, tr("released channel %1").arg(p2));
            return;
        }
        const quint64 gen = m_generation;
        m_link->closeLogicalChannel(real, [this, self = QPointer<ApduBridge>(this), gen, apdu, real] {
            if (!self || gen != m_generation) return;
            replySw(0x9000, apdu, tr("closed channel %1").arg(real));
        });
        return;
    }
    replySw(0x6A86, apdu, tr("unsupported MANAGE CHANNEL"));
}

void ApduBridge::select(int virtualChannel, const QByteArray &apdu, const QByteArray &aid)
{
    const quint64 gen = m_generation;
    m_link->openLogicalChannel(aid, [this, self = QPointer<ApduBridge>(this), link = m_link, gen, virtualChannel, apdu,
                                     aid](int ch, const QByteArray &response, const QString &error) {
        if (!self || gen != m_generation || !m_channels.contains(virtualChannel)) {
            if (ch > 0) link->closeLogicalChannel(ch, {}); // the client (or the bridge) went away meanwhile
            return;
        }
        if (ch <= 0) {
            m_channels.remove(virtualChannel);
            replySw(0x6A82, apdu, error);
            return;
        }
        m_channels[virtualChannel].real = ch;
        m_channels[virtualChannel].aid = aid;
        // AT+CCHO returns no SELECT answer; a bare 9000 is what the SDK's own AT driver reports.
        reply(response.size() >= 2 ? response : swBytes(0x9000), apdu, tr("opened channel %1").arg(ch));
    });
}

void ApduBridge::forward(int virtualChannel, const QByteArray &apdu, bool mayRecover)
{
    QByteArray command = apdu;
    command[0] = char(Euicc::claWithChannel(quint8(apdu.at(0)), 0));
    const quint64 gen = m_generation;
    m_link->transmitApdu(m_channels.value(virtualChannel).real, command,
                         [this, self = QPointer<ApduBridge>(this), gen, apdu, virtualChannel, mayRecover](const QByteArray &response,
                                                                                                         const QString &error, bool refused) {
        if (!self || gen != m_generation) return;
        if (error.isEmpty() && response.size() >= 2) {
            reply(response, apdu);
            return;
        }
        const QString why = error.isEmpty() ? tr("no response") : error;
        emit linkFailed(why);
        // Refused on an open channel: the card was most likely reset and the
        // channel went with it. The client cannot be told, so open the
        // application again and resend what the card never saw.
        if (!refused || !mayRecover || !m_link->linkReady() || m_channels.value(virtualChannel).aid.isEmpty()) {
            replySw(0x6F00, apdu, tr("modem error: %1").arg(why));
            return;
        }
        const bool resend = startsCommand(apdu);
        reopen(virtualChannel, [this, gen, apdu, virtualChannel, resend, why](bool reopened) {
            if (gen != m_generation) return;
            if (reopened && resend) {
                forward(virtualChannel, apdu, false);
                return;
            }
            replySw(0x6F00, apdu, reopened ? tr("modem error: %1 (channel opened again)").arg(why)
                                           : tr("modem error: %1").arg(why));
        });
    });
}

void ApduBridge::reopen(int virtualChannel, std::function<void(bool)> done, int attempt)
{
    auto it = m_channels.find(virtualChannel);
    if (it == m_channels.end() || !m_link->linkReady()) {
        done(false);
        return;
    }
    const quint64 gen = m_generation;
    if (attempt == 0 && it->real > 0) {
        // Gone with the reset, or about to be replaced: closing it also ends its tracking.
        const int lost = it->real;
        it->real = 0;
        it->seriesTag = 0;
        m_link->closeLogicalChannel(lost, [this, self = QPointer<ApduBridge>(this), gen, virtualChannel, done] {
            if (!self || gen != m_generation) return;
            reopen(virtualChannel, done, 1);
        });
        return;
    }
    m_link->openLogicalChannel(it->aid, [this, self = QPointer<ApduBridge>(this), link = m_link, gen, virtualChannel, done,
                                         attempt](int ch, const QByteArray &, const QString &) {
        if (!self || gen != m_generation || !m_channels.contains(virtualChannel)) {
            if (ch > 0) link->closeLogicalChannel(ch, {});
            return;
        }
        if (ch > 0) {
            m_channels[virtualChannel].real = ch;
            emit channelReopened(virtualChannel, ch);
            done(true);
            return;
        }
        if (attempt >= kReopenAttempts) {
            done(false);
            return;
        }
        // The SIM is restarting: try again shortly.
        QTimer::singleShot(kReopenIntervalMs, this, [this, gen, virtualChannel, done, attempt] {
            if (gen != m_generation) return;
            reopen(virtualChannel, done, attempt + 1);
        });
    });
}

void ApduBridge::reply(const QByteArray &payload, const QByteArray &command, const QString &note)
{
    if (m_client) {
        QByteArray frame;
        frame.reserve(payload.size() + 3);
        frame += 'R';
        frame += char(payload.size() >> 8);
        frame += char(payload.size() & 0xff);
        frame += payload;
        m_client->write(frame);
    }
    if (!command.isEmpty()) emit exchanged(command, payload, note);
    m_busy = false;
    if (!m_buffer.isEmpty()) QMetaObject::invokeMethod(this, &ApduBridge::processBuffer, Qt::QueuedConnection);
}

void ApduBridge::replySw(quint16 sw, const QByteArray &command, const QString &note)
{
    reply(swBytes(sw), command, note);
}

void ApduBridge::closeChannels(std::function<void()> done)
{
    QList<int> real;
    for (const Channel &c : std::as_const(m_channels))
        if (c.real > 0) real << c.real;
    m_channels.clear();
    m_inBpp = false;
    if (real.isEmpty()) {
        if (done) done();
        return;
    }
    auto remaining = std::make_shared<int>(int(real.size()));
    for (int ch : std::as_const(real)) {
        m_link->closeLogicalChannel(ch, [remaining, done] {
            if (--*remaining == 0 && done) done();
        });
    }
}

// The connection must come from this user, and from the expected process
// when one is set: the client's socket is looked up in /proc/net/tcp and its
// inode among the process's file descriptors. macOS has no /proc and fails
// closed. Windows' TCP table names the process that owns the client's end.
QString ApduBridge::checkPeer(QTcpSocket *socket) const
{
#ifdef Q_OS_WIN
    const DWORD pid = tcpClientProcess(socket->peerPort(), socket->localPort());
    if (!pid) return tr("the connection is not listed in the TCP table");
    if (!sameUser(pid)) return tr("connection from another user (process %1)").arg(pid);
    if (m_expectedPid <= 0 || qint64(pid) == m_expectedPid) return {};
    return tr("the connection does not belong to process %1").arg(m_expectedPid);
#elif defined(Q_OS_LINUX)
    const quint16 clientPort = socket->peerPort();
    const quint16 serverPort = socket->localPort();
    quint64 inode = 0;
    uint uid = uint(-1);
    for (const char *table : { "/proc/net/tcp", "/proc/net/tcp6" }) {
        QFile f(QString::fromLatin1(table));
        if (!f.open(QIODevice::ReadOnly)) continue;
        f.readLine(); // header
        while (!f.atEnd() && !inode) {
            const QList<QByteArray> cols = f.readLine().simplified().split(' ');
            if (cols.size() < 10) continue;
            const quint16 local = cols.at(1).mid(cols.at(1).lastIndexOf(':') + 1).toUShort(nullptr, 16);
            const quint16 remote = cols.at(2).mid(cols.at(2).lastIndexOf(':') + 1).toUShort(nullptr, 16);
            if (local == clientPort && remote == serverPort) {
                uid = cols.at(7).toUInt();
                inode = cols.at(9).toULongLong();
            }
        }
        if (inode) break;
    }
    if (!inode) return tr("the connection is not listed in /proc/net/tcp");
    if (uid != uint(::getuid())) return tr("connection from another user (uid %1)").arg(uid);
    if (m_expectedPid <= 0) return {};
    const QString target = QStringLiteral("socket:[%1]").arg(inode);
    const QString fdDir = QStringLiteral("/proc/%1/fd").arg(m_expectedPid);
    const QStringList fds = QDir(fdDir).entryList(QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot);
    for (const QString &fd : fds)
        if (readLink(fdDir + u'/' + fd) == target) return {};
    return tr("the connection does not belong to process %1").arg(m_expectedPid);
#else
    Q_UNUSED(socket);
    return tr("APDU bridge peer authentication is unavailable on this platform");
#endif
}
