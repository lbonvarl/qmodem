#pragma once

#include "gnss/Nmea.h"

#include <QElapsedTimer>
#include <QFile>
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

class QTcpSocket;
class SerialPort;

// GNSS data path: NMEA from a separate/shared port or gpsd, or native PVT on
// the AT port, decoded into a fix, available sky data, track and TTFF.
class GnssController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString source READ source NOTIFY sourceChanged)
    Q_PROPERTY(QString sourceDetail READ sourceDetail NOTIFY sourceChanged)
    Q_PROPERTY(bool receiving READ receiving NOTIFY sourceChanged)
    Q_PROPERTY(QVariantMap fix READ fix NOTIFY updated)
    Q_PROPERTY(QVariantList satellites READ satellites NOTIFY updated)
    Q_PROPERTY(int satellitesInView READ satellitesInView NOTIFY updated)
    Q_PROPERTY(int satellitesUsed READ satellitesUsed NOTIFY updated)
    Q_PROPERTY(QVariantMap constellations READ constellations NOTIFY updated)
    Q_PROPERTY(QVariantList track READ track NOTIFY trackChanged)
    Q_PROPERTY(double ttffSeconds READ ttffSeconds NOTIFY updated)
    Q_PROPERTY(bool waitingForFix READ waitingForFix NOTIFY updated)
    Q_PROPERTY(QStringList nmeaLines READ nmeaLines NOTIFY nmeaChanged)
    Q_PROPERTY(bool paused READ paused WRITE setPaused NOTIFY nmeaChanged)
    Q_PROPERTY(bool recording READ recording NOTIFY recordingChanged)
    Q_PROPERTY(QString recordingPath READ recordingPath NOTIFY recordingChanged)
    Q_PROPERTY(int sentences READ sentences NOTIFY updated)

public:
    explicit GnssController(QObject *parent = nullptr);
    ~GnssController() override;

    void setNmeaPort(const QString &path);
    void setInBand(bool enabled);
    void feedFix(const QVariantMap &fix);
    // Written to the NMEA port after opening it and when the engine starts:
    // Sierra/Qualcomm ports stream only after "$GPS_START" (profile setting
    // "nmeaStart"). Empty for modems that stream on their own.
    void setStartCommand(const QString &command);
    // gpsd on localhost:2947 is tried before the NMEA port (default on). Tests turn it
    // off so whatever listens on that port on the machine cannot take the place of the PTY.
    void setGpsdEnabled(bool enabled) { m_gpsdEnabled = enabled; }
    Q_INVOKABLE void restart();
    void stop();

    QString source() const { return m_source; }
    QString sourceDetail() const { return m_sourceDetail; }
    bool receiving() const { return m_receiving; }
    QVariantMap fix() const { return m_fix; }
    QVariantList satellites() const { return m_satellites; }
    int satellitesInView() const { return int(m_satellites.size()); }
    int satellitesUsed() const;
    QVariantMap constellations() const { return m_constellations; }
    QVariantList track() const { return m_track; }
    double ttffSeconds() const { return m_ttff; }
    bool waitingForFix() const { return m_waiting; }
    QStringList nmeaLines() const { return m_lines; }
    bool paused() const { return m_paused; }
    void setPaused(bool p);
    bool recording() const { return m_recording; }
    QString recordingPath() const { return m_recordPath; }
    int sentences() const { return m_sentenceCount; }

    // Feed sentences directly (tests, replay).
    void feedLine(const QString &line);

    Q_INVOKABLE void engineStarted();
    Q_INVOKABLE void clearTrack();
    Q_INVOKABLE void startRecording();
    Q_INVOKABLE void stopRecording();
    Q_INVOKABLE QString exportGpx(const QString &path = {});
    Q_INVOKABLE void replayFile(const QString &path, int intervalMs = 200);

signals:
    void sourceChanged();
    void updated();
    void trackChanged();
    void nmeaChanged();
    void recordingChanged();
    void fixAcquired(double ttffSeconds);
    void fixLost();

private:
    void openTty();
    void sendStartCommand();
    void tryGpsd();
    void onBytes(const QByteArray &bytes);
    void publish();
    void setSource(const QString &source, const QString &detail);
    void appendTrackPoint(qint64 now);

    SerialPort *m_tty = nullptr;
    QTcpSocket *m_gpsd = nullptr;
    bool m_gpsdEnabled = true;
    QTimer m_gpsdTimeout; // a connect that hangs falls back to the NMEA port
    QString m_port;
    QString m_startCommand;
    qint64 m_lastNmeaMs = 0;
    QString m_source = QStringLiteral("none");
    QString m_sourceDetail;
    bool m_receiving = false;
    bool m_inBand = false;
    QByteArray m_buffer;
    NmeaDecoder m_decoder;
    QTimer m_publishTimer;
    QTimer m_staleTimer;
    QTimer m_retryTimer;
    QTimer m_replayTimer;
    QStringList m_replayLines;
    bool m_dirty = false;
    bool m_nmeaDirty = false;

    QVariantMap m_fix;
    QVariantList m_satellites;
    QVariantMap m_constellations;
    QVariantList m_track;
    struct TrackPoint { double lat, lon, alt; qint64 timeMs; };
    QList<TrackPoint> m_trackPoints;
    qint64 m_lastTrackMs = 0;

    QStringList m_lines;
    bool m_paused = false;
    int m_sentenceCount = 0;
    qint64 m_lastSentenceMs = 0;

    QElapsedTimer m_ttffClock;
    bool m_waiting = false;
    double m_ttff = -1;
    bool m_hadFix = false;

    bool m_recording = false;
    QString m_recordPath;
    QFile m_nmeaLog;
    int m_recordStartIndex = 0;
};
