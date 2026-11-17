// qmodem-sim: a fake modem (Quectel EC25 or Sierra Wireless WP7607) on two
// pseudo terminals (AT + NMEA) for developing and testing qmodem without
// hardware. On Windows the two ports are named pipes (serial/PipePort).
//
//   qmodem-sim [--model ec25|wp76] [--euicc sgp22|sgp32] [--info FILE] [--lat L --lon L] [--fix-delay S]
//   qmodem --no-system --at /dev/pts/N --nmea /dev/pts/M
//   qmodem --no-system --at \\.\pipe\qmodem-<pid>-1 --nmea \\.\pipe\qmodem-<pid>-2   (Windows)
//
// All identifiers are synthetic test values. The WP7607 answers come from
// wp76.at (real captures with identifiers replaced), with live values for
// signal, temperature, clock, RAT/band selection, GNSS and eUICC channels.

#include "Transcript.h"
#include "serial/Cmux.h"
#include "serial/PipePort.h"
#include "serial/Pty.h"

#include <QCommandLineParser>
#include <QCoreApplication>
#include <QDateTime>
#include <QFile>
#include <QHash>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSet>
#include <QSocketNotifier>
#include <QTextStream>
#include <QTimer>
#include <QtMath>

#include <cerrno>
#include <cstdio>
#ifdef Q_OS_WIN
#include <fcntl.h>
#include <io.h>
#else
#include <unistd.h>
#endif

namespace {

#ifndef Q_OS_WIN
struct Pty
{
    int master = -1;
    int slaveFd = -1;
    QString slave;
};

Pty openPty()
{
    Pty p;
    // Keep the slave open so the master does not see EIO between clients.
    openRawPty(p.master, p.slaveFd, p.slave);
    return p;
}
#endif

QString checksum(const QString &body)
{
    quint8 sum = 0;
    for (QChar c : body) sum ^= quint8(c.toLatin1());
    return QStringLiteral("$%1*%2").arg(body, QStringLiteral("%1").arg(sum, 2, 16, QLatin1Char('0')).toUpper());
}

QString nmeaCoord(double v, bool lat)
{
    const double a = qAbs(v);
    const int deg = int(a);
    const double min = (a - deg) * 60.0;
    const QString d = lat ? QStringLiteral("%1").arg(deg, 2, 10, QLatin1Char('0')) : QStringLiteral("%1").arg(deg, 3, 10, QLatin1Char('0'));
    return d + QStringLiteral("%1").arg(min, 9, 'f', 6, QLatin1Char('0'));
}

QByteArray bcdSwap(const QString &digits)
{
    QString d = digits;
    if (d.size() % 2) d += u'F';
    QByteArray out;
    for (int i = 0; i < d.size(); i += 2)
        out.append(char((QString(d.at(i + 1)).toInt(nullptr, 16) << 4) | QString(d.at(i)).toInt(nullptr, 16)));
    return out;
}

QByteArray tlv(const QByteArray &tag, const QByteArray &value)
{
    QByteArray out = tag;
    if (value.size() < 0x80) out.append(char(value.size()));
    else if (value.size() < 0x100) { out.append('\x81'); out.append(char(value.size())); }
    else { out.append('\x82'); out.append(char(value.size() >> 8)); out.append(char(value.size() & 0xff)); }
    return out + value;
}

class Simulator : public QObject
{
public:
    Simulator(double lat, double lon, int fixDelay, const QString &model, bool rejectBands, bool coldBoot)
        : m_wp76(model == QLatin1String("wp76")), m_els61(model == QLatin1String("els61")), m_eg91(model == QLatin1String("eg91")), m_nordic(model.startsWith(QLatin1String("nrf9151"))),
          m_slm(model == QLatin1String("nrf9151") || model == QLatin1String("nrf9151-sm")), m_sm(model == QLatin1String("nrf9151-sm")), m_rejectBands(rejectBands),
          m_baseLat(lat), m_baseLon(lon), m_fixDelay(fixDelay)
    {
        if (m_wp76) m_transcript = loadTranscript(QStringLiteral(":/sim/wp76.at"));
        if (m_els61) { m_transcript = loadTranscript(QStringLiteral(":/sim/els61.at")); m_band = 3; m_earfcn = 1501; m_gpsOn = false; }
        if (m_eg91) { m_transcript = loadTranscript(QStringLiteral(":/sim/eg91.at")); m_gpsOn = false; } // as recorded: engine off; the EG91-E has no receiver
        if (m_nordic) { m_band = 3; m_earfcn = 1501; m_gpsOn = false; m_echo = false; }
        if (m_nordic && coldBoot) { m_cfun = 0; m_simInitialized = false; m_lteActive = false; m_gnssActive = false; }
#ifdef Q_OS_WIN
        if (!m_atPort.open() || !m_nmeaPort.open()) return;
        m_atPort.onData = [this](const QByteArray &b) { if (m_cmuxMode) receiveCmux(b); else m_rx.append(b); parseAt(); };
        m_nmeaPort.onData = [this](const QByteArray &b) { m_nmeaRx.append(b); nmeaReceived(); };
#else
        m_at = openPty();
        m_nmea = openPty();
        if (!ok()) return;
        auto *n = new QSocketNotifier(m_at.master, QSocketNotifier::Read, this);
        connect(n, &QSocketNotifier::activated, this, &Simulator::onAtReadable);
        auto *nn = new QSocketNotifier(m_nmea.master, QSocketNotifier::Read, this);
        connect(nn, &QSocketNotifier::activated, this, &Simulator::onNmeaReadable);
        m_atWrite = new QSocketNotifier(m_at.master, QSocketNotifier::Write, this);
        m_atWrite->setEnabled(false);
        connect(m_atWrite, &QSocketNotifier::activated, this, [this] { flush(m_at.master, m_atOut, m_atWrite); });
        m_nmeaWrite = new QSocketNotifier(m_nmea.master, QSocketNotifier::Write, this);
        m_nmeaWrite->setEnabled(false);
        connect(m_nmeaWrite, &QSocketNotifier::activated, this, [this] { flush(m_nmea.master, m_nmeaOut, m_nmeaWrite); });
#endif
        // The WP7607's USB NMEA port streams only after "$GPS_START" is written to it.
        m_nmeaStreaming = !m_wp76 && !m_els61 && !m_eg91; // the ELS61 and EG91-E have no GNSS receiver
        connect(&m_nmeaTimer, &QTimer::timeout, this, &Simulator::emitNmea);
        m_nmeaTimer.start(1000);
        connect(&m_walk, &QTimer::timeout, this, &Simulator::walkRadio);
        m_walk.start(1000);
    }

#ifdef Q_OS_WIN
    QString atPath() const { return m_atPort.path(); }
    bool transcriptLoaded() const { return (!m_wp76 && !m_els61 && !m_eg91) || !m_transcript.isEmpty(); }
    QString nmeaPath() const { return m_nordic || m_els61 || m_eg91 ? QString() : m_nmeaPort.path(); }
    bool ok() const { return m_atPort.isOpen() && m_nmeaPort.isOpen(); }
#else
    ~Simulator() override
    {
        for (int fd : {m_at.master, m_at.slaveFd, m_nmea.master, m_nmea.slaveFd})
            if (fd >= 0) ::close(fd);
    }

    QString atPath() const { return m_at.slave; }
    bool transcriptLoaded() const { return (!m_wp76 && !m_els61 && !m_eg91) || !m_transcript.isEmpty(); }
    QString nmeaPath() const { return m_nordic || m_els61 || m_eg91 ? QString() : m_nmea.slave; }
    bool ok() const { return m_at.master >= 0 && m_nmea.master >= 0; }
#endif
    // An IoT eUICC (SGP.32) with an eIM, instead of a consumer one (SGP.22).
    void setSgp32(bool on) { m_sgp32 = on; }

private:
    void send(const QString &text)
    {
        const QByteArray b = text.toLatin1();
        if (m_cmuxMode) {
            if (!m_cmuxOpen.contains(1)) return;
            for (qsizetype i = 0; i < b.size(); i += 127) sendWire(CmuxWire::frame(1, 0xef, b.mid(i, 127)));
        } else sendWire(b);
    }
#ifdef Q_OS_WIN
    void sendWire(const QByteArray &b) { m_atPort.write(b); }
#else
    void sendWire(const QByteArray &b) { m_atOut += b; flush(m_at.master, m_atOut, m_atWrite); }
    // A write may take only part of the data (a macOS PTY holds about 1 KB): keep
    // the rest until the reader drains the port. Without a reader, keep 64 KiB.
    static void flush(int fd, QByteArray &pending, QSocketNotifier *notifier)
    {
        while (!pending.isEmpty()) {
            const ssize_t n = ::write(fd, pending.constData(), size_t(pending.size()));
            if (n > 0) pending.remove(0, n);
            else if (n < 0 && errno == EINTR) continue;
            else if (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK) pending.clear(); // client gone
            else break;
        }
        if (pending.size() > 65536) pending.remove(0, pending.size() - 65536);
        if (notifier) notifier->setEnabled(!pending.isEmpty());
    }
#endif
    void receiveCmux(const QByteArray &bytes) {
        for (const auto &f : m_cmuxDecoder.feed(bytes)) {
            const int type = f.control & ~0x10;
            if (type == 0x2f) {
                m_cmuxOpen.insert(f.dlci); sendWire(CmuxWire::frame(f.dlci, 0x73));
                if (f.dlci) sendWire(CmuxWire::frame(0, 0xef, QByteArray::fromHex("e305") + char((f.dlci << 2) | 3) + '\x8d'));
            } else if (type == 0xef && f.dlci == 0) {
                if (f.data == QByteArray::fromHex("c301")) {
                    sendWire(CmuxWire::frame(0, 0xef, QByteArray::fromHex("c101")));
                    m_cmuxMode = false; m_cmuxOpen.clear(); m_cmuxDecoder.reset(); m_rx.clear();
                } else if (f.data.size() >= 2 && (quint8(f.data[0]) & 2)) {
                    QByteArray answer = f.data; answer[0] = char(quint8(answer[0]) & ~2);
                    sendWire(CmuxWire::frame(0, 0xef, answer));
                }
            } else if (type == 0xef && f.dlci == 1) { m_rx.append(f.data); parseAt(); }
            else if (type == 0xef && f.dlci == 2) sendWire(CmuxWire::frame(2, 0xef, f.data));
        }
    }
    void reply(const QStringList &lines, const QString &final = QStringLiteral("OK"))
    {
        QString out;
        for (const QString &l : lines) out += QStringLiteral("\r\n") + l + QStringLiteral("\r\n");
        out += QStringLiteral("\r\n") + final + QStringLiteral("\r\n");
        send(out);
    }
    void urcLater(int ms, const QString &line)
    {
        QTimer::singleShot(ms, this, [this, line] { send(QStringLiteral("\r\n") + line + QStringLiteral("\r\n")); });
    }

#ifndef Q_OS_WIN
    void onAtReadable()
    {
        char buf[1024];
        for (;;) {
            const ssize_t n = ::read(m_at.master, buf, sizeof buf);
            if (n <= 0) break;
            if (m_cmuxMode) receiveCmux(QByteArray(buf, n)); else m_rx.append(buf, n);
        }
        parseAt();
    }
#endif
    void parseAt()
    {
        for (;;) {
            const int cr = m_rx.indexOf(m_slm && !m_sm ? QByteArray("\r\n") : QByteArray("\r"));
            if (cr < 0) break;
            const QString cmd = QString::fromLatin1(m_rx.left(cr)).trimmed();
            m_rx.remove(0, cr + (m_slm && !m_sm ? 2 : 1));
            if (!cmd.isEmpty()) handle(cmd);
            if (cmd == QLatin1String("AT#XCMUX=1")) {
                const QByteArray rest = m_rx; m_rx.clear();
                if (!rest.isEmpty()) receiveCmux(rest);
                break;
            }
        }
    }

    QString servingLine() const
    {
        return QStringLiteral("+QENG: \"servingcell\",\"NOCONN\",\"LTE\",\"FDD\",1,1,%1,%2,%3,%4,4,4,1A2B,%5,%6,%7,%8,30")
            .arg(m_ci).arg(m_pci).arg(m_earfcn).arg(m_band).arg(int(m_rsrp)).arg(int(m_rsrq)).arg(int(m_rssi)).arg(int(m_sinr));
    }

    void handle(const QString &raw)
    {
        const QString cmd = raw.toUpper().startsWith(QLatin1String("AT")) ? raw : raw;
        const QString up = cmd.toUpper();
        if (m_echo) send(cmd + QStringLiteral("\r"));

        static const QHash<QString, QStringList> fixed = {
            { QStringLiteral("AT"), {} },
            { QStringLiteral("ATI"), { QStringLiteral("Quectel"), QStringLiteral("EC25"), QStringLiteral("Revision: EC25EFAR08A07M4G") } },
            { QStringLiteral("AT+QGMR"), { QStringLiteral("EC25EFAR08A07M4G_A0.301.A0.301") } },
            { QStringLiteral("AT+CSUB"), { QStringLiteral("SubEdition: V01") } },
            { QStringLiteral("AT+CGSN"), { QStringLiteral("356938035643809") } },
            { QStringLiteral("AT+CIMI"), { QStringLiteral("001010123456789") } },
            { QStringLiteral("AT+QCCID"), { QStringLiteral("+QCCID: 8988211000000000001F") } },
            { QStringLiteral("AT+CPIN?"), { QStringLiteral("+CPIN: READY") } },
            { QStringLiteral("AT+QPINC?"), { QStringLiteral("+QPINC: \"SC\",3,10"), QStringLiteral("+QPINC: \"P2\",3,10") } },
            { QStringLiteral("AT+CLCK=\"SC\",2"), { QStringLiteral("+CLCK: 0") } },
            { QStringLiteral("AT+CNUM"), {} },
            { QStringLiteral("AT+CSCA?"), { QStringLiteral("+CSCA: \"+10000000000\",145") } },
            { QStringLiteral("AT+QINISTAT"), { QStringLiteral("+QINISTAT: 7") } },
            { QStringLiteral("AT+QSIMDET?"), { QStringLiteral("+QSIMDET: 0,0") } },
            { QStringLiteral("AT+QSIMSTAT?"), { QStringLiteral("+QSIMSTAT: 1,1") } },
            { QStringLiteral("AT+CRSM=176,28486,0,0,17"), { QStringLiteral("+CRSM: 144,0,\"0053696D4E6574FFFFFFFFFFFFFFFFFFFF\"") } },
            { QStringLiteral("AT+QCFG=\"NWSCANSEQ\""), { QStringLiteral("+QCFG: \"nwscanseq\",0403010205") } },
            { QStringLiteral("AT+QCFG=\"SERVICEDOMAIN\""), { QStringLiteral("+QCFG: \"servicedomain\",2") } },
            { QStringLiteral("AT+QCFG=\"USBNET\""), { QStringLiteral("+QCFG: \"usbnet\",0") } },
            { QStringLiteral("AT+QURCCFG=\"URCPORT\""), { QStringLiteral("+QURCCFG: \"urcport\",\"usbmodem\"") } },
            { QStringLiteral("AT+CGREG?"), { QStringLiteral("+CGREG: 0,1") } },
            { QStringLiteral("AT+CREG?"), { QStringLiteral("+CREG: 0,1") } },
            { QStringLiteral("AT+COPS?"), { QStringLiteral("+COPS: 0,0,\"SimNet\",7") } },
            { QStringLiteral("AT+QSPN"), { QStringLiteral("+QSPN: \"SimNet\",\"SimNet\",\"SimNet\",0,\"00101\"") } },
            { QStringLiteral("AT+CGDCONT?"), { QStringLiteral("+CGDCONT: 1,\"IPV4V6\",\"internet\",\"0.0.0.0\",0,0,0,0") } },
            { QStringLiteral("AT+CGACT?"), { QStringLiteral("+CGACT: 1,1") } },
            { QStringLiteral("AT+CGPADDR"), { QStringLiteral("+CGPADDR: 1,\"10.64.12.34\"") } },
            { QStringLiteral("AT+CGCONTRDP"), { QStringLiteral("+CGCONTRDP: 1,5,internet,10.64.12.34.255.255.255.0,,8.8.8.8,8.8.4.4") } },
            { QStringLiteral("AT+QICSGP=1"), { QStringLiteral("+QICSGP: 1,\"internet\",\"\",\"\",0") } },
            { QStringLiteral("AT$QCRMCALL?"), {} },
            { QStringLiteral("AT+CBC"), { QStringLiteral("+CBC: 0,12,3810") } },
            { QStringLiteral("AT+QGPSCFG=\"OUTPORT\""), { QStringLiteral("+QGPSCFG: \"outport\",\"usbnmea\"") } },
            { QStringLiteral("AT+QGPSCFG=\"NMEASRC\""), { QStringLiteral("+QGPSCFG: \"nmeasrc\",1") } },
            { QStringLiteral("AT+QGPSCFG=\"GNSSCONFIG\""), { QStringLiteral("+QGPSCFG: \"gnssconfig\",1") } },
            { QStringLiteral("AT+QGPSCFG=\"AUTOGPS\""), { QStringLiteral("+QGPSCFG: \"autogps\",0") } },
            { QStringLiteral("AT+QGPSCFG=\"GPSNMEATYPE\""), { QStringLiteral("+QGPSCFG: \"gpsnmeatype\",31") } },
            { QStringLiteral("AT+CMEE=2"), {} },
            { QStringLiteral("AT+QIACT?"), {} },
            { QStringLiteral("AT+CPOL?"), {} },
        };

        if (m_nordic) { handleNordic(cmd, up); return; }
        if (up == QLatin1String("ATE0")) { m_echo = false; reply({}); return; }
        if (up == QLatin1String("ATE1")) { m_echo = true; reply({}); return; }
        if (m_wp76) {
            if (!handleWp76(cmd, up) && !handleCommon(cmd, up) && !handleUicc(cmd, up)) reply({}, QStringLiteral("ERROR"));
            return;
        }
        if (m_els61) {
            if (!handleEls61(cmd, up) && !handleCommon(cmd, up)) reply({}, QStringLiteral("ERROR"));
            return;
        }
        // Recorded answers first; the GNSS engine and anything not recorded use the EC25 handling below.
        if (m_eg91 && (handleEg91(cmd, up) || handleCommon(cmd, up) || handleUicc(cmd, up))) return;
        if (fixed.contains(up)) { reply(fixed.value(up)); return; }

        if (up == QLatin1String("AT+QCSQ")) {
            reply({ QStringLiteral("+QCSQ: \"LTE\",%1,%2,%3,%4").arg(int(m_rssi)).arg(int(m_rsrp)).arg(int((m_sinr + 20) * 5)).arg(int(m_rsrq)) });
            return;
        }
        if (up == QLatin1String("AT+QENG=\"SERVINGCELL\"")) { reply({ servingLine() }); return; }
        if (up == QLatin1String("AT+QENG=\"NEIGHBOURCELL\"")) {
            reply({ QStringLiteral("+QENG: \"neighbourcell intra\",\"LTE\",%1,%2,%3,%4,%5,-20,22,7,30,12,62").arg(m_earfcn).arg(m_pci).arg(int(m_rsrq)).arg(int(m_rsrp)).arg(int(m_rssi)),
                    QStringLiteral("+QENG: \"neighbourcell intra\",\"LTE\",%1,211,-14,%2,-80,-20,16,7,30,12,62").arg(m_earfcn).arg(int(m_rsrp) - 6),
                    QStringLiteral("+QENG: \"neighbourcell inter\",\"LTE\",6300,417,-11,%1,-71,-20,32,0,12,3").arg(int(m_rsrp) + 9),
                    QStringLiteral("+QENG: \"neighbourcell inter\",\"LTE\",1501,114,-13,%1,-82,-20,14,0,0,5").arg(int(m_rsrp) - 3),
                    QStringLiteral("+QENG: \"neighbourcell\",\"WCDMA\",3075,1,32,6,152,-860,-100,28") });
            return;
        }
        if (up == QLatin1String("AT+CEREG?")) { reply({ QStringLiteral("+CEREG: 0,%1").arg(m_cfun == 1 ? 1 : 0) }); return; }
        if (up == QLatin1String("AT+QNWINFO")) { reply({ QStringLiteral("+QNWINFO: \"FDD LTE\",\"00101\",\"LTE BAND %1\",%2").arg(m_band).arg(m_earfcn) }); return; }
        if (up == QLatin1String("AT+QCFG=\"BAND\"")) { reply({ QStringLiteral("+QCFG: \"band\",%1,%2,0x0").arg(m_gwMask, m_lteMask) }); return; }
        if (up.startsWith(QLatin1String("AT+QCFG=\"BAND\","))) {
            const QStringList f = cmd.mid(15).split(u',');
            m_gwMask = f.value(0).toLower();
            m_lteMask = f.value(1).toLower();
            reply({});
            return;
        }
        if (up == QLatin1String("AT+QCFG=\"NWSCANMODE\"")) { reply({ QStringLiteral("+QCFG: \"nwscanmode\",%1").arg(m_scanMode) }); return; }
        if (up.startsWith(QLatin1String("AT+QCFG=\"NWSCANMODE\","))) { m_scanMode = up.mid(21).section(u',', 0, 0).toInt(); reply({}); return; }
        if (up == QLatin1String("AT+QCFG=\"ROAMSERVICE\"")) { reply({ QStringLiteral("+QCFG: \"roamservice\",%1").arg(m_roam) }); return; }
        if (up.startsWith(QLatin1String("AT+QCFG=\"ROAMSERVICE\","))) { m_roam = up.mid(22).section(u',', 0, 0).toInt(); reply({}); return; }
        if (up.startsWith(QLatin1String("AT+QCFG=\""))) { reply({}); return; }
        if (up == QLatin1String("AT+QNWLOCK=\"COMMON/4G\"")) {
            reply({ m_lock.isEmpty() ? QStringLiteral("+QNWLOCK: \"common/4g\",0") : QStringLiteral("+QNWLOCK: \"common/4g\",1,%1").arg(m_lock) });
            return;
        }
        if (up.startsWith(QLatin1String("AT+QNWLOCK=\"COMMON/4G\","))) {
            const QString rest = up.mid(23);
            m_lock = rest == QLatin1String("0") ? QString() : rest.section(u',', 1);
            reply({});
            return;
        }
        if (up == QLatin1String("AT+QTEMP")) {
            reply({ QStringLiteral("+QTEMP: %1,%2,%3").arg(32 + m_tick % 3).arg(29).arg(30 + (m_tick / 7) % 4) });
            return;
        }
        if (up == QLatin1String("AT+QLTS=1")) {
            reply({ QStringLiteral("+QLTS: \"%1+08,0\"").arg(QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyy/MM/dd,HH:mm:ss"))) });
            return;
        }
        if (up == QLatin1String("AT+QGDCNT?")) { reply({ QStringLiteral("+QGDCNT: %1,%2").arg(m_tx).arg(m_rxBytes) }); return; }
        if (up == QLatin1String("AT+QGDCNT=0")) { m_tx = m_rxBytes = 0; reply({}); return; }
        if (up == QLatin1String("AT+QGPS?")) { reply({ QStringLiteral("+QGPS: %1").arg(m_gpsOn ? 1 : 0) }); return; }
        if (up == QLatin1String("AT+QGPS=1")) {
            if (m_gpsOn) { reply({}, QStringLiteral("+CME ERROR: 504")); return; }
            m_gpsOn = true;
            m_gpsSince = QDateTime::currentMSecsSinceEpoch();
            reply({});
            return;
        }
        if (up == QLatin1String("AT+QGPSEND")) {
            if (!m_gpsOn) { reply({}, QStringLiteral("+CME ERROR: 505")); return; }
            m_gpsOn = false;
            reply({});
            return;
        }
        if (up == QLatin1String("AT+QGPSDEL=0")) { reply({}); return; }
        if (up.startsWith(QLatin1String("AT+QGPSCFG="))) { reply({}); return; }
        if (up == QLatin1String("AT+QGPSLOC=2")) {
            if (!hasFix()) { reply({}, QStringLiteral("+CME ERROR: 516")); return; }
            reply({ QStringLiteral("+QGPSLOC: %1,%2,%3,0.8,%4,3,0.00,0.0,0.0,%5,08")
                        .arg(QDateTime::currentDateTimeUtc().toString(QStringLiteral("HHmmss.00")))
                        .arg(m_lat, 0, 'f', 5).arg(m_lon, 0, 'f', 5).arg(35.0, 0, 'f', 1)
                        .arg(QDateTime::currentDateTimeUtc().toString(QStringLiteral("ddMMyy"))) });
            return;
        }
        if (up.startsWith(QLatin1String("AT+QURCCFG="))) { reply({}); return; }
        if (up.startsWith(QLatin1String("AT+QPING="))) {
            static const QRegularExpression re(QStringLiteral("AT\\+QPING=\\d+,\"([^\"]+)\"(?:,(\\d+))?(?:,(\\d+))?"), QRegularExpression::CaseInsensitiveOption);
            const auto m = re.match(cmd);
            const QString host = m.captured(1);
            const int count = m.captured(3).isEmpty() ? 4 : m.captured(3).toInt();
            reply({});
            int minT = 999, maxT = 0, sum = 0;
            for (int i = 0; i < count; ++i) {
                const int t = 40 + QRandomGenerator::global()->bounded(45);
                minT = qMin(minT, t); maxT = qMax(maxT, t); sum += t;
                urcLater(300 + i * 400, QStringLiteral("+QPING: 0,\"%1\",32,%2,255").arg(host == QLatin1String("example.com") ? QStringLiteral("93.184.215.14") : host).arg(t));
            }
            urcLater(400 + count * 400, QStringLiteral("+QPING: 0,%1,%1,0,%2,%3,%4").arg(count).arg(minT).arg(maxT).arg(sum / qMax(1, count)));
            return;
        }
        if (up.startsWith(QLatin1String("AT+QIDNSGIP="))) {
            reply({});
            urcLater(500, QStringLiteral("+QIURC: \"dnsgip\",0,2,600"));
            urcLater(600, QStringLiteral("+QIURC: \"dnsgip\",\"93.184.215.14\""));
            urcLater(650, QStringLiteral("+QIURC: \"dnsgip\",\"2606:2800:21f:cb07:6820:80da:af6b:8b2c\""));
            return;
        }
        if (up.startsWith(QLatin1String("AT+QNTP="))) {
            reply({});
            urcLater(900, QStringLiteral("+QNTP: 0,\"%1+08\"").arg(QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyy/MM/dd,HH:mm:ss"))));
            return;
        }
        if (handleCommon(cmd, up) || handleUicc(cmd, up)) return;
        reply({}, QStringLiteral("ERROR"));
    }

    // ---- Nordic nRF9151. SLM adds application commands; AT Client rejects them.
    void handleNordic(const QString &cmd, const QString &up)
    {
        if (m_sm && up == QLatin1String("AT#XCMUX?")) { reply({ "#XCMUX: 1,2" }); return; }
        if (m_sm && up == QLatin1String("AT#XCMUX=1")) { reply({}); m_cmuxMode = true; m_cmuxDecoder.reset(); return; }
        const QString gps = m_sm ? QStringLiteral("AT#XGNSS") : QStringLiteral("AT#XGPS");
        const QString gpsPrefix = m_sm ? QStringLiteral("#XGNSS") : QStringLiteral("#XGPS");
        if (up == QLatin1String("AT%XSIM=1")) { m_simNotifications = true; reply({}); return; }
        if (up == QLatin1String("AT%XSIM?")) { reply({ QStringLiteral("%XSIM: %1").arg(m_simInitialized ? 1 : 0) }); return; }
        if (up.startsWith(QLatin1String("AT+CFUN="))) {
            const int fun = up.mid(8).toInt();
            const bool wasInitialized = m_simInitialized;
            if (fun == 0 || fun == 4) { m_simInitialized = false; m_lteActive = false; m_gnssActive = false; }
            else if (fun == 1) { m_simInitialized = true; m_lteActive = true; m_gnssActive = true; }
            else if (fun == 21) { m_simInitialized = true; m_lteActive = true; }
            else if (fun == 31) m_gnssActive = true;
            else if (fun == 41 && !m_simInitialized) {
                // Initialization completes after OK, as on the Thingy hardware.
                QTimer::singleShot(150, this, [this] {
                    if (m_cfun == 0 || m_cfun == 4) return;
                    m_simInitialized = true;
                    if (m_simNotifications) send(QStringLiteral("\r\n%XSIM: 1\r\n"));
                });
            }
            else if (fun == 30) m_gnssActive = false;
            else if (fun == 40) m_simInitialized = false;
            m_cfun = fun;
            reply({});
            if (m_simNotifications && wasInitialized != m_simInitialized)
                urcLater(30, QStringLiteral("%XSIM: %1").arg(m_simInitialized ? 1 : 0));
            return;
        }
        if (!m_simInitialized && (up == QLatin1String("AT+CPIN?") || up.startsWith(QLatin1String("AT+CPINR"))
            || up == QLatin1String("AT+CIMI") || up == QLatin1String("AT+CNUM") || up == QLatin1String("AT%XICCID")
            || up.startsWith(QLatin1String("AT+CLCK")) || up.startsWith(QLatin1String("AT+CRSM")))) {
            reply({}, QStringLiteral("ERROR")); return;
        }
        static const QHash<QString, QStringList> fixed = {
            // Like mfw 2.0.4: numeric CMEE only, +CPINR per code.
            { "AT", {} }, { "AT+CMEE=1", {} }, { "AT+CGMI", { "Nordic Semiconductor ASA" } },
            { "AT+CGMM", { "nRF9151" } }, { "AT+CGMR", { "mfw_nrf91x1_2.0.4" } },
            { "AT+CGSN=1", { "+CGSN: \"356938035643809\"" } },
            { "AT%HWVERSION", { "%HWVERSION: nRF9151 LACA A1" } },
            { "AT%XMODEMUUID", { "%XMODEMUUID: 00000000-0000-0000-0000-000000000001" } },
            { "AT+CPIN?", { "+CPIN: READY" } }, { "AT+CLCK=\"SC\",2", { "+CLCK: 0" } },
            { "AT+CIMI", { "001010123456789" } }, { "AT+CNUM", {} },
            { "AT+CPINR=\"SIM PIN\"", { "+CPINR: \"SIM PIN\",3" } }, { "AT+CPINR=\"SIM PUK\"", { "+CPINR: \"SIM PUK\",10" } },
            { "AT%XICCID", { "%XICCID: 8988211000000000001" } },
            { "AT+CRSM=176,28486,0,0,17", { "+CRSM: 144,0,\"0053696D4E6574FFFFFFFFFFFFFFFFFFFF\"" } },
            { "AT+CSCON?", { "+CSCON: 0,0" } },
            { "AT+CGDCONT?", { "+CGDCONT: 0,\"IPV4V6\",\"internet\",\"\",0,0" } },
            { "AT+CGPADDR", { "+CGPADDR: 0,\"10.64.12.34\"" } },
            { "AT+CGCONTRDP", { "+CGCONTRDP: 0,5,\"internet\",\"10.64.12.34\",,\"8.8.8.8\",\"8.8.4.4\"" } },
            { "AT%XDATAPRFL?", { "%XDATAPRFL: 0" } }, { "AT%XVBAT", { "%XVBAT: 3810" } },
            { "AT%XCONNSTAT?", { "%XCONNSTAT: 0,0,45,60,708,650" } },
            { "AT+CEDRXRDP", { "+CEDRXRDP: 4,\"0010\",\"0010\",\"0000\"" } }
        };
        if (fixed.contains(up)) { reply(fixed.value(up)); return; }
        if (up == QLatin1String("AT%XSYSTEMMODE?")) { reply({ "%XSYSTEMMODE: " + m_systemMode }); return; }
        if (up.startsWith(QLatin1String("AT%XSYSTEMMODE="))) {
            if (m_cfun != 0 && m_cfun != 4) { reply({}, "+CME ERROR: 518"); return; }
            m_systemMode = cmd.section(u'=', 1); reply({}); return;
        }
        if (up == QLatin1String("AT%XBANDLOCK?")) {
            reply({ QStringLiteral("%XBANDLOCK: \"%1\",\"%2\",\"\"").arg(m_permanentBand, m_runtimeBand) }); return;
        }
        if (up.startsWith(QLatin1String("AT%XBANDLOCK=2,"))) {
            if (m_rejectBands || (m_cfun != 0 && m_cfun != 4)) { reply({}, "+CME ERROR: 518"); return; }
            m_runtimeBand = cmd.section(u'"', 1, 1); reply({}); return;
        }
        if (up == QLatin1String("AT%XMONITOR")) {
            if (!m_lteActive) { reply({ "%XMONITOR: 0" }); return; }
            reply({ QStringLiteral("%XMONITOR: 1,\"SimNet\",\"SimNet\",\"00101\",\"1A2B\",%1,3,\"01A2B301\",114,1501,%2,%3,\"0010\",\"00000101\",\"00100001\",\"00000000\"")
                .arg(m_systemMode.startsWith(QLatin1String("0,1")) ? 9 : 7).arg(int(m_rsrp) + 141).arg(int(m_sinr) + 25) }); return;
        }
        if (up == QLatin1String("AT%CONEVAL")) {
            if (!m_lteActive) { reply({ "%CONEVAL: 6" }); return; } // not registered
            reply({ QStringLiteral("%CONEVAL: 0,0,7,%1,%2,%3,\"01A2B301\",\"00101\",114,1501,3,0,0,-1,1,1,%4")
                .arg(int(m_rsrp) + 141).arg(int((m_rsrq + 20) * 2)).arg(int(m_sinr) + 25).arg(int(-m_rsrp) + 15) }); return;
        }
        if (up == QLatin1String("AT+CESQ")) {
            reply({ m_lteActive ? QStringLiteral("+CESQ: 99,99,255,255,%1,%2").arg(int((m_rsrq + 20) * 2)).arg(int(m_rsrp) + 141)
                                  : QStringLiteral("+CESQ: 99,99,255,255,255,255") }); return;
        }
        if (up == QLatin1String("AT%NCELLMEAS")) {
            reply({});
            urcLater(150, m_lteActive ? QStringLiteral("%NCELLMEAS: 0,\"01A2B301\",\"00101\",\"1A2B\",65535,1501,114,40,18,10000,1501,211,35,16,0,6300,417,45,20,184,0")
                                     : QStringLiteral("%NCELLMEAS: 1")); return;
        }
        if (up == QLatin1String("AT+CEREG?")) { reply({ QStringLiteral("+CEREG: 0,%1").arg(m_lteActive ? 1 : 0) }); return; }
        if (up == QLatin1String("AT+COPS?")) { reply({ "+COPS: 0,0,\"SimNet\",7" }); return; }
        if (up == QLatin1String("AT%XTEMP?")) { reply({ QStringLiteral("%XTEMP: %1").arg(temperature()) }); return; }
        if (up == QLatin1String("AT+CPSMS?")) { reply({ "+CPSMS: " + m_psm }); return; }
        if (up == QLatin1String("AT%XCONNSTAT=0") || up == QLatin1String("AT%XCONNSTAT=1")) { reply({}); return; }
        if (up.startsWith(QLatin1String("AT+CPSMS="))) { m_psm = cmd.mid(9); reply({}); return; }
        if (up == QLatin1String("AT+CEDRXS?")) { reply({ "+CEDRXS: " + m_edrx }); return; }
        if (up.startsWith(QLatin1String("AT+CEDRXS="))) { m_edrx = cmd.mid(10); reply({}); return; }
        if (up == QLatin1String("AT+CGACT?")) { reply({ QStringLiteral("+CGACT: 0,%1").arg(m_contextActive ? 1 : 0) }); return; }
        if (up.startsWith(QLatin1String("AT+CGACT="))) { m_contextActive = up.mid(9).startsWith(u'1'); reply({}); return; }
        if (m_slm && !m_sm && up == QLatin1String("AT#XSLMVER")) { reply({ "#XSLMVER: \"2.3.0\",\"2.3.0\"" }); return; }
        if (m_sm && up == QLatin1String("AT#XSMVER")) { reply({ "#XSMVER: \"1.0.0\",\"3.3.0\"" }); return; }
        if (m_slm && up == QLatin1String("AT#XCLAC")) { reply({ m_sm ? "AT#XSMVER" : "AT#XSLMVER", gps, gps + "DEL", "AT#XPING", "AT#XGETADDRINFO", "AT#XRESET" }); return; }
        if (m_slm && up == gps + u'?') { reply({ gpsPrefix + QStringLiteral(": %1,%2").arg(m_gnssActive ? 1 : 0).arg(m_gpsOn ? 1 : 0) }); return; }
        if (m_slm && up == gps + "=0") { m_gpsOn = false; reply({ gpsPrefix + ": 1,0" }); return; }
        if (m_slm && up == gps + "=1,0,1") {
            if (m_gpsOn || !m_gnssActive || m_systemMode.section(u',', 2, 2) != QLatin1String("1")) { reply({}, "ERROR"); return; }
            m_gpsOn = true; m_gpsSince = QDateTime::currentMSecsSinceEpoch(); reply({ gpsPrefix + ": 1,1" }); return;
        }
        if (m_slm && up == gps + "DEL=383") { reply({}); return; }
        if (m_slm && up.startsWith(QLatin1String("AT#XPING="))) {
            const int count = cmd.section(u',', 3, 3).toInt(); reply({});
            for (int i = 0; i < count; ++i) urcLater(100 + i * 70, "#XPING: 0.040 seconds");
            urcLater(150 + count * 70, "#XPING: average 0.040 seconds"); return;
        }
        if (m_slm && up.startsWith(QLatin1String("AT#XGETADDRINFO="))) { reply({ "#XGETADDRINFO: \"93.184.215.14\"" }); return; }
        if (handleCommon(cmd, up) || handleUicc(cmd, up)) return;
        reply({}, QStringLiteral("ERROR")); // ATI/ATE0 are deliberately unsupported.
    }

    // ---- 3GPP commands shared by the simulators
    bool handleCommon(const QString &cmd, const QString &up)
    {
        if (up == QLatin1String("AT")) { reply({}); return true; }
        if (up == QLatin1String("AT+CSQ")) { reply({ QStringLiteral("+CSQ: %1,99").arg(qBound(0, int((m_rssi + 113) / 2), 31)) }); return true; }
        if (up == QLatin1String("AT+CFUN?")) { reply({ QStringLiteral("+CFUN: %1").arg(m_cfun) }); return true; }
        if (up.startsWith(QLatin1String("AT+CFUN="))) {
            const QString v = up.mid(8);
            if (v.startsWith(QLatin1String("1,1"))) { reply({}); urcLater(1500, QStringLiteral("RDY")); return true; }
            m_cfun = v.toInt();
            reply({});
            return true;
        }
        if (up == QLatin1String("AT+CCLK?")) {
            reply({ QStringLiteral("+CCLK: \"%1+08\"").arg(QDateTime::currentDateTime().toString(QStringLiteral("yy/MM/dd,HH:mm:ss"))) });
            return true;
        }
        if (up == QLatin1String("AT+COPS=?")) {
            QTimer::singleShot(3000, this, [this] {
                reply({ QStringLiteral("+COPS: (2,\"SimNet\",\"SimNet\",\"00101\",7),(1,\"Other Mobile\",\"Other\",\"00102\",7),(3,\"Forbidden\",\"Forb\",\"00103\",2),,(0-4),(0-2)") });
            });
            return true;
        }
        if (up.startsWith(QLatin1String("AT+COPS="))) { reply({}); return true; }
        if (up.startsWith(QLatin1String("AT+CPIN=\""))) {
            if (cmd.contains(QLatin1String("\"0000\""))) reply({}, QStringLiteral("+CME ERROR: 16"));
            else reply({});
            return true;
        }
        if (up.startsWith(QLatin1String("AT+CLCK=\"SC\",")) || up.startsWith(QLatin1String("AT+CPWD="))) { reply({}); return true; }
        if (up.startsWith(QLatin1String("AT+CGDCONT="))) { reply({}); return true; }
        return false;
    }

    // ---- Sierra WP7607
    QStringList gstatusLines() const
    {
        auto pad = [](const QString &s, int w) { return s.leftJustified(w); };
        return {
            QStringLiteral("!GSTATUS: "),
            QStringLiteral("Current Time:  %1\t\tTemperature: %2").arg(m_tick + 120).arg(temperature()),
            QStringLiteral("Modem Mitigate Level: 0\t\tModemProc Mitigate Level: 0\t"),
            QStringLiteral("Reset Counter: 1\t\tMode:        %1").arg(pad(m_cfun == 1 ? QStringLiteral("ONLINE") : QStringLiteral("LOW POWER"), 15)),
            QStringLiteral("System mode:   LTE        \tPS state:    Attached     "),
            QStringLiteral("LTE band:      B%1     \t\tLTE bw:      15 MHz  ").arg(m_band),
            QStringLiteral("LTE Rx chan:   %1\t\tLTE Tx chan: %2").arg(m_earfcn).arg(m_earfcn + 18000),
            QStringLiteral("LTE CA state:  INACTIVE    "),
            QStringLiteral("EMM state:     Registered     \tNormal Service "),
            QStringLiteral("RRC state:     %1").arg(pad(m_tick % 20 < 6 ? QStringLiteral("RRC Connected") : QStringLiteral("RRC Idle"), 15)),
            QStringLiteral("PCC RxM RSSI:  %1\t\tRSRP (dBm):  %2").arg(int(m_rssi)).arg(int(m_rsrp)),
            QStringLiteral("PCC RxD RSSI:  %1\t\tRSRP (dBm):  %2").arg(int(m_rssi) - 5).arg(int(m_rsrp) - 3),
            QStringLiteral("Tx Power:      --\t\tTAC:         1A2B (6699)"),
            QStringLiteral("RSRQ (dB):     %1\t\tCell ID:     %2 (%3)").arg(int(m_rsrq)).arg(m_ci.rightJustified(8, u'0')).arg(m_ci.toUInt(nullptr, 16)),
            QStringLiteral("SINR (dB):     %1").arg(m_sinr, 4, 'f', 1),
        };
    }

    int temperature() const { return 31 + m_tick % 3 + (m_tick / 7) % 4; }

    QStringList bandRow(const QString &index) const
    {
        // The current preset as AT!BAND? prints it (with a comma after the name).
        const QStringList presets = m_transcript.value(QStringLiteral("AT!BAND=?")).lines;
        for (const QString &l : presets) {
            if (!l.startsWith(index + u',')) continue;
            const QString name = l.mid(3, 30).trimmed();
            const QStringList masks = l.mid(33).split(u' ', Qt::SkipEmptyParts);
            // AT!BAND? lists TDS before L Band Mask 2.
            return { QStringLiteral("Index, Name,                        GW Band Mask     L Band Mask 1    TDS Band Mask    L Band Mask 2"),
                     QStringLiteral("%1, %2 %3 %4 %5 %6").arg(index, (name + u',').leftJustified(30), masks.value(0), masks.value(1),
                                                              masks.value(3), masks.value(2)) };
        }
        return {};
    }

    bool handleWp76(const QString &cmd, const QString &up)
    {
        if (up.startsWith(QLatin1String("AT!ENTERCND="))) { reply({}); return true; }
        if (up == QLatin1String("AT!GSTATUS?")) { reply(gstatusLines()); return true; }
        if (up == QLatin1String("AT!PCTEMP?")) {
            reply({ QStringLiteral("Temp state: Normal"), QStringLiteral("Temperature: %1.00 degC").arg(temperature()) });
            return true;
        }
        if (up == QLatin1String("AT!SELRAT?")) {
            for (const QString &l : m_transcript.value(QStringLiteral("AT!SELRAT=?")).lines)
                if (l.startsWith(m_selrat + u',')) { reply({ QStringLiteral("!SELRAT: ") + l }); return true; }
            reply({}, QStringLiteral("ERROR"));
            return true;
        }
        if (up.startsWith(QLatin1String("AT!SELRAT="))) {
            const QString v = up.mid(10).trimmed();
            for (const QString &l : m_transcript.value(QStringLiteral("AT!SELRAT=?")).lines)
                if (v.size() == 2 && l.startsWith(v + u',')) { m_selrat = v; reply({}); return true; }
            if (v != QLatin1String("?")) { reply({}, QStringLiteral("ERROR")); return true; }
            return false;
        }
        if (up == QLatin1String("AT!BAND?")) { reply(bandRow(m_bandPreset)); return true; }
        if (up.startsWith(QLatin1String("AT!BAND=")) && up != QLatin1String("AT!BAND=?")) {
            const QString v = up.mid(8).trimmed();
            if (bandRow(v).isEmpty()) { reply({}, QStringLiteral("ERROR")); return true; }
            m_bandPreset = v;
            reply({});
            return true;
        }
        if (up == QLatin1String("AT!RESET")) {
            reply({});
            m_gpsOn = false;
            return true;
        }
        if (up.startsWith(QLatin1String("AT!GPSTRACK="))) {
            if (m_gpsOn) { reply({}, QStringLiteral("ERROR")); return true; }
            m_gpsOn = true;
            m_gpsSince = QDateTime::currentMSecsSinceEpoch();
            reply({});
            return true;
        }
        if (up.startsWith(QLatin1String("AT!GPSEND="))) { m_gpsOn = false; m_gpsEnded = true; reply({}); return true; }
        if (up.startsWith(QLatin1String("AT!GPSCLRASSIST=")) && up != QLatin1String("AT!GPSCLRASSIST=?")) { reply({}); return true; }
        if (up.startsWith(QLatin1String("AT!GPSAUTOSTART=")) && up != QLatin1String("AT!GPSAUTOSTART=?")) {
            m_autostart = up.mid(16).section(u',', 0, 0).toInt();
            reply({});
            return true;
        }
        if (up == QLatin1String("AT!GPSAUTOSTART?")) {
            QStringList l = m_transcript.value(up).lines;
            if (!l.isEmpty()) l[0] = QStringLiteral("function:  %1").arg(m_autostart);
            reply(l);
            return true;
        }
        if (up == QLatin1String("AT!GPSSTATUS?")) {
            const QString now = QDateTime::currentDateTime().toString(QStringLiteral("yyyy MM dd %1 HH:mm:ss"))
                                    .arg(QDateTime::currentDateTime().date().dayOfWeek() % 7);
            const QString session = m_gpsOn ? QStringLiteral("ACTIVE") : m_gpsEnded ? QStringLiteral("FAIL,  FAILCODE = 9") : QStringLiteral("NONE");
            const QString last = hasFix() ? QStringLiteral("GOOD") : m_gpsEnded ? QStringLiteral("FAIL,  FAILCODE = 9") : QStringLiteral("NONE");
            reply({ QStringLiteral("Current time: ") + now,
                    now + QStringLiteral(" Last Fix Status    = ") + last,
                    now + QStringLiteral(" Fix Session Status = ") + session,
                    QStringLiteral("No TTFF available") });
            return true;
        }
        if (up == QLatin1String("AT!GPSLOC?")) {
            if (!hasFix()) { reply({ QStringLiteral("Not Available") }); return true; }
            reply({ QStringLiteral("Lat: %1 Deg").arg(m_lat, 0, 'f', 6), QStringLiteral("Lon: %1 Deg").arg(m_lon, 0, 'f', 6),
                    QStringLiteral("Time: %1").arg(QDateTime::currentDateTimeUtc().toString(Qt::ISODate)), QStringLiteral("3D Fix") });
            return true;
        }
        // Live answers from handleCommon() take precedence over the recording.
        static const QStringList live = { QStringLiteral("AT+CCLK?"), QStringLiteral("AT+CFUN?"), QStringLiteral("AT+CSQ") };
        if (live.contains(up)) return false;
        const auto it = m_transcript.constFind(up);
        if (it == m_transcript.cend()) return false;
        reply(it->lines, it->final);
        Q_UNUSED(cmd);
        return true;
    }

    // ---- Quectel EG91-E (recorded answers in eg91.at)
    bool handleEg91(const QString &cmd, const QString &up)
    {
        Q_UNUSED(cmd);
        if (up == QLatin1String("AT+CMEE=2")) { reply({}); return true; }
        // Settings are accepted but not kept; the recording stays as captured.
        if ((up.startsWith(QLatin1String("AT+QCFG=\"")) && up.contains(u','))
            || up.startsWith(QLatin1String("AT+QURCCFG=")) || up.startsWith(QLatin1String("AT+QNWLOCK=\"COMMON/4G\","))) {
            reply({});
            return true;
        }
        // The engine switch is live, as on the module (which answers AT+QGPS without a receiver).
        if (up.startsWith(QLatin1String("AT+QGPS"))) return false;
        // Live answers from handleCommon() take precedence over the recording.
        static const QStringList live = { QStringLiteral("AT+CCLK?"), QStringLiteral("AT+CFUN?"), QStringLiteral("AT+CSQ") };
        if (live.contains(up)) return false;
        const auto it = m_transcript.constFind(up);
        if (it == m_transcript.cend()) return false;
        reply(it->lines, it->final);
        return true;
    }

    // ---- Cinterion ELS61-E R2 (recorded answers in els61.at)
    bool handleEls61(const QString &cmd, const QString &up)
    {
        if (up == QLatin1String("AT+CMEE=2")) { reply({}); return true; }
        if (up == QLatin1String("AT^SMONI")) {
            reply({ QStringLiteral("^SMONI: 4G,%1,%2,20,20,FDD,001,01,1A2B,1A2B304,114,28,%3,%4,NOCONN")
                        .arg(m_earfcn).arg(m_band).arg(int(m_rsrp)).arg(m_rsrq, 0, 'f', 1) });
            return true;
        }
        // The module's ping/DNS need an internet connection profile (AT^SICS); a
        // fresh module has none and answers like this (seen on the real ELS61).
        if (up == QLatin1String("AT^SICS?")) {
            QStringList out;
            for (int id = 0; id < 6; ++id) {
                if (!m_sicsType.contains(id)) { out << QStringLiteral("^SICS: %1,\"conType\",\"\"").arg(id); continue; }
                out << QStringLiteral("^SICS: %1,\"conType\",\"%2\"").arg(id).arg(m_sicsType.value(id));
                if (m_sicsApn.contains(id)) out << QStringLiteral("^SICS: %1,\"apn\",\"%2\"").arg(id).arg(m_sicsApn.value(id));
            }
            reply(out);
            return true;
        }
        if (up == QLatin1String("AT^SICI?")) {
            if (m_sicsType.isEmpty()) { reply({}); return true; }
            const bool upNow = QDateTime::currentMSecsSinceEpoch() < m_sicsUpUntil;
            reply({ upNow ? QStringLiteral("^SICI: 0,2,0,\"10.64.12.34\"") : QStringLiteral("^SICI: 0,0,0,\"0.0.0.0\"") });
            return true;
        }
        if (up.startsWith(QLatin1String("AT^SICS=")) && !up.endsWith(u'?')) {
            const QStringList f = cmd.mid(8).split(u',');
            bool ok = false;
            const int id = f.value(0).toInt(&ok);
            if (!ok || id < 0 || id > 5 || f.size() < 3) { reply({}, QStringLiteral("+CME ERROR: invalid index")); return true; }
            const QString tag = f.value(1).trimmed().toLower();
            const QString value = QStringList(f.mid(2)).join(u',').remove(u'"').trimmed();
            if (tag == QLatin1String("contype") && value.compare(QLatin1String("none"), Qt::CaseInsensitive) == 0) {
                m_sicsType.remove(id); m_sicsApn.remove(id);
            } else if (QDateTime::currentMSecsSinceEpoch() < m_sicsUpUntil) {
                reply({}, QStringLiteral("+CME ERROR: operation not allowed")); return true;
            } else if (tag == QLatin1String("contype")) {
                if (value.isEmpty()) { reply({}, QStringLiteral("+CME ERROR: invalid index")); return true; }
                m_sicsType.insert(id, value);
            } else if (tag == QLatin1String("apn")) {
                m_sicsApn.insert(id, value);
            }
            reply({});
            return true;
        }
        // Behaviour recorded on the real module: profiles 0-5 start unconfigured
        // (conType ""), AT^SISX needs a configured one, an IP literal must not be
        // quoted, and a profile's connection closes ~20 s after its last use.
        if (up.startsWith(QLatin1String("AT^SISX=")) && up != QLatin1String("AT^SISX=?")) {
            const QStringList f = cmd.mid(8).split(u',');
            bool ok = false;
            const int id = f.value(1).toInt(&ok);
            const QString service = f.value(0).trimmed();
            if (!ok || !m_sicsType.contains(id)) { reply({}, QStringLiteral("+CME ERROR: invalid index")); return true; }
            const QString target = f.value(2).trimmed();
            const bool quoted = target.startsWith(u'"');
            const QString host = QString(target).remove(u'"');
            static const QRegularExpression ipLiteral(QStringLiteral("^\\d+\\.\\d+\\.\\d+\\.\\d+$"));
            const bool literal = ipLiteral.match(host).hasMatch();
            if (service.compare(QLatin1String("Ping"), Qt::CaseInsensitive) == 0) {
                const int count = f.value(3).toInt();
                if (count < 1 || count > 30) { reply({}, QStringLiteral("+CME ERROR: invalid index")); return true; }
                if (quoted && literal) { reply({}, QStringLiteral("+CME ERROR: resolve host name failure")); return true; }
                const QString addr = literal ? host : QStringLiteral("93.184.215.14");
                QStringList out;
                int lo = 999, hi = 0, sum = 0;
                for (int i = 0; i < count; ++i) {
                    const int ms = 60 + QRandomGenerator::global()->bounded(40);
                    lo = qMin(lo, ms); hi = qMax(hi, ms); sum += ms;
                    out << QStringLiteral("^SISX: \"Ping\", 1, %1, \"%2\", %3").arg(id).arg(addr).arg(ms);
                }
                out << QStringLiteral("^SISX: \"Ping\", 2, %1, %2, %2, 0, 0").arg(id).arg(count)
                    << QStringLiteral("^SISX: \"Ping\", 3, %1, %2, %3, %4").arg(id).arg(lo).arg(hi).arg(sum / count);
                m_sicsUpUntil = QDateTime::currentMSecsSinceEpoch() + 20000;
                reply(out);
                return true;
            }
            if (service.compare(QLatin1String("HostByName"), Qt::CaseInsensitive) == 0) {
                m_sicsUpUntil = QDateTime::currentMSecsSinceEpoch() + 20000;
                reply({ QStringLiteral("^SISX: \"HostByName\", \"93.184.215.14\"") });
                return true;
            }
            reply({}, QStringLiteral("+CME ERROR: invalid index"));
            return true;
        }
        // Temperature only after AT^SCTM=0,1 (qmodem's init command).
        if (up == QLatin1String("AT^SCTM=0,1")) { m_tempCtrl = true; reply({}); return true; }
        if (up == QLatin1String("AT^SCTM?")) {
            reply({ m_tempCtrl ? QStringLiteral("^SCTM: 0,0,%1").arg(temperature()) : QStringLiteral("^SCTM: 0,0") });
            return true;
        }
        if (up.startsWith(QLatin1String("AT^SXRAT=")) && up != QLatin1String("AT^SXRAT=?")) {
            m_selrat = up.mid(9).section(u',', 0, 0);
            reply({});
            return true;
        }
        if (up == QLatin1String("AT^SXRAT?")) { reply({ QStringLiteral("^SXRAT: %1,3,2").arg(m_selrat == QLatin1String("00") ? QStringLiteral("6") : m_selrat) }); return true; }
        if (up.startsWith(QLatin1String("AT^SCFG=\"RADIO/BAND/4G\","))) {
            m_els61LteMask = up.section(u',', 1).remove(u'"').toUInt(nullptr, 16);
            reply({});
            return true;
        }
        if (up == QLatin1String("AT^SCFG=\"RADIO/BAND/4G\"")) {
            reply({ QStringLiteral("^SCFG: \"Radio/Band/4G\",\"0x%1\"").arg(m_els61LteMask, 8, 16, QLatin1Char('0')).toUpper().replace(QLatin1String("0X"), QLatin1String("0x")) });
            return true;
        }
        // eUICC: +CCHO hands out an opaque session id, and STORE DATA answers a
        // bare 9000 with the response kept for GET RESPONSE (no 61xx).
        if (up.startsWith(QLatin1String("AT+CCHO="))) {
            if (!up.contains(QLatin1String("A0000005591010FFFFFFFF8900000100"))) { reply({}, QStringLiteral("+CME ERROR: 3")); return true; }
            m_channels.insert(257);
            reply({ QStringLiteral("+CCHO: 257") });
            return true;
        }
        if (up.startsWith(QLatin1String("AT+CCHC="))) {
            if (m_channels.remove(up.mid(8).toInt())) reply({});
            else reply({}, QStringLiteral("+CME ERROR: Unknown"));
            return true;
        }
        if (up.startsWith(QLatin1String("AT+CGLA="))) {
            const QStringList f = cmd.mid(8).split(u',');
            const QString apdu = f.value(2).remove(u'"').toUpper();
            if (!m_channels.contains(f.value(0).toInt())) { reply({}, QStringLiteral("+CME ERROR: Unknown")); return true; }
            if (apdu.mid(2, 2) == QLatin1String("C0")) {
                const QString hex = nextChunk(apdu.mid(8, 2).toInt(nullptr, 16));
                reply({ QStringLiteral("+CGLA: %1,\"%2\"").arg(hex.size()).arg(hex) });
                return true;
            }
            const QByteArray response = es10Response(apdu);
            if (response.isEmpty()) { reply({ QStringLiteral("+CGLA: 4,\"6D00\"") }); return true; }
            m_pending = response;
            reply({ QStringLiteral("+CGLA: 4,\"9000\"") });
            return true;
        }
        static const QStringList live = { QStringLiteral("AT+CCLK?"), QStringLiteral("AT+CFUN?"), QStringLiteral("AT+CSQ") };
        if (live.contains(up)) return false;
        const auto it = m_transcript.constFind(up);
        if (it == m_transcript.cend()) return false;
        reply(it->lines, it->final);
        return true;
    }

    // ---- eUICC: ISD-R on logical channels with chunked GET RESPONSE
    bool handleUicc(const QString &cmd, const QString &up)
    {
        if (up.startsWith(QLatin1String("AT+CCHO="))) {
            if (!up.contains(QLatin1String("A0000005591010FFFFFFFF8900000100"))) { reply({}, QStringLiteral("+CME ERROR: 3")); return true; }
            const int ch = m_nextChannel++;
            m_channels.insert(ch);
            reply({ QStringLiteral("+CCHO: %1").arg(ch) });
            return true;
        }
        if (up.startsWith(QLatin1String("AT+CCHC="))) {
            const int ch = up.mid(8).toInt();
            if (m_channels.remove(ch)) reply({});
            else reply({}, QStringLiteral("ERROR"));
            return true;
        }
        if (up.startsWith(QLatin1String("AT+CSIM="))) return handleCsim(cmd);
        if (!up.startsWith(QLatin1String("AT+CGLA="))) return false;
        const QStringList f = cmd.mid(8).split(u',');
        const int ch = f.value(0).toInt();
        const QString apdu = f.value(2).remove(u'"').toUpper();
        if (!m_channels.contains(ch)) { reply({}, QStringLiteral("+CME ERROR: 3")); return true; }

        QByteArray response = es10Response(apdu);
        // GET RESPONSE in any class (the Kigen SDK sends 81C0… on channel 1).
        if (apdu.mid(2, 6) == QLatin1String("C00000")) {
            const QString hex = nextChunk(apdu.mid(8, 2).toInt(nullptr, 16));
            reply({ QStringLiteral("+CGLA: %1,\"%2\"").arg(hex.size()).arg(hex) });
            return true;
        }
        if (response.isEmpty()) {
            reply({ QStringLiteral("+CGLA: 4,\"6D00\"") });
            return true;
        }
        m_pending = response;
        const QString sw = QStringLiteral("61%1").arg(qMin(255, int(m_pending.size())), 2, 16, QLatin1Char('0')).toUpper();
        reply({ QStringLiteral("+CGLA: 4,\"%1\"").arg(sw) });
        return true;
    }

    // Next GET RESPONSE chunk of m_pending as hex + status word.
    QString nextChunk(int le)
    {
        const int take = qMin(le == 0 ? 256 : le, int(m_pending.size()));
        const QByteArray part = m_pending.left(take);
        m_pending.remove(0, take);
        const QString sw = m_pending.isEmpty() ? QStringLiteral("9000")
                                               : QStringLiteral("61%1").arg(qMin(255, int(m_pending.size())), 2, 16, QLatin1Char('0')).toUpper();
        return QString::fromLatin1(part.toHex()).toUpper() + sw;
    }

    // AT+CSIM: MANAGE CHANNEL, SELECT ISD-R and STORE DATA with the channel
    // in the class byte (WP7607 has no AT+CCHO/AT+CGLA).
    bool handleCsim(const QString &cmd)
    {
        static const QRegularExpression re(QStringLiteral("^AT\\+CSIM=(\\d+),\"([0-9A-Fa-f]+)\"$"), QRegularExpression::CaseInsensitiveOption);
        const auto m = re.match(cmd.trimmed());
        if (!m.hasMatch() || m.captured(1).toInt() != m.captured(2).size()) { reply({}, QStringLiteral("ERROR")); return true; }
        const QString apdu = m.captured(2).toUpper();
        auto answer = [this](const QString &hex) { reply({ QStringLiteral("+CSIM: %1,\"%2\"").arg(hex.size()).arg(hex) }); };
        const int cla = apdu.left(2).toInt(nullptr, 16);
        const int ch = cla & 0x03;
        const QString ins = apdu.mid(2, 2);
        if (ins == QLatin1String("70")) {
            if (apdu.mid(4, 2) == QLatin1String("00")) {
                const int n = m_nextChannel++;
                m_channels.insert(n);
                answer(QStringLiteral("%1").arg(n, 2, 10, QLatin1Char('0')) + QStringLiteral("9000"));
            } else {
                answer(m_channels.remove(apdu.mid(6, 2).toInt(nullptr, 16)) ? QStringLiteral("9000") : QStringLiteral("6881"));
            }
            return true;
        }
        if (ch != 0 && !m_channels.contains(ch)) { answer(QStringLiteral("6881")); return true; }
        if (ins == QLatin1String("A4")) {
            if (!apdu.contains(QLatin1String("A0000005591010FFFFFFFF8900000100"))) { answer(QStringLiteral("6A82")); return true; }
            m_pending = QByteArray::fromHex("6F108410A0000005591010FFFFFFFF8900000100");
            answer(QStringLiteral("61%1").arg(int(m_pending.size()), 2, 16, QLatin1Char('0')).toUpper());
            return true;
        }
        if (ins == QLatin1String("C0")) { answer(nextChunk(apdu.mid(8, 2).toInt(nullptr, 16))); return true; }
        // ES10 requests are built with CLA 80; compare without the channel bits.
        const QByteArray response = es10Response(QStringLiteral("80") + apdu.mid(2));
        if (response.isEmpty()) { answer(QStringLiteral("6D00")); return true; }
        m_pending = response;
        answer(QStringLiteral("61%1").arg(qMin(255, int(m_pending.size())), 2, 16, QLatin1Char('0')).toUpper());
        return true;
    }

    QByteArray es10Response(const QString &command) const
    {
        // Match the STORE DATA without its channel bits and Le (the Kigen SDK
        // sends 81E29100…00 through the eSIM bridge).
        QString apdu = command;
        if (apdu.size() >= 10) {
            const int lc = apdu.mid(8, 2).toInt(nullptr, 16);
            apdu = QStringLiteral("80") + apdu.mid(2, 8 + 2 * lc);
        }
        QByteArray response;
        if (apdu == QLatin1String("80E2910006BF3E035C015A")) {
            response = tlv(QByteArray::fromHex("BF3E"), tlv(QByteArray::fromHex("5A"), QByteArray::fromHex("89049032123451234512345678901235")));
        } else if (apdu == QLatin1String("80E2910003BF2D00")) {
            auto profile = [](const QString &iccid, bool enabled, const QByteArray &nick, const QByteArray &provider,
                              const QByteArray &name, int cls, bool fallback = false) {
                QByteArray p;
                p += tlv(QByteArray::fromHex("5A"), bcdSwap(iccid));
                p += tlv(QByteArray::fromHex("4F"), QByteArray::fromHex("A0000005591010FFFFFFFF8900001000"));
                p += tlv(QByteArray::fromHex("9F70"), QByteArray(1, char(enabled ? 1 : 0)));
                if (!nick.isEmpty()) p += tlv(QByteArray::fromHex("90"), nick);
                p += tlv(QByteArray::fromHex("91"), provider);
                p += tlv(QByteArray::fromHex("92"), name);
                p += tlv(QByteArray::fromHex("95"), QByteArray(1, char(cls)));
                if (fallback) p += tlv(QByteArray::fromHex("9F26"), QByteArray::fromHex("FF")); // SGP.32 fallbackAttribute
                return tlv(QByteArray::fromHex("E3"), p);
            };
            const QByteArray list = profile(QStringLiteral("8988211000000000001"), true, "work", "SimNet", "SimNet IoT", 2)
                                  + profile(QStringLiteral("8988211000000000002"), false, "", "Bootstrap", "Provisioning", 1, m_sgp32);
            response = tlv(QByteArray::fromHex("BF2D"), tlv(QByteArray::fromHex("A0"), list));
        } else if (apdu == QLatin1String("80E2910003BF2000")) {
            const QByteArray ci = tlv(QByteArray::fromHex("04"), QByteArray::fromHex("81370F5125D0B1D408D4C3B232E6D25E795BEBFB"));
            response = tlv(QByteArray::fromHex("BF20"), tlv(QByteArray::fromHex("82"), QByteArray::fromHex("020300"))
                                                         + tlv(QByteArray::fromHex("A9"), ci) + tlv(QByteArray::fromHex("AA"), ci));
        } else if (apdu == QLatin1String("80E2910003BF3C00")) {
            response = tlv(QByteArray::fromHex("BF3C"), tlv(QByteArray::fromHex("80"), "smdp.example.com")
                                                         + tlv(QByteArray::fromHex("81"), "lpa.ds.gsma.com"));
        } else if (apdu == QLatin1String("80E2910003BF2800")) {
            // One pending notification: the install of the enabled profile.
            const QByteArray n = tlv(QByteArray::fromHex("80"), QByteArray::fromHex("05"))
                               + tlv(QByteArray::fromHex("81"), QByteArray::fromHex("0780"))
                               + tlv(QByteArray::fromHex("0C"), "smdp.example.com")
                               + tlv(QByteArray::fromHex("5A"), bcdSwap(QStringLiteral("8988211000000000001")));
            response = tlv(QByteArray::fromHex("BF28"), tlv(QByteArray::fromHex("A0"), tlv(QByteArray::fromHex("BF2F"), n)));
        } else if (apdu == QLatin1String("80E2910003BF2200")) {
            QByteArray info;
            info += tlv(QByteArray::fromHex("81"), QByteArray::fromHex("020300"));
            info += tlv(QByteArray::fromHex("82"), QByteArray::fromHex("020202"));
            info += tlv(QByteArray::fromHex("83"), QByteArray::fromHex("010203"));
            info += tlv(QByteArray::fromHex("84"), QByteArray::fromHex("8101028203012340830200F0"));
            if (m_sgp32) {
                info += tlv(QByteArray::fromHex("90"), QByteArray::fromHex("00")); // ipaMode: IPAd
                info += tlv(QByteArray::fromHex("B4"), tlv(QByteArray::fromHex("A0"), tlv(QByteArray::fromHex("04"), QByteArray::fromHex("010200")))
                                                        + tlv(QByteArray::fromHex("82"), {})); // SGP.32 1.2, fallback supported
            }
            response = tlv(QByteArray::fromHex("BF22"), info);
        } else if (m_sgp32) {
            response = iotResponse(apdu.mid(10));
        }
        return response;
    }

    // SGP.32 requests of an IoT eUICC with one eIM (synthetic test key).
    QByteArray iotResponse(const QString &request) const
    {
        const QString tag = request.left(4);
        auto result = [&tag](int code) { return tlv(QByteArray::fromHex(tag.toLatin1()), tlv(QByteArray::fromHex("80"), QByteArray(1, char(code)))); };
        if (request == QLatin1String("BF5500")) {
            // An EC P-256 SubjectPublicKeyInfo body: AlgorithmIdentifier + BIT STRING (uncompressed point).
            const QByteArray spki = QByteArray::fromHex("301306072A8648CE3D020106082A8648CE3D030107")
                                  + tlv(QByteArray::fromHex("03"), QByteArray::fromHex("0004") + QByteArray(32, '\x11') + QByteArray(32, '\x22'));
            QByteArray eim;
            eim += tlv(QByteArray::fromHex("80"), "eim.example.com");
            eim += tlv(QByteArray::fromHex("82"), QByteArray::fromHex("02"));
            eim += tlv(QByteArray::fromHex("83"), QByteArray::fromHex("05"));
            eim += tlv(QByteArray::fromHex("A5"), tlv(QByteArray::fromHex("A0"), spki));
            eim += tlv(QByteArray::fromHex("87"), QByteArray::fromHex("0780")); // HTTPS retrieve
            eim += tlv(QByteArray::fromHex("88"), QByteArray::fromHex("81370F5125D0B1D408D4C3B232E6D25E795BEBFB"));
            eim += tlv(QByteArray::fromHex("89"), {});
            return tlv(QByteArray::fromHex("BF55"), tlv(QByteArray::fromHex("A0"), tlv(QByteArray::fromHex("30"), eim)));
        }
        if (request == QLatin1String("BF5F00")) return tlv(QByteArray::fromHex("BF5F"), tlv(QByteArray::fromHex("81"), QByteArray::fromHex("01")));
        if (request == QLatin1String("BF2B04A0028200")) {
            // One result waiting for the eIM: an enable that went through.
            QByteArray data;
            data += tlv(QByteArray::fromHex("80"), "eim.example.com");
            data += tlv(QByteArray::fromHex("81"), QByteArray::fromHex("05"));
            data += tlv(QByteArray::fromHex("83"), QByteArray::fromHex("03"));
            data += tlv(QByteArray::fromHex("30"), tlv(QByteArray::fromHex("83"), QByteArray::fromHex("00")));
            const QByteArray signedResult = tlv(QByteArray::fromHex("30"), data) + tlv(QByteArray::fromHex("5F37"), QByteArray(64, '\x5A'));
            return tlv(QByteArray::fromHex("BF2B"), tlv(QByteArray::fromHex("A2"), tlv(QByteArray::fromHex("BF51"), tlv(QByteArray::fromHex("A0"), signedResult))));
        }
        if (request.startsWith(QLatin1String("BF2B"))) return tlv(QByteArray::fromHex("BF2B"), tlv(QByteArray::fromHex("A0"), {}));
        // Local operations: fallback and rollback work; no emergency profile (ecallNotAvailable), no IPAe.
        if (tag == QLatin1String("BF5D") || tag == QLatin1String("BF5E") || tag == QLatin1String("BF64")) return result(0);
        if (tag == QLatin1String("BF58")) return tlv(QByteArray::fromHex("BF58"), tlv(QByteArray::fromHex("02"), QByteArray(1, '\0')));
        if (tag == QLatin1String("BF5B") || tag == QLatin1String("BF5C")) return result(8);
        if (tag == QLatin1String("BF42")) return result(1);
        if (tag == QLatin1String("BF57")) return tlv(QByteArray::fromHex("BF57"), tlv(QByteArray::fromHex("81"), QByteArray::fromHex("02"))); // eIM already there
        return {};
    }

    // ---- dynamics
    void walkRadio()
    {
        ++m_tick;
        auto jitter = [](double v, double step, double lo, double hi) {
            v += (QRandomGenerator::global()->generateDouble() - 0.5) * step;
            return qBound(lo, v, hi);
        };
        m_rsrp = jitter(m_rsrp, 3, -122, -84);
        m_rsrq = jitter(m_rsrq, 1.2, -17, -6);
        m_sinr = jitter(m_sinr, 1.6, -3, 22);
        m_rssi = m_rsrp + 30;
        m_tx += 300 + QRandomGenerator::global()->bounded(900);
        m_rxBytes += 1500 + QRandomGenerator::global()->bounded(9000);
        if (m_tick % 150 == 0) {
            m_pci = m_pci == 114 ? 211 : 114;
            m_ci = m_pci == 114 ? QStringLiteral("1A2B301") : QStringLiteral("1A2B302");
        }
    }

    bool hasFix() const
    {
        return m_gpsOn && QDateTime::currentMSecsSinceEpoch() - m_gpsSince > m_fixDelay * 1000;
    }

#ifndef Q_OS_WIN
    void onNmeaReadable()
    {
        char buf[256];
        for (;;) {
            const ssize_t n = ::read(m_nmea.master, buf, sizeof buf);
            if (n <= 0) break;
            m_nmeaRx.append(buf, n);
        }
        nmeaReceived();
    }
#endif

    void nmeaReceived()
    {
        if (m_nmeaRx.contains("$GPS_START")) m_nmeaStreaming = true;
        if (m_nmeaRx.contains("$GPS_STOP")) m_nmeaStreaming = false;
        if (m_nmeaRx.contains('\n')) m_nmeaRx.clear();
    }

    void writeNmea(const QString &body)
    {
        if (!m_nmeaStreaming) return;
#ifdef Q_OS_WIN
        m_nmeaPort.write((checksum(body) + QStringLiteral("\r\n")).toLatin1());
#else
        m_nmeaOut += (checksum(body) + QStringLiteral("\r\n")).toLatin1();
        flush(m_nmea.master, m_nmeaOut, m_nmeaWrite);
#endif
    }

    void emitNmea()
    {
        if (m_nordic) {
            if (m_slm && m_gnssActive && hasFix()) send(QStringLiteral("\r\n%4: %1,%2,82.0,5.0,1.0,90.0,\"%3\"\r\n")
                .arg(m_baseLat, 0, 'f', 6).arg(m_baseLon, 0, 'f', 6)
                .arg(QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"))).arg(m_sm ? "#XGNSSPOS" : "#XGPS"));
            return;
        }
        const QDateTime now = QDateTime::currentDateTimeUtc();
        const QString t = now.toString(QStringLiteral("HHmmss.00"));
        const QString d = now.toString(QStringLiteral("ddMMyy"));
        const double secs = now.toMSecsSinceEpoch() / 1000.0;
        const bool fix = hasFix();
        if (fix) {
            // Slow walk around a 40 m circle.
            const double a = secs / 120.0 * 2 * M_PI;
            m_lat = m_baseLat + 40.0 / 111320.0 * qSin(a);
            m_lon = m_baseLon + 40.0 / (111320.0 * qCos(qDegreesToRadians(m_baseLat))) * qCos(a);
        }

        struct Sat { const char *talker; int prn; double el; double az; int snr; int sys; };
        QList<Sat> sats = {
            { "GP", 2, 63, 40, 44, 1 },  { "GP", 5, 31, 112, 39, 1 }, { "GP", 12, 48, 210, 42, 1 },
            { "GP", 15, 71, 300, 46, 1 }, { "GP", 18, 22, 160, 33, 1 }, { "GP", 24, 14, 20, 27, 1 },
            { "GP", 29, 8, 250, 0, 1 },   { "GL", 66, 52, 80, 40, 2 },  { "GL", 75, 35, 330, 37, 2 },
            { "GL", 81, 18, 190, 29, 2 }, { "GA", 3, 57, 130, 41, 3 },  { "GA", 13, 26, 270, 36, 3 },
        };
        for (Sat &s : sats) {
            s.az = std::fmod(s.az + secs / 60.0, 360.0);
            if (!m_gpsOn) s.snr = 0;
            else if (s.snr > 0) s.snr = qBound(15, s.snr + int(QRandomGenerator::global()->bounded(5)) - 2, 50);
        }
        QHash<QString, QList<Sat>> byTalker;
        for (const Sat &s : sats) byTalker[QString::fromLatin1(s.talker)] << s;
        for (auto it = byTalker.cbegin(); it != byTalker.cend(); ++it) {
            const QList<Sat> &list = it.value();
            const int total = (int(list.size()) + 3) / 4;
            for (int m = 0; m < total; ++m) {
                QString body = QStringLiteral("%1GSV,%2,%3,%4").arg(it.key()).arg(total).arg(m + 1).arg(list.size());
                for (int k = m * 4; k < qMin(int(list.size()), m * 4 + 4); ++k) {
                    const Sat &s = list.at(k);
                    body += QStringLiteral(",%1,%2,%3,%4").arg(s.prn, 2, 10, QLatin1Char('0')).arg(int(s.el)).arg(int(s.az), 3, 10, QLatin1Char('0'))
                                .arg(s.snr > 0 ? QString::number(s.snr) : QString());
                }
                body += QStringLiteral(",1");
                writeNmea(body);
            }
        }
        for (int sys = 1; sys <= 3; ++sys) {
            QStringList used;
            for (const Sat &s : sats)
                if (fix && s.sys == sys && s.snr >= 30) used << QString::number(s.prn);
            while (used.size() < 12) used << QString();
            writeNmea(QStringLiteral("GNGSA,A,%1,%2,1.6,0.8,1.3,%3").arg(fix ? 3 : 1).arg(used.join(u',')).arg(sys));
        }
        if (fix) {
            writeNmea(QStringLiteral("GPGGA,%1,%2,%3,%4,%5,1,08,0.8,35.0,M,47.0,M,,").arg(t, nmeaCoord(m_lat, true), m_lat >= 0 ? QStringLiteral("N") : QStringLiteral("S"),
                                                                                         nmeaCoord(m_lon, false), m_lon >= 0 ? QStringLiteral("E") : QStringLiteral("W")));
            writeNmea(QStringLiteral("GPRMC,%1,A,%2,%3,%4,%5,1.9,%6,%7,,,A,V").arg(t, nmeaCoord(m_lat, true), m_lat >= 0 ? QStringLiteral("N") : QStringLiteral("S"),
                                                                                    nmeaCoord(m_lon, false), m_lon >= 0 ? QStringLiteral("E") : QStringLiteral("W"))
                          .arg(std::fmod(secs / 120.0 * 360.0 + 90, 360.0), 0, 'f', 1).arg(d));
            writeNmea(QStringLiteral("GPVTG,%1,T,,M,1.9,N,3.6,K,A").arg(std::fmod(secs / 120.0 * 360.0 + 90, 360.0), 0, 'f', 1));
        } else {
            writeNmea(QStringLiteral("GPGGA,%1,,,,,0,00,99.9,,,,,,").arg(t));
            writeNmea(QStringLiteral("GPRMC,%1,V,,,,,,,%2,,,N,V").arg(t, d));
        }
    }

    bool m_wp76 = false;
    bool m_sgp32 = false;
    bool m_els61 = false;
    bool m_eg91 = false;
    bool m_tempCtrl = false;
    QHash<int, QString> m_sicsType, m_sicsApn; // AT^SICS profiles (volatile, like the module)
    qint64 m_sicsUpUntil = 0;
    quint32 m_els61LteMask = 0x08080085;
    bool m_nordic = false, m_slm = false, m_sm = false, m_rejectBands = false, m_contextActive = true;
    bool m_cmuxMode = false;
    QSet<int> m_cmuxOpen;
    CmuxWire::Decoder m_cmuxDecoder;
    bool m_simInitialized = true, m_simNotifications = false, m_lteActive = true, m_gnssActive = true;
    QString m_systemMode = QStringLiteral("1,0,1,0");
    QString m_permanentBand = QStringLiteral("10000000100000000101"), m_runtimeBand;
    QString m_psm = QStringLiteral("0,,,\"00100001\",\"00000101\"");
    QString m_edrx = QStringLiteral("0,4,\"0010\"");
    QHash<QString, TranscriptEntry> m_transcript;
    QString m_selrat = QStringLiteral("00");
    QString m_bandPreset = QStringLiteral("00");
    int m_autostart = 2;
    bool m_gpsEnded = false;
    bool m_nmeaStreaming = true;
    QByteArray m_nmeaRx;
#ifdef Q_OS_WIN
    PipePort m_atPort, m_nmeaPort;
#else
    Pty m_at, m_nmea;
#endif
    QByteArray m_rx;
    QTimer m_nmeaTimer, m_walk;
    bool m_echo = true;
    int m_tick = 0;
    double m_rsrp = -101, m_rsrq = -11, m_sinr = 8, m_rssi = -71;
    int m_pci = 114, m_earfcn = 2825, m_band = 7;
    QString m_ci = QStringLiteral("1A2B301");
    int m_cfun = 1, m_scanMode = 0, m_roam = 255;
    QString m_gwMask = QStringLiteral("0xd3"), m_lteMask = QStringLiteral("0x1a0000800d5");
    QString m_lock;
    qint64 m_tx = 25195, m_rxBytes = 39504;
    bool m_gpsOn = true;
    qint64 m_gpsSince = QDateTime::currentMSecsSinceEpoch();
    double m_baseLat, m_baseLon, m_lat = 0, m_lon = 0;
    int m_fixDelay;
    QSet<int> m_channels;
    int m_nextChannel = 1;
    QByteArray m_pending;
#ifndef Q_OS_WIN
    QByteArray m_atOut, m_nmeaOut; // written to the PTYs when they have room
    QSocketNotifier *m_atWrite = nullptr;
    QSocketNotifier *m_nmeaWrite = nullptr;
#endif
};

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("qmodem-sim"));
    QCommandLineParser cli;
    cli.setApplicationDescription(QStringLiteral("Simulated modem (Quectel EC25 and EG91, Sierra WP7607, Nordic nRF9151, Cinterion ELS61) on pseudo terminals"));
    cli.addHelpOption();
    const QCommandLineOption infoOpt(QStringLiteral("info"), QStringLiteral("Write the PTY paths to this file."), QStringLiteral("file"));
    const QCommandLineOption latOpt(QStringLiteral("lat"), QStringLiteral("Simulated latitude."), QStringLiteral("deg"), QStringLiteral("48.85837"));
    const QCommandLineOption lonOpt(QStringLiteral("lon"), QStringLiteral("Simulated longitude."), QStringLiteral("deg"), QStringLiteral("2.29448"));
    const QCommandLineOption delayOpt(QStringLiteral("fix-delay"), QStringLiteral("Seconds from engine start to first fix."), QStringLiteral("s"), QStringLiteral("6"));
    const QCommandLineOption modelOpt(QStringLiteral("model"), QStringLiteral("Modem to simulate: ec25, wp76, nrf9151 (SLM), nrf9151-at (AT Client), nrf9151-sm (Serial Modem), els61, eg91."), QStringLiteral("model"), QStringLiteral("ec25"));
    const QCommandLineOption rejectOpt(QStringLiteral("reject-bands"), QStringLiteral("Reject Nordic band writes to exercise radio recovery."));
    const QCommandLineOption coldOpt(QStringLiteral("cold-boot"), QStringLiteral("Start Nordic at CFUN=0 with SIM and GNSS disabled."));
    const QCommandLineOption euiccOpt(QStringLiteral("euicc"), QStringLiteral("eUICC to simulate: sgp22 (consumer) or sgp32 (IoT, with an eIM)."), QStringLiteral("kind"), QStringLiteral("sgp22"));
    cli.addOptions({ infoOpt, latOpt, lonOpt, delayOpt, modelOpt, rejectOpt, coldOpt, euiccOpt });
    cli.process(app);

    const QString model = cli.value(modelOpt).toLower();
    if (!QStringList{ "ec25", "wp76", "nrf9151", "nrf9151-at", "nrf9151-sm", "els61", "eg91" }.contains(model)) {
        fprintf(stderr, "qmodem-sim: unknown model %s\n", qPrintable(model));
        return 2;
    }
    const QString euicc = cli.value(euiccOpt).toLower();
    if (euicc != QLatin1String("sgp22") && euicc != QLatin1String("sgp32")) {
        fprintf(stderr, "qmodem-sim: unknown eUICC %s\n", qPrintable(euicc));
        return 2;
    }
    Simulator sim(cli.value(latOpt).toDouble(), cli.value(lonOpt).toDouble(), cli.value(delayOpt).toInt(),
                  model, cli.isSet(rejectOpt), cli.isSet(coldOpt));
    sim.setSgp32(euicc == QLatin1String("sgp32"));
    if (!sim.transcriptLoaded()) {
        fprintf(stderr, "qmodem-sim: recorded answers for %s missing\n", qPrintable(model));
        return 1;
    }
    if (!sim.ok()) {
#ifdef Q_OS_WIN
        fprintf(stderr, "qmodem-sim: could not create named pipes\n");
#else
        fprintf(stderr, "qmodem-sim: could not open pseudo terminals\n");
#endif
        return 1;
    }
    const QString info = QStringLiteral("AT=%1\nNMEA=%2\n").arg(sim.atPath(), sim.nmeaPath());
#ifdef Q_OS_WIN
    _setmode(_fileno(stdout), _O_BINARY); // "\n", not "\r\n": readers split on '\n'
#endif
    fputs(qPrintable(info), stdout);
    fflush(stdout);
    if (cli.isSet(infoOpt)) {
        QFile f(cli.value(infoOpt));
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(info.toLatin1());
    }
    return app.exec();
}
