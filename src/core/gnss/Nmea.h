#pragma once

#include <QDateTime>
#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

struct GnssSatellite
{
    QString system;   // GPS, GLONASS, Galileo, BeiDou, QZSS, SBAS, NavIC
    int prn = 0;
    int elevation = -1;
    int azimuth = -1;
    int snr = -1;     // C/N0 dB-Hz, -1 when not tracked
    bool used = false;
};

// Stateful NMEA 0183 decoder (2.x .. 4.11). Feed whole sentences; query the
// accumulated fix and satellite view.
class NmeaDecoder
{
public:
    enum Change { None = 0, FixChanged = 1, SatellitesChanged = 2 };

    // Returns a Change bitmask. Sentences with a bad checksum are ignored.
    int feed(const QString &sentence, qint64 nowMs);

    static bool checksumOk(const QString &sentence);
    // The sentence in one received line without leading control bytes and the
    // trailing CR/LF; empty when the line is not a sentence. Sierra/Qualcomm NMEA
    // ports put a NUL byte before every sentence.
    static QString extractSentence(const QByteArray &line);
    static QString systemForTalker(const QString &talker, int prn);
    static double parseCoordinate(const QString &value, const QString &hemisphere, bool *ok);

    // Fix
    bool hasFix() const { return m_quality > 0 && m_fixType >= 2; }
    int quality() const { return m_quality; }   // GGA quality
    int fixType() const { return m_fixType; }   // GSA mode: 1 none, 2 2D, 3 3D
    double latitude() const { return m_lat; }
    double longitude() const { return m_lon; }
    bool positionValid() const { return m_positionValid; }
    double altitude() const { return m_alt; }
    double speedKmh() const { return m_speedKmh; }
    double course() const { return m_course; }
    double hdop() const { return m_hdop; }
    int satellitesUsed() const { return m_satsUsed; }
    QDateTime utc() const { return m_utc; }
    qint64 lastFixMs() const { return m_lastFixMs; }

    QList<GnssSatellite> satellites() const;
    QVariantMap fixMap() const;
    QVariantList satellitesList() const;

    void reset();

private:
    int parseGga(const QStringList &f, qint64 nowMs);
    int parseRmc(const QStringList &f, qint64 nowMs);
    int parseGsa(const QString &talker, const QStringList &f);
    int parseGsv(const QString &talker, const QStringList &f, qint64 nowMs);
    int parseVtg(const QStringList &f);

    int m_quality = 0;
    int m_fixType = 1;
    bool m_positionValid = false;
    double m_lat = 0, m_lon = 0, m_alt = 0, m_geoidSep = 0;
    double m_speedKmh = 0, m_course = 0;
    double m_hdop = 0, m_vdop = 0, m_pdop = 0;
    int m_satsUsed = 0;
    QDateTime m_utc;
    QDate m_lastDate;
    qint64 m_lastFixMs = 0;

    // GSV cycles per (system, signal) group.
    struct Group { QList<GnssSatellite> sats; qint64 updatedMs = 0; };
    QHash<QString, Group> m_groups;
    QHash<QString, QList<GnssSatellite>> m_pending;
    QHash<QString, QSet<int>> m_used; // system -> PRNs used in fix
};
