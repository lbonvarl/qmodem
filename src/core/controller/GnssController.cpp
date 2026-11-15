#include "controller/GnssController.h"

#include "serial/SerialPort.h"
#include "util/Paths.h"

#include <QDateTime>
#include <QDir>
#include <QTcpSocket>
#include <QTextStream>
#include <QTimeZone>
#include <QtMath>

namespace {

constexpr int kMaxNmeaLines = 250;
constexpr int kMaxTrack = 5000;
constexpr qint64 kStaleMs = 5000;

QString tracksDir()
{
    const QString dir = Paths::privateStateDir() + QStringLiteral("/tracks");
    Paths::restrictDir(dir);
    return dir;
}

double distanceMeters(double lat1, double lon1, double lat2, double lon2)
{
    constexpr double r = 6371000.0;
    const double dLat = qDegreesToRadians(lat2 - lat1);
    const double dLon = qDegreesToRadians(lon2 - lon1);
    const double a = qSin(dLat / 2) * qSin(dLat / 2)
                     + qCos(qDegreesToRadians(lat1)) * qCos(qDegreesToRadians(lat2)) * qSin(dLon / 2) * qSin(dLon / 2);
    return 2 * r * qAtan2(qSqrt(a), qSqrt(1 - a));
}

} // namespace

GnssController::GnssController(QObject *parent)
    : QObject(parent)
{
    m_publishTimer.setInterval(250);
    m_publishTimer.setSingleShot(true);
    connect(&m_publishTimer, &QTimer::timeout, this, &GnssController::publish);

    m_staleTimer.setInterval(1000);
    connect(&m_staleTimer, &QTimer::timeout, this, [this] {
        const bool receiving = m_lastSentenceMs > 0 && QDateTime::currentMSecsSinceEpoch() - m_lastSentenceMs < kStaleMs;
        if (receiving != m_receiving) {
            m_receiving = receiving;
            emit sourceChanged();
        }
        if (!receiving && m_hadFix) {
            m_hadFix = false;
            m_fix.insert(QStringLiteral("hasFix"), false);
            emit updated();
            emit fixLost();
        }
    });
    m_staleTimer.start();

    m_retryTimer.setSingleShot(true);
    connect(&m_retryTimer, &QTimer::timeout, this, &GnssController::restart);

    // gpsd on the same machine answers at once (connected, or refused): a connect
    // still pending after this long means no usable gpsd.
    m_gpsdTimeout.setSingleShot(true);
    m_gpsdTimeout.setInterval(1500);
    connect(&m_gpsdTimeout, &QTimer::timeout, this, [this] {
        if (!m_gpsd || m_gpsd->state() == QAbstractSocket::ConnectedState) return;
        m_gpsd->disconnect(this);
        m_gpsd->abort();
        m_gpsd->deleteLater();
        m_gpsd = nullptr;
        openTty();
    });

    connect(&m_replayTimer, &QTimer::timeout, this, [this] {
        if (m_replayLines.isEmpty()) {
            m_replayTimer.stop();
            return;
        }
        // Feed one epoch: everything up to and including the next RMC.
        while (!m_replayLines.isEmpty()) {
            const QString line = m_replayLines.takeFirst();
            feedLine(line);
            if (line.mid(3, 3) == QLatin1String("RMC")) break;
        }
    });
}

GnssController::~GnssController()
{
    stopRecording();
}

void GnssController::setNmeaPort(const QString &path)
{
    if (m_port == path) return;
    m_port = path;
    restart();
}

void GnssController::setInBand(bool enabled)
{
    if (m_inBand == enabled) return;
    m_inBand = enabled;
    restart();
}

void GnssController::feedFix(const QVariantMap &fix)
{
    if (!m_inBand || !fix.value(QStringLiteral("hasFix")).toBool()) return;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    // Firmware that also forwards NMEA: the sentences carry the full fix
    // (sea-level altitude, DOP, satellites); position notifications would
    // overwrite it every second with a reduced one.
    if (m_lastNmeaMs && now - m_lastNmeaMs < 3000) return;
    m_lastSentenceMs = now;
    m_fix = fix;
    if (!m_receiving) { m_receiving = true; emit sourceChanged(); }
    if (m_waiting) { m_waiting = false; m_ttff = m_ttffClock.elapsed() / 1000.0; }
    if (!m_hadFix) { m_hadFix = true; emit fixAcquired(m_ttff); }
    appendTrackPoint(now);
    emit updated();
}

void GnssController::setStartCommand(const QString &command)
{
    if (m_startCommand == command) return;
    m_startCommand = command;
    sendStartCommand(); // the port may already be open (profile known after ATI)
}

void GnssController::sendStartCommand()
{
    if (!m_tty || m_startCommand.isEmpty()) return;
    m_tty->write(m_startCommand.toLatin1() + "\r\n");
}

void GnssController::stop()
{
    m_retryTimer.stop();
    m_gpsdTimeout.stop();
    if (m_tty) {
        m_tty->close();
        m_tty->deleteLater();
        m_tty = nullptr;
    }
    if (m_gpsd) {
        m_gpsd->abort();
        m_gpsd->deleteLater();
        m_gpsd = nullptr;
    }
    m_lastNmeaMs = 0; // the next source decides again which fix to trust
    setSource(QStringLiteral("none"), QString());
}

void GnssController::restart()
{
    stop();
    m_buffer.clear();
    // A new source must not inherit another modem's sky or a queued NMEA fix.
    m_publishTimer.stop();
    m_decoder.reset();
    m_dirty = false;
    m_nmeaDirty = false;
    m_fix.clear();
    m_satellites.clear();
    m_constellations.clear();
    m_lines.clear();
    m_sentenceCount = 0;
    m_lastSentenceMs = 0;
    m_receiving = false;
    const bool hadFix = m_hadFix;
    m_hadFix = false;
    if (hadFix) emit fixLost();
    emit updated();
    emit nmeaChanged();
    if (m_inBand) setSource(QStringLiteral("at"), tr("GNSS on the shared AT port"));
    else tryGpsd();
}

void GnssController::setSource(const QString &source, const QString &detail)
{
    if (m_source == source && m_sourceDetail == detail) return;
    m_source = source;
    m_sourceDetail = detail;
    emit sourceChanged();
}

void GnssController::tryGpsd()
{
    if (!m_gpsdEnabled) {
        openTty();
        return;
    }
    // gpsd, when running, owns the NMEA port: share its stream instead of
    // fighting for the device.
    m_gpsd = new QTcpSocket(this);
    connect(m_gpsd, &QTcpSocket::connected, this, [this] {
        m_gpsdTimeout.stop();
        m_gpsd->write("?WATCH={\"enable\":true,\"nmea\":true};\n");
        setSource(QStringLiteral("gpsd"), QStringLiteral("gpsd on localhost:2947"));
    });
    connect(m_gpsd, &QTcpSocket::readyRead, this, [this] { onBytes(m_gpsd->readAll()); });
    connect(m_gpsd, &QTcpSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
        m_gpsdTimeout.stop();
        const bool wasConnected = m_source == QLatin1String("gpsd");
        m_gpsd->deleteLater();
        m_gpsd = nullptr;
        if (wasConnected) {
            setSource(QStringLiteral("none"), tr("gpsd disconnected"));
            m_retryTimer.start(3000);
        } else {
            openTty();
        }
    });
    m_gpsd->connectToHost(QStringLiteral("127.0.0.1"), 2947);
    m_gpsdTimeout.start();
}

void GnssController::openTty()
{
    if (m_port.isEmpty()) {
        setSource(QStringLiteral("none"), tr("No NMEA port"));
        m_retryTimer.start(5000);
        return;
    }
    m_tty = new SerialPort(this);
    connect(m_tty, &SerialPort::dataReceived, this, &GnssController::onBytes);
    connect(m_tty, &SerialPort::lost, this, [this](const QString &reason) {
        setSource(QStringLiteral("none"), tr("%1 lost: %2").arg(m_port, reason));
        m_retryTimer.start(3000);
    });
    QString err;
    if (!m_tty->open(m_port, true, &err)) {
        setSource(QStringLiteral("none"), QStringLiteral("%1: %2").arg(m_port, err));
        m_tty->deleteLater();
        m_tty = nullptr;
        m_retryTimer.start(5000);
        return;
    }
    setSource(QStringLiteral("tty"), m_port);
    sendStartCommand();
}

void GnssController::onBytes(const QByteArray &bytes)
{
    m_buffer.append(bytes);
    for (;;) {
        const int nl = m_buffer.indexOf('\n');
        if (nl < 0) break;
        const QString line = NmeaDecoder::extractSentence(m_buffer.left(nl));
        m_buffer.remove(0, nl + 1);
        if (!line.isEmpty()) feedLine(line);
    }
    if (m_buffer.size() > 16384) m_buffer.clear();
}

void GnssController::feedLine(const QString &line)
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    m_lastNmeaMs = now;
    const int change = m_decoder.feed(line, now);
    m_lastSentenceMs = now;
    ++m_sentenceCount;
    if (!m_receiving) {
        m_receiving = true;
        emit sourceChanged();
    }
    if (m_nmeaLog.isOpen()) {
        m_nmeaLog.write(line.toLatin1());
        m_nmeaLog.write("\r\n");
    }
    if (!m_paused) {
        m_lines.append(line);
        if (m_lines.size() > kMaxNmeaLines) m_lines.remove(0, m_lines.size() - kMaxNmeaLines);
        m_nmeaDirty = true;
    }
    if (change != NmeaDecoder::None) m_dirty = true;
    if ((m_dirty || m_nmeaDirty) && !m_publishTimer.isActive()) m_publishTimer.start();
}

void GnssController::publish()
{
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (m_nmeaDirty) {
        m_nmeaDirty = false;
        emit nmeaChanged();
    }
    if (!m_dirty) return;
    m_dirty = false;

    m_fix = m_decoder.fixMap();
    m_satellites = m_decoder.satellitesList();
    QVariantMap cons;
    for (const QVariant &v : std::as_const(m_satellites)) {
        const QVariantMap s = v.toMap();
        const QString sys = s.value(QStringLiteral("system")).toString();
        QVariantMap c = cons.value(sys).toMap();
        c.insert(QStringLiteral("inView"), c.value(QStringLiteral("inView")).toInt() + 1);
        if (s.value(QStringLiteral("used")).toBool()) c.insert(QStringLiteral("used"), c.value(QStringLiteral("used")).toInt() + 1);
        cons.insert(sys, c);
    }
    m_constellations = cons;

    const bool hasFix = m_fix.value(QStringLiteral("hasFix")).toBool();
    if (hasFix) {
        if (m_waiting) {
            m_waiting = false;
            m_ttff = m_ttffClock.elapsed() / 1000.0;
        }
        if (!m_hadFix) {
            m_hadFix = true;
            emit fixAcquired(m_ttff);
        }
        appendTrackPoint(now);
    } else if (m_hadFix && m_decoder.quality() == 0) {
        m_hadFix = false;
        emit fixLost();
    }
    emit updated();
}

int GnssController::satellitesUsed() const
{
    int n = 0;
    for (const QVariant &v : m_satellites)
        if (v.toMap().value(QStringLiteral("used")).toBool()) ++n;
    return n;
}

void GnssController::appendTrackPoint(qint64 now)
{
    const double lat = m_fix.value(QStringLiteral("lat")).toDouble();
    const double lon = m_fix.value(QStringLiteral("lon")).toDouble();
    if (!m_trackPoints.isEmpty()) {
        const TrackPoint &last = m_trackPoints.last();
        const double d = distanceMeters(last.lat, last.lon, lat, lon);
        if (d < 2.0 && now - m_lastTrackMs < 10000) return;
    }
    m_trackPoints.append({ lat, lon, m_fix.value(QStringLiteral("alt")).toDouble(), now });
    m_lastTrackMs = now;
    if (m_trackPoints.size() > kMaxTrack && !m_recording) m_trackPoints.removeFirst();
    m_track.append(QVariantMap{ { QStringLiteral("lat"), lat }, { QStringLiteral("lon"), lon } });
    if (m_track.size() > kMaxTrack) m_track.removeFirst();
    emit trackChanged();
}

void GnssController::setPaused(bool p)
{
    if (m_paused == p) return;
    m_paused = p;
    emit nmeaChanged();
}

void GnssController::engineStarted()
{
    sendStartCommand();
    m_ttffClock.start();
    m_waiting = true;
    m_ttff = -1;
    emit updated();
}

void GnssController::clearTrack()
{
    m_trackPoints.clear();
    m_track.clear();
    m_recordStartIndex = 0;
    emit trackChanged();
}

void GnssController::startRecording()
{
    if (m_recording) return;
    const QString stamp = QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss"));
    m_recordPath = tracksDir() + QStringLiteral("/qmodem-") + stamp;
    m_nmeaLog.setFileName(m_recordPath + QStringLiteral(".nmea"));
    if (m_nmeaLog.open(QIODevice::WriteOnly | QIODevice::Truncate)) Paths::restrictFile(m_nmeaLog.fileName());
    else m_recordPath.clear();
    m_recordStartIndex = int(m_trackPoints.size());
    m_recording = true;
    emit recordingChanged();
}

void GnssController::stopRecording()
{
    if (!m_recording) return;
    m_recording = false;
    m_nmeaLog.close();
    exportGpx(m_recordPath + QStringLiteral(".gpx"));
    emit recordingChanged();
}

QString GnssController::exportGpx(const QString &path)
{
    QString target = path;
    if (target.isEmpty())
        target = tracksDir() + QStringLiteral("/qmodem-") + QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss")) + QStringLiteral(".gpx");
    QFile f(target);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) return {};
    Paths::restrictFile(target);
    QTextStream out(&f);
    out << "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        << "<gpx version=\"1.1\" creator=\"qmodem\" xmlns=\"http://www.topografix.com/GPX/1/1\">\n"
        << "  <trk><name>qmodem track</name><trkseg>\n";
    const int start = path.endsWith(QLatin1String(".gpx")) && path.startsWith(m_recordPath) ? m_recordStartIndex : 0;
    for (int i = start; i < m_trackPoints.size(); ++i) {
        const TrackPoint &p = m_trackPoints.at(i);
        out << QStringLiteral("    <trkpt lat=\"%1\" lon=\"%2\"><ele>%3</ele><time>%4</time></trkpt>\n")
                   .arg(p.lat, 0, 'f', 7)
                   .arg(p.lon, 0, 'f', 7)
                   .arg(p.alt, 0, 'f', 1)
                   .arg(QDateTime::fromMSecsSinceEpoch(p.timeMs, QTimeZone::UTC).toString(Qt::ISODate));
    }
    out << "  </trkseg></trk>\n</gpx>\n";
    return target;
}

void GnssController::replayFile(const QString &path, int intervalMs)
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return;
    m_replayLines.clear();
    while (!f.atEnd()) {
        const QString line = NmeaDecoder::extractSentence(f.readLine());
        if (!line.isEmpty()) m_replayLines << line;
    }
    stop();
    setSource(QStringLiteral("replay"), path);
    m_replayTimer.start(qMax(20, intervalMs));
}
