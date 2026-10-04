#include "at/AtEngine.h"

#include "at/AtParse.h"
#include "at/ErrorCodes.h"
#include "serial/SerialPort.h"
#include <QRegularExpression>

QString AtResult::statusText() const
{
    switch (status) {
    case Status::Ok: return QStringLiteral("OK");
    case Status::Error: return QStringLiteral("ERROR");
    case Status::CmeError: return QStringLiteral("CME ERROR");
    case Status::CmsError: return QStringLiteral("CMS ERROR");
    case Status::Timeout: return QStringLiteral("TIMEOUT");
    case Status::NoCarrier: return QStringLiteral("NO CARRIER");
    case Status::Connect: return QStringLiteral("CONNECT");
    case Status::Aborted: return QStringLiteral("ABORTED");
    case Status::PortClosed: return QStringLiteral("PORT CLOSED");
    }
    return {};
}

QString AtResult::finalLine() const
{
    switch (status) {
    case Status::CmeError:
        return errorCode >= 0 ? QStringLiteral("+CME ERROR: %1").arg(errorCode)
                              : QStringLiteral("+CME ERROR: %1").arg(errorText);
    case Status::CmsError:
        return errorCode >= 0 ? QStringLiteral("+CMS ERROR: %1").arg(errorCode)
                              : QStringLiteral("+CMS ERROR: %1").arg(errorText);
    default:
        return statusText();
    }
}

AtEngine::AtEngine(QObject *parent)
    : QObject(parent)
    , m_port(new SerialPort(this))
{
    m_timeout.setSingleShot(true);
    connect(&m_timeout, &QTimer::timeout, this, &AtEngine::onTimeout);
    m_gap.setSingleShot(true);
    m_gap.setInterval(15);
    connect(&m_gap, &QTimer::timeout, this, &AtEngine::startNext);
    m_receiveHold.setSingleShot(true);
    m_receiveHold.setInterval(150);
    connect(&m_receiveHold, &QTimer::timeout, this, [this] { setActivity(m_current ? Sending : Idle); });

    connect(m_port, &SerialPort::dataReceived, this, &AtEngine::onData);
    connect(m_port, &SerialPort::lost, this, [this](const QString &reason) {
        failAll(AtResult::Status::PortClosed);
        emit openChanged();
        emit portLost(reason);
    });
}

AtEngine::~AtEngine()
{
    // Callbacks may reference objects already being destroyed; drop them.
    m_queue.clear();
    m_current.reset();
}

bool AtEngine::open(const QString &path, bool exclusive, QString *error)
{
    failAll(AtResult::Status::Aborted);
    m_buffer.clear();
    const bool ok = m_port->open(path, exclusive, error);
    m_needResync = ok;
    emit openChanged();
    return ok;
}

void AtEngine::close()
{
    failAll(AtResult::Status::PortClosed);
    m_port->close();
    emit openChanged();
}

bool AtEngine::isOpen() const
{
    return m_port->isOpen();
}

QString AtEngine::portPath() const
{
    return m_port->isOpen() ? m_port->path() : QString();
}

quint64 AtEngine::send(AtRequest request)
{
    Pending p;
    p.id = m_nextId++;
    p.request = std::move(request);
    p.request.command = p.request.command.trimmed();
    p.responsePrefix = AtParse::responsePrefixFor(p.request.command);
    p.result.command = p.request.sensitive ? maskSecrets(p.request.command) : p.request.command;
    p.result.tag = p.request.tag;

    if (!m_port->isOpen()) {
        p.result.status = AtResult::Status::PortClosed;
        if (p.request.callback) p.request.callback(p.result);
        return p.id;
    }

    // Stable insertion by priority.
    auto it = m_queue.begin();
    while (it != m_queue.end() && it->request.priority <= p.request.priority) ++it;
    const quint64 id = p.id;
    m_queue.insert(it, std::move(p));
    emit queueLengthChanged();
    if (!m_current && !m_gap.isActive()) m_gap.start(0);
    return id;
}

quint64 AtEngine::send(const QString &command, AtRequest::Priority priority,
                       std::function<void(const AtResult &)> callback, int timeoutMs,
                       const QString &tag)
{
    AtRequest r;
    r.command = command;
    r.priority = priority;
    r.callback = std::move(callback);
    r.timeoutMs = timeoutMs;
    r.tag = tag;
    return send(std::move(r));
}

void AtEngine::cancelTag(const QString &tag)
{
    std::deque<Pending> cancelled;
    for (auto it = m_queue.begin(); it != m_queue.end();) {
        if (it->request.tag == tag) {
            cancelled.push_back(std::move(*it));
            it = m_queue.erase(it);
        } else {
            ++it;
        }
    }
    // Callbacks can queue or cancel other requests. Finish editing the queue first.
    for (auto &p : cancelled) {
        p.result.status = AtResult::Status::Aborted;
        if (p.request.callback) p.request.callback(p.result);
    }
    emit queueLengthChanged();
}

bool AtEngine::hasPendingTag(const QString &tag) const
{
    if (m_current && m_current->request.tag == tag) return true;
    for (const auto &p : m_queue)
        if (p.request.tag == tag) return true;
    return false;
}

const QSet<QString> &AtEngine::urcPrefixes()
{
    static const QSet<QString> set = {
        QStringLiteral("+CREG"), QStringLiteral("+CGREG"), QStringLiteral("+CEREG"),
        QStringLiteral("+CPIN"), QStringLiteral("+CMTI"), QStringLiteral("+CMT"),
        QStringLiteral("+CDS"), QStringLiteral("+CBM"), QStringLiteral("+CUSD"),
        QStringLiteral("+CGEV"), QStringLiteral("+CRING"), QStringLiteral("+CTZE"),
        QStringLiteral("+CTZV"), QStringLiteral("+QIURC"), QStringLiteral("+QIND"),
        QStringLiteral("+QUSIM"), QStringLiteral("+QSIMSTAT"), QStringLiteral("+QPING"),
        QStringLiteral("+QNTP"), QStringLiteral("+QGPSURC"), QStringLiteral("+QHTTPGET"),
        QStringLiteral("+QNETDEVSTATUS"), QStringLiteral("+CSQ"), QStringLiteral("+QCSQ"),
        QStringLiteral("%NCELLMEAS"), QStringLiteral("%CESQ"), QStringLiteral("%XSNRSQ"),
        QStringLiteral("%MDMEV"), QStringLiteral("%XSIM"), QStringLiteral("%XTIME"),
        QStringLiteral("%XMODEMSLEEP"), QStringLiteral("%XT3412"), QStringLiteral("%XTEMP"),
        QStringLiteral("%XVBATLVL"), QStringLiteral("+CSCON"), QStringLiteral("+CEDRXP"),
        QStringLiteral("#XGPS"), QStringLiteral("#XGNSS"), QStringLiteral("#XGNSSPOS"), QStringLiteral("#XPING"),
        QStringLiteral("#XMQTTEVT"), QStringLiteral("#XMQTTMSG"), QStringLiteral("#XHTTPCRSP"),
        QStringLiteral("#XHTTPCHEAD"), QStringLiteral("#XHTTPCDATA"), QStringLiteral("#XHTTPCSTAT"),
        QStringLiteral("#XSENDNTF"), QStringLiteral("#XAPOLL"), QStringLiteral("#XPPP"),
    };
    return set;
}

QString AtEngine::maskSecrets(const QString &command)
{
    QString out;
    bool inQuote = false;
    for (const QChar c : command) {
        if (c == u'"') {
            inQuote = !inQuote;
            out += c;
            if (inQuote) out += QStringLiteral("****");
            continue;
        }
        if (!inQuote) out += c;
    }
    return out;
}

bool AtEngine::looksLikeUrc(const QString &line, const QString &currentPrefix)
{
    static const QSet<QString> plain = { QStringLiteral("RDY"), QStringLiteral("POWERED DOWN"),
                                         QStringLiteral("RING") };
    const QString prefix = AtParse::prefixOf(line);
    if (prefix.isEmpty()) return plain.contains(line.trimmed());
    if (!currentPrefix.isEmpty() && prefix.compare(currentPrefix, Qt::CaseInsensitive) == 0)
        return false;
    return urcPrefixes().contains(prefix.toUpper());
}

void AtEngine::setActivity(int activity)
{
    if (m_activity == activity) return;
    m_activity = activity;
    emit activityChanged();
}

void AtEngine::onData(const QByteArray &data)
{
    setActivity(Receiving);
    m_receiveHold.start();
    m_buffer.append(data);
    for (;;) {
        const int nl = m_buffer.indexOf('\n');
        if (nl < 0) break;
        QByteArray raw = m_buffer.left(nl);
        m_buffer.remove(0, nl + 1);
        while (raw.endsWith('\r')) raw.chop(1);
        while (raw.startsWith('\r')) raw.remove(0, 1);
        const QString line = QString::fromUtf8(raw);
        if (line.trimmed().isEmpty()) continue;
        emit lineReceived(line);
        handleLine(line);
    }
    // Guard against a runaway line without terminator.
    if (m_buffer.size() > 64 * 1024) m_buffer.clear();
}

void AtEngine::handleLine(const QString &line)
{
    static const QRegularExpression nmea(QStringLiteral("^\\$[A-Z]{2}(GGA|RMC|GSA|GSV|VTG|GLL|ZDA),"));
    if (nmea.match(line.trimmed()).hasMatch()) {
        emit nmeaSentence(line.trimmed());
        return;
    }
    const auto prefix = AtParse::prefixOf(line.trimmed());
    if ((prefix == QLatin1String("#XGPS") || prefix == QLatin1String("#XGNSS") || prefix == QLatin1String("#XGNSSPOS"))
        && AtParse::fields(line.trimmed()).size() == 7) {
        emit urc(line.trimmed());
        return;
    }
    if (!m_current) {
        emit urc(line);
        return;
    }
    Pending &p = *m_current;
    const QString trimmed = line.trimmed();

    if (p.awaitingUrc) {
        if (AtParse::prefixOf(trimmed).compare(p.request.urcPrefix, Qt::CaseInsensitive) == 0) {
            p.result.urcLines << trimmed;
            if (!p.request.urcDone || p.request.urcDone(p.result.urcLines))
                finish(AtResult::Status::Ok);
        } else {
            emit urc(line);
        }
        return;
    }

    // Echo (ATE1) of the command itself.
    if (trimmed.compare(p.request.command, Qt::CaseInsensitive) == 0) return;

    int code = -1;
    QString text;
    switch (AtParse::classifyFinal(trimmed, &code, &text)) {
    case AtParse::Final::Ok:
        if (!p.request.urcPrefix.isEmpty() && !p.resync) {
            if ((!p.request.urcDone && !p.result.urcLines.isEmpty())
                || (p.request.urcDone && p.request.urcDone(p.result.urcLines))) {
                finish(AtResult::Status::Ok);
            } else {
                p.awaitingUrc = true;
            }
        } else {
            finish(AtResult::Status::Ok);
        }
        return;
    case AtParse::Final::Error:
        finish(AtResult::Status::Error);
        return;
    case AtParse::Final::CmeError:
        p.result.errorCode = code;
        p.result.errorText = code >= 0 ? ErrorCodes::cmeText(code) : text;
        finish(AtResult::Status::CmeError);
        return;
    case AtParse::Final::CmsError:
        p.result.errorCode = code;
        p.result.errorText = code >= 0 ? ErrorCodes::cmsText(code) : text;
        finish(AtResult::Status::CmsError);
        return;
    case AtParse::Final::NoCarrier:
    case AtParse::Final::Busy:
    case AtParse::Final::NoAnswer:
    case AtParse::Final::NoDialtone:
        p.result.errorText = trimmed;
        finish(AtResult::Status::NoCarrier);
        return;
    case AtParse::Final::Connect:
        p.result.lines << trimmed;
        finish(AtResult::Status::Connect);
        return;
    case AtParse::Final::None:
        break;
    }

    if (!p.request.urcPrefix.isEmpty()
        && AtParse::prefixOf(trimmed).compare(p.request.urcPrefix, Qt::CaseInsensitive) == 0) {
        p.result.urcLines << trimmed;
        return;
    }

    if (looksLikeUrc(trimmed, p.responsePrefix)) {
        emit urc(line);
        return;
    }
    p.result.lines << trimmed;
}

void AtEngine::startNext()
{
    if (m_current || !m_port->isOpen()) return;

    if (m_needResync) {
        m_needResync = false;
        m_buffer.clear();
        auto p = std::make_unique<Pending>();
        p->id = 0;
        p->resync = true;
        p->request.command = QStringLiteral("AT");
        p->request.timeoutMs = 1500;
        p->request.tag = QStringLiteral("internal:resync");
        p->result.command = p->request.command;
        m_current = std::move(p);
    } else {
        if (m_queue.empty()) return;
        m_current = std::make_unique<Pending>(std::move(m_queue.front()));
        m_queue.pop_front();
    }

    QString err;
    // Legacy Nordic SLM requires CRLF; V.250 modems also accept CRLF.
    const QByteArray bytes = m_current->request.command.toUtf8() + "\r\n";
    m_elapsed.start();
    if (!m_port->write(bytes, &err)) {
        m_current->result.errorText = err;
        finish(AtResult::Status::PortClosed);
        return;
    }
    if (!m_receiveHold.isActive()) setActivity(Sending);
    if (!m_current->resync) emit lineSent(m_current->result.command, m_current->request.tag);
    m_timeout.start(qMax(100, m_current->request.timeoutMs));
}

void AtEngine::finish(AtResult::Status status)
{
    m_timeout.stop();
    if (!m_current) return;
    std::unique_ptr<Pending> done = std::move(m_current);
    done->result.status = status;
    done->result.elapsedMs = m_elapsed.isValid() ? m_elapsed.elapsed() : 0;
    if (status == AtResult::Status::Timeout) m_needResync = true;
    if (!m_receiveHold.isActive()) setActivity(Idle);

    if (!done->resync) {
        if (done->request.callback) done->request.callback(done->result);
        emit commandFinished(done->result);
    }
    emit queueLengthChanged();
    if (m_port->isOpen() && (!m_queue.empty() || m_needResync)) m_gap.start();
}

void AtEngine::onTimeout()
{
    if (!m_current) return;
    if (m_current->awaitingUrc) {
        // Results arrived only partially; report what we have as a timeout.
        finish(AtResult::Status::Timeout);
        return;
    }
    finish(AtResult::Status::Timeout);
}

void AtEngine::failAll(AtResult::Status status)
{
    m_receiveHold.stop();
    setActivity(Idle);
    m_timeout.stop();
    m_gap.stop();
    std::deque<Pending> queue;
    queue.swap(m_queue);
    std::unique_ptr<Pending> current = std::move(m_current);
    if (current && !current->resync) {
        current->result.status = status;
        if (current->request.callback) current->request.callback(current->result);
    }
    for (auto &p : queue) {
        p.result.status = status;
        if (p.request.callback) p.request.callback(p.result);
    }
    emit queueLengthChanged();
}
