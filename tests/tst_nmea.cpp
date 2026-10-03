#include "controller/GnssController.h"
#include "gnss/Nmea.h"

#include <QtTest>

namespace {

QString sentence(const QString &body)
{
    quint8 sum = 0;
    for (QChar c : body) sum ^= quint8(c.toLatin1());
    return QStringLiteral("$%1*%2").arg(body, QStringLiteral("%1").arg(sum, 2, 16, QLatin1Char('0')).toUpper());
}

} // namespace

class TstNmea : public QObject
{
    Q_OBJECT

private slots:
    void checksum()
    {
        // Captured EC25 sentence (position replaced): checksum recomputed.
        QVERIFY(NmeaDecoder::checksumOk(sentence(QStringLiteral("GPGGA,144119.00,4851.502200,N,00217.668800,E,1,08,0.8,150.0,M,49.0,M,,"))));
        QVERIFY(!NmeaDecoder::checksumOk(QStringLiteral("$GPGGA,144119.00,4851.5,N,00217.6,E,1,08,0.8,150.0,M,49.0,M,,*00")));
        // Real, unmodified GSV line from the EC25.
        QVERIFY(NmeaDecoder::checksumOk(QStringLiteral("$GPGSV,4,4,13,49,,,42,1*6D")));
    }

    void coordinates()
    {
        bool ok = false;
        QVERIFY(qAbs(NmeaDecoder::parseCoordinate(QStringLiteral("4851.502200"), QStringLiteral("N"), &ok) - 48.85837) < 1e-6);
        QVERIFY(ok);
        QVERIFY(qAbs(NmeaDecoder::parseCoordinate(QStringLiteral("00217.668800"), QStringLiteral("W"), &ok) + 2.29448) < 1e-6);
        NmeaDecoder::parseCoordinate(QString(), QStringLiteral("N"), &ok);
        QVERIFY(!ok);
    }

    void fix()
    {
        NmeaDecoder d;
        QCOMPARE(d.feed(sentence(QStringLiteral("GPRMC,144119.00,A,4851.502200,N,00217.668800,E,0.0,0.0,021026,0.9,W,A,V")), 1000),
                 int(NmeaDecoder::FixChanged));
        d.feed(sentence(QStringLiteral("GPGGA,144119.00,4851.502200,N,00217.668800,E,1,08,0.8,150.0,M,49.0,M,,")), 1000);
        d.feed(sentence(QStringLiteral("GNGSA,A,3,12,15,17,20,,,,,,,,,1.6,0.8,1.3,1")), 1000);
        QVERIFY(d.hasFix());
        QVERIFY(d.positionValid());
        QCOMPARE(d.satellitesUsed(), 8);
        QCOMPARE(d.fixType(), 3);
        const QVariantMap m = d.fixMap();
        QCOMPARE(m.value("fixText").toString(), QStringLiteral("3D"));
        QVERIFY(qAbs(m.value("alt").toDouble() - 150.0) < 1e-9);
        QVERIFY(qAbs(m.value("hdop").toDouble() - 0.8) < 1e-9);
        QCOMPARE(m.value("utc").toString(), QStringLiteral("2026-10-02T14:41:19Z"));

        d.feed(sentence(QStringLiteral("GPRMC,144120.00,V,,,,,,,021026,,,N,V")), 2000);
        QVERIFY(!d.positionValid());
        QVERIFY(!d.fixMap().value("hasFix").toBool());
    }

    void satellites()
    {
        NmeaDecoder d;
        // Real EC25 GSV cycle (NMEA 4.10 signal id = 1).
        const QStringList gsv = {
            "$GPGSV,4,1,13,12,25,216,43,15,71,210,52,17,28,073,41,20,49,147,44,1*63",
            "$GPGSV,4,2,13,22,37,050,39,23,29,289,36,24,59,300,38,05,03,191,,1*6A",
            "$GPGSV,4,3,13,10,14,320,,14,18,049,,19,29,112,,30,,,,1*57",
            "$GPGSV,4,4,13,49,,,42,1*6D",
        };
        int change = 0;
        for (const QString &s : gsv) change |= d.feed(s, 1000);
        QVERIFY(change & NmeaDecoder::SatellitesChanged);
        d.feed(sentence(QStringLiteral("GNGSA,A,3,12,15,17,20,22,,,,,,,,1.6,0.8,1.3,1")), 1000);

        const QList<GnssSatellite> sats = d.satellites();
        QCOMPARE(sats.size(), 13);
        int used = 0, sbas = 0;
        for (const GnssSatellite &s : sats) {
            if (s.used) ++used;
            if (s.system == QLatin1String("SBAS")) ++sbas;
            if (s.prn == 15) {
                QCOMPARE(s.elevation, 71);
                QCOMPARE(s.azimuth, 210);
                QCOMPARE(s.snr, 52);
                QVERIFY(s.used);
            }
            if (s.prn == 30) QCOMPARE(s.snr, -1);
        }
        QCOMPARE(used, 5);
        QCOMPARE(sbas, 1); // PRN 49 = SBAS

        // GLONASS via its own talker.
        d.feed(sentence(QStringLiteral("GLGSV,1,1,02,66,52,080,40,75,35,330,37,1")), 1500);
        d.feed(sentence(QStringLiteral("GNGSA,A,3,66,,,,,,,,,,,,1.6,0.8,1.3,2")), 1500);
        int glonassUsed = 0;
        for (const GnssSatellite &s : d.satellites())
            if (s.system == QLatin1String("GLONASS") && s.used) ++glonassUsed;
        QCOMPARE(glonassUsed, 1);
    }

    void sentenceFraming()
    {
        // Sierra/Qualcomm NMEA ports send a NUL before every sentence.
        const QString gga = sentence(QStringLiteral("GPGGA,144119.00,4851.502200,N,00217.668800,E,1,08,0.8,150.0,M,49.0,M,,"));
        QCOMPARE(NmeaDecoder::extractSentence(QByteArray(1, '\0') + gga.toLatin1() + "\r"), gga);
        QCOMPARE(NmeaDecoder::extractSentence(gga.toLatin1() + "\r"), gga);
        QCOMPARE(NmeaDecoder::extractSentence("\r\n  " + gga.toLatin1()), gga);
        QCOMPARE(NmeaDecoder::extractSentence("!AIVDM,1,1,,A,13aEOK?P00PD2wVMdLDRhgvL289?,0*26"), QStringLiteral("!AIVDM,1,1,,A,13aEOK?P00PD2wVMdLDRhgvL289?,0*26"));
        QVERIFY(NmeaDecoder::extractSentence(QByteArray(1, '\0')).isEmpty());
        QVERIFY(NmeaDecoder::extractSentence("OK").isEmpty());
        // gpsd JSON on the same stream is never taken for a sentence.
        QVERIFY(NmeaDecoder::extractSentence(R"({"class":"DEVICE","path":"$GPGGA"})").isEmpty());

        // Replay of a capture with that framing.
        const QString path = QDir::temp().filePath(QStringLiteral("qmodem-test-nul.nmea"));
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        for (const QString &body : { QStringLiteral("GPRMC,144119.00,A,4851.502200,N,00217.668800,E,0.0,0.0,021026,0.9,W,A,V"),
                                     QStringLiteral("GPGGA,144119.00,4851.502200,N,00217.668800,E,1,08,0.8,150.0,M,49.0,M,,"),
                                     QStringLiteral("GNGSA,A,3,12,15,17,20,,,,,,,,,1.6,0.8,1.3,1") })
            f.write(QByteArray(1, '\0') + sentence(body).toLatin1() + "\r\n");
        f.close();
        GnssController g;
        g.replayFile(path, 20);
        QTRY_VERIFY(g.fix().value("hasFix").toBool());
        QVERIFY(g.sentences() >= 3);
        f.remove();
    }

    void controllerTrackAndTtff()
    {
        GnssController g;
        QSignalSpy acquired(&g, &GnssController::fixAcquired);
        g.engineStarted();
        QVERIFY(g.waitingForFix());
        g.feedLine(sentence(QStringLiteral("GPRMC,144119.00,A,4851.502200,N,00217.668800,E,0.0,0.0,021026,0.9,W,A,V")));
        g.feedLine(sentence(QStringLiteral("GPGGA,144119.00,4851.502200,N,00217.668800,E,1,08,0.8,150.0,M,49.0,M,,")));
        g.feedLine(sentence(QStringLiteral("GNGSA,A,3,12,15,17,20,,,,,,,,,1.6,0.8,1.3,1")));
        QTRY_COMPARE(acquired.count(), 1);
        QVERIFY(!g.waitingForFix());
        QVERIFY(g.ttffSeconds() >= 0);
        QCOMPARE(g.track().size(), 1);
        QCOMPARE(g.nmeaLines().size(), 3);

        const QString path = QDir::temp().filePath(QStringLiteral("qmodem-test.gpx"));
        QCOMPARE(g.exportGpx(path), path);
        QFile f(path);
        QVERIFY(f.open(QIODevice::ReadOnly));
        const QByteArray gpx = f.readAll();
        QVERIFY(gpx.contains("<trkpt lat=\"48.8583700\" lon=\"2.2944800\">"));
        f.remove();
    }
};

QTEST_GUILESS_MAIN(TstNmea)
#include "tst_nmea.moc"
