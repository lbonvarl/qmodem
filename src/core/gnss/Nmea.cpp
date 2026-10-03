#include "gnss/Nmea.h"

#include <QStringList>
#include <QTimeZone>

#include <algorithm>

namespace {

QString systemForNmea41Id(int id)
{
    switch (id) {
    case 1: return QStringLiteral("GPS");
    case 2: return QStringLiteral("GLONASS");
    case 3: return QStringLiteral("Galileo");
    case 4: return QStringLiteral("BeiDou");
    case 5: return QStringLiteral("QZSS");
    case 6: return QStringLiteral("NavIC");
    default: return {};
    }
}

constexpr qint64 kGroupStaleMs = 10000;

} // namespace

bool NmeaDecoder::checksumOk(const QString &sentence)
{
    const int star = sentence.lastIndexOf(u'*');
    if (!sentence.startsWith(u'$') && !sentence.startsWith(u'!')) return false;
    if (star < 0) return true; // checksum optional in NMEA 0183
    quint8 sum = 0;
    for (int i = 1; i < star; ++i) sum ^= quint8(sentence.at(i).toLatin1());
    bool ok = false;
    const uint expected = sentence.mid(star + 1, 2).toUInt(&ok, 16);
    return ok && expected == sum;
}

QString NmeaDecoder::extractSentence(const QByteArray &line)
{
    // Skip leading control bytes (NUL, CR, spaces) only, so other lines on the same
    // stream (gpsd JSON) are never mistaken for sentences.
    qsizetype start = 0;
    while (start < line.size() && quint8(line.at(start)) <= 0x20) ++start;
    if (start >= line.size() || (line.at(start) != '$' && line.at(start) != '!')) return {};
    return QString::fromLatin1(line.mid(start)).trimmed();
}

QString NmeaDecoder::systemForTalker(const QString &talker, int prn)
{
    if (talker == QLatin1String("GL")) return QStringLiteral("GLONASS");
    if (talker == QLatin1String("GA")) return QStringLiteral("Galileo");
    if (talker == QLatin1String("GB") || talker == QLatin1String("BD")) return QStringLiteral("BeiDou");
    if (talker == QLatin1String("GQ")) return QStringLiteral("QZSS");
    if (talker == QLatin1String("GI")) return QStringLiteral("NavIC");
    // GP / GN: classify by PRN range (NMEA 2.x conventions).
    if (prn >= 33 && prn <= 64) return QStringLiteral("SBAS");
    if (prn >= 65 && prn <= 96) return QStringLiteral("GLONASS");
    if (prn >= 193 && prn <= 202) return QStringLiteral("QZSS");
    if (prn >= 201 && prn <= 263) return QStringLiteral("BeiDou");
    if (prn >= 301 && prn <= 336) return QStringLiteral("Galileo");
    return QStringLiteral("GPS");
}

double NmeaDecoder::parseCoordinate(const QString &value, const QString &hemisphere, bool *ok)
{
    *ok = false;
    if (value.isEmpty()) return 0;
    const int dot = value.indexOf(u'.');
    const int degDigits = (dot < 0 ? value.size() : dot) - 2;
    if (degDigits < 1) return 0;
    bool okDeg = false, okMin = false;
    const double deg = value.left(degDigits).toDouble(&okDeg);
    const double min = value.mid(degDigits).toDouble(&okMin);
    if (!okDeg || !okMin) return 0;
    double v = deg + min / 60.0;
    if (hemisphere == QLatin1String("S") || hemisphere == QLatin1String("W")) v = -v;
    *ok = true;
    return v;
}

void NmeaDecoder::reset()
{
    *this = NmeaDecoder();
}

int NmeaDecoder::feed(const QString &raw, qint64 nowMs)
{
    const QString sentence = raw.trimmed();
    if (sentence.size() < 7 || !checksumOk(sentence)) return None;
    const int star = sentence.lastIndexOf(u'*');
    const QString body = sentence.mid(1, (star < 0 ? sentence.size() : star) - 1);
    const QStringList f = body.split(u',');
    if (f.isEmpty() || f.first().size() < 5) return None;
    const QString talker = f.first().left(2);
    const QString type = f.first().mid(2);

    if (type == QLatin1String("GGA")) return parseGga(f, nowMs);
    if (type == QLatin1String("RMC")) return parseRmc(f, nowMs);
    if (type == QLatin1String("GSA")) return parseGsa(talker, f);
    if (type == QLatin1String("GSV")) return parseGsv(talker, f, nowMs);
    if (type == QLatin1String("VTG")) return parseVtg(f);
    return None;
}

int NmeaDecoder::parseGga(const QStringList &f, qint64 nowMs)
{
    if (f.size() < 10) return None;
    m_quality = f.value(6).toInt();
    m_satsUsed = f.value(7).toInt();
    if (!f.value(8).isEmpty()) m_hdop = f.value(8).toDouble();
    if (!f.value(9).isEmpty()) m_alt = f.value(9).toDouble();
    if (!f.value(11).isEmpty()) m_geoidSep = f.value(11).toDouble();
    bool okLat = false, okLon = false;
    const double lat = parseCoordinate(f.value(2), f.value(3), &okLat);
    const double lon = parseCoordinate(f.value(4), f.value(5), &okLon);
    if (m_quality > 0 && okLat && okLon) {
        m_lat = lat;
        m_lon = lon;
        m_positionValid = true;
        m_lastFixMs = nowMs;
    } else if (m_quality == 0) {
        m_positionValid = false;
    }
    const QString t = f.value(1);
    if (t.size() >= 6 && m_lastDate.isValid()) {
        const QTime time = QTime::fromString(t.left(6), QStringLiteral("hhmmss"));
        if (time.isValid()) m_utc = QDateTime(m_lastDate, time, QTimeZone::UTC);
    }
    return FixChanged;
}

int NmeaDecoder::parseRmc(const QStringList &f, qint64 nowMs)
{
    if (f.size() < 10) return None;
    const bool active = f.value(2) == QLatin1String("A");
    bool okLat = false, okLon = false;
    const double lat = parseCoordinate(f.value(3), f.value(4), &okLat);
    const double lon = parseCoordinate(f.value(5), f.value(6), &okLon);
    if (active && okLat && okLon) {
        m_lat = lat;
        m_lon = lon;
        m_positionValid = true;
        m_lastFixMs = nowMs;
        if (m_quality == 0) m_quality = 1;
    } else if (!active) {
        m_positionValid = false;
        m_quality = 0;
    }
    if (!f.value(7).isEmpty()) m_speedKmh = f.value(7).toDouble() * 1.852;
    if (!f.value(8).isEmpty()) m_course = f.value(8).toDouble();
    const QString d = f.value(9);
    const QString t = f.value(1);
    if (d.size() == 6) {
        const QDate date(2000 + d.mid(4, 2).toInt(), d.mid(2, 2).toInt(), d.left(2).toInt());
        if (date.isValid()) {
            m_lastDate = date;
            const QTime time = QTime::fromString(t.left(6), QStringLiteral("hhmmss"));
            if (time.isValid()) m_utc = QDateTime(date, time, QTimeZone::UTC);
        }
    }
    return FixChanged;
}

int NmeaDecoder::parseGsa(const QString &talker, const QStringList &f)
{
    if (f.size() < 18) return None;
    const int mode = f.value(2).toInt();
    if (mode >= 1 && mode <= 3) m_fixType = mode;
    QList<int> prns;
    for (int i = 3; i <= 14; ++i) {
        bool ok = false;
        const int prn = f.value(i).toInt(&ok);
        if (ok && prn > 0) prns << prn;
    }
    if (!f.value(15).isEmpty()) m_pdop = f.value(15).toDouble();
    if (!f.value(16).isEmpty()) m_hdop = f.value(16).toDouble();
    if (!f.value(17).isEmpty()) m_vdop = f.value(17).toDouble();

    QString system = f.size() > 18 ? systemForNmea41Id(f.value(18).toInt()) : QString();
    if (!system.isEmpty()) {
        QSet<int> set(prns.begin(), prns.end());
        m_used.insert(system, set);
    } else {
        // Pre-4.1: classify each PRN; a GSA from one talker replaces that
        // talker's systems only.
        QHash<QString, QSet<int>> bySystem;
        for (int prn : prns) bySystem[systemForTalker(talker, prn)].insert(prn);
        if (talker != QLatin1String("GN")) {
            const QString base = systemForTalker(talker, 1);
            m_used.insert(base, bySystem.value(base));
            if (talker == QLatin1String("GP")) m_used.insert(QStringLiteral("SBAS"), bySystem.value(QStringLiteral("SBAS")));
        } else {
            for (auto it = bySystem.cbegin(); it != bySystem.cend(); ++it) m_used.insert(it.key(), it.value());
        }
    }
    return FixChanged | SatellitesChanged;
}

int NmeaDecoder::parseGsv(const QString &talker, const QStringList &f, qint64 nowMs)
{
    if (f.size() < 4) return None;
    const int total = f.value(1).toInt();
    const int num = f.value(2).toInt();
    // NMEA 4.10 appends a signal id after the last satellite block.
    const int payload = f.size() - 4;
    const bool hasSignal = payload % 4 == 1;
    const QString signal = hasSignal ? f.last() : QStringLiteral("0");
    const QString groupKey = talker + u'/' + signal;

    if (num == 1) m_pending[groupKey].clear();
    QList<GnssSatellite> &pending = m_pending[groupKey];
    const int blocks = (payload - (hasSignal ? 1 : 0)) / 4;
    for (int b = 0; b < blocks; ++b) {
        const int base = 4 + b * 4;
        bool ok = false;
        const int prn = f.value(base).toInt(&ok);
        if (!ok || prn <= 0) continue;
        GnssSatellite s;
        s.prn = prn;
        s.system = systemForTalker(talker, prn);
        s.elevation = f.value(base + 1).isEmpty() ? -1 : f.value(base + 1).toInt();
        s.azimuth = f.value(base + 2).isEmpty() ? -1 : f.value(base + 2).toInt();
        s.snr = f.value(base + 3).isEmpty() ? -1 : f.value(base + 3).toInt();
        pending << s;
    }
    if (num != total) return None;

    Group &g = m_groups[groupKey];
    g.sats = pending;
    g.updatedMs = nowMs;
    m_pending.remove(groupKey);

    for (auto it = m_groups.begin(); it != m_groups.end();) {
        if (nowMs - it->updatedMs > kGroupStaleMs) it = m_groups.erase(it);
        else ++it;
    }
    return SatellitesChanged;
}

int NmeaDecoder::parseVtg(const QStringList &f)
{
    if (f.size() < 8) return None;
    if (!f.value(1).isEmpty()) m_course = f.value(1).toDouble();
    if (!f.value(7).isEmpty()) m_speedKmh = f.value(7).toDouble();
    return FixChanged;
}

QList<GnssSatellite> NmeaDecoder::satellites() const
{
    QHash<QString, GnssSatellite> merged;
    for (const Group &g : m_groups) {
        for (const GnssSatellite &s : g.sats) {
            const QString key = s.system + u':' + QString::number(s.prn);
            auto it = merged.find(key);
            if (it == merged.end()) {
                merged.insert(key, s);
            } else {
                it->snr = std::max(it->snr, s.snr);
                if (it->elevation < 0) it->elevation = s.elevation;
                if (it->azimuth < 0) it->azimuth = s.azimuth;
            }
        }
    }
    QList<GnssSatellite> out;
    out.reserve(merged.size());
    for (GnssSatellite s : std::as_const(merged)) {
        s.used = m_used.value(s.system).contains(s.prn);
        out << s;
    }
    std::sort(out.begin(), out.end(), [](const GnssSatellite &a, const GnssSatellite &b) {
        return a.system == b.system ? a.prn < b.prn : a.system < b.system;
    });
    return out;
}

QVariantMap NmeaDecoder::fixMap() const
{
    QVariantMap m;
    m.insert(QStringLiteral("hasFix"), hasFix() && m_positionValid);
    m.insert(QStringLiteral("quality"), m_quality);
    m.insert(QStringLiteral("fixType"), m_fixType);
    static const char *fixText[] = { "No fix", "No fix", "2D", "3D" };
    m.insert(QStringLiteral("fixText"), QString::fromLatin1(fixText[qBound(0, m_fixType, 3)]));
    if (m_positionValid) {
        m.insert(QStringLiteral("lat"), m_lat);
        m.insert(QStringLiteral("lon"), m_lon);
    }
    m.insert(QStringLiteral("alt"), m_alt);
    m.insert(QStringLiteral("geoidSep"), m_geoidSep);
    m.insert(QStringLiteral("speedKmh"), m_speedKmh);
    m.insert(QStringLiteral("course"), m_course);
    m.insert(QStringLiteral("hdop"), m_hdop);
    m.insert(QStringLiteral("vdop"), m_vdop);
    m.insert(QStringLiteral("pdop"), m_pdop);
    m.insert(QStringLiteral("satsUsed"), m_satsUsed);
    if (m_utc.isValid()) m.insert(QStringLiteral("utc"), m_utc.toString(Qt::ISODate));
    // Rough horizontal accuracy: HDOP x typical UERE (~4 m for consumer GNSS).
    if (m_hdop > 0) m.insert(QStringLiteral("accuracyM"), m_hdop * 4.0);
    return m;
}

QVariantList NmeaDecoder::satellitesList() const
{
    QVariantList out;
    for (const GnssSatellite &s : satellites()) {
        QVariantMap m;
        m.insert(QStringLiteral("system"), s.system);
        m.insert(QStringLiteral("prn"), s.prn);
        m.insert(QStringLiteral("elevation"), s.elevation);
        m.insert(QStringLiteral("azimuth"), s.azimuth);
        m.insert(QStringLiteral("snr"), s.snr);
        m.insert(QStringLiteral("used"), s.used);
        out << m;
    }
    return out;
}
