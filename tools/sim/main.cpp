// qmodem-sim: a fake Quectel EC25 on two pseudo terminals (AT + NMEA) for
// developing and testing qmodem without hardware.
//
//   qmodem-sim [--info FILE] [--lat L --lon L] [--fix-delay S]
//   qmodem --no-system --at /dev/pts/N --nmea /dev/pts/M
//
// All identifiers are synthetic test values.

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

#include <cstdio>
#include <fcntl.h>
#include <pty.h>
#include <termios.h>
#include <unistd.h>

namespace {

struct Pty
{
    int master = -1;
    QString slave;
};

Pty openPty()
{
    Pty p;
    int slave = -1;
    char name[128] = {};
    if (::openpty(&p.master, &slave, name, nullptr, nullptr) != 0) return p;
    termios tio{};
    tcgetattr(slave, &tio);
    cfmakeraw(&tio);
    tcsetattr(slave, TCSANOW, &tio);
    // Keep the slave open so the master does not see EIO between clients.
    p.slave = QString::fromLatin1(name);
    fcntl(p.master, F_SETFL, fcntl(p.master, F_GETFL) | O_NONBLOCK);
    return p;
}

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
    else if (value.size() < 0x100) { out.append(char(0x81)); out.append(char(value.size())); }
    else { out.append(char(0x82)); out.append(char(value.size() >> 8)); out.append(char(value.size() & 0xff)); }
    return out + value;
}

class Simulator : public QObject
{
public:
    Simulator(double lat, double lon, int fixDelay)
        : m_baseLat(lat), m_baseLon(lon), m_fixDelay(fixDelay)
    {
        m_at = openPty();
        m_nmea = openPty();
        auto *n = new QSocketNotifier(m_at.master, QSocketNotifier::Read, this);
        connect(n, &QSocketNotifier::activated, this, &Simulator::onAtReadable);
        connect(&m_nmeaTimer, &QTimer::timeout, this, &Simulator::emitNmea);
        m_nmeaTimer.start(1000);
        connect(&m_walk, &QTimer::timeout, this, &Simulator::walkRadio);
        m_walk.start(1000);
    }

    QString atPath() const { return m_at.slave; }
    QString nmeaPath() const { return m_nmea.slave; }
    bool ok() const { return m_at.master >= 0 && m_nmea.master >= 0; }

private:
    void send(const QString &text)
    {
        const QByteArray b = text.toLatin1();
        if (::write(m_at.master, b.constData(), b.size()) < 0) { /* client gone */ }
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

    void onAtReadable()
    {
        char buf[1024];
        for (;;) {
            const ssize_t n = ::read(m_at.master, buf, sizeof buf);
            if (n <= 0) break;
            m_rx.append(buf, n);
        }
        for (;;) {
            const int cr = m_rx.indexOf('\r');
            if (cr < 0) break;
            const QString cmd = QString::fromLatin1(m_rx.left(cr)).trimmed();
            m_rx.remove(0, cr + 1);
            if (!cmd.isEmpty()) handle(cmd);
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

        if (up == QLatin1String("ATE0")) { m_echo = false; reply({}); return; }
        if (up == QLatin1String("ATE1")) { m_echo = true; reply({}); return; }
        if (fixed.contains(up)) { reply(fixed.value(up)); return; }

        if (up == QLatin1String("AT+QCSQ")) {
            reply({ QStringLiteral("+QCSQ: \"LTE\",%1,%2,%3,%4").arg(int(m_rssi)).arg(int(m_rsrp)).arg(int((m_sinr + 20) * 5)).arg(int(m_rsrq)) });
            return;
        }
        if (up == QLatin1String("AT+CSQ")) { reply({ QStringLiteral("+CSQ: %1,99").arg(qBound(0, int((m_rssi + 113) / 2), 31)) }); return; }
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
        if (up == QLatin1String("AT+CFUN?")) { reply({ QStringLiteral("+CFUN: %1").arg(m_cfun) }); return; }
        if (up.startsWith(QLatin1String("AT+CFUN="))) {
            const QString v = up.mid(8);
            if (v.startsWith(QLatin1String("1,1"))) { reply({}); urcLater(1500, QStringLiteral("RDY")); return; }
            m_cfun = v.toInt();
            reply({});
            return;
        }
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
        if (up == QLatin1String("AT+CCLK?")) {
            reply({ QStringLiteral("+CCLK: \"%1+08\"").arg(QDateTime::currentDateTime().toString(QStringLiteral("yy/MM/dd,HH:mm:ss"))) });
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
        if (up == QLatin1String("AT+COPS=?")) {
            QTimer::singleShot(3000, this, [this] {
                reply({ QStringLiteral("+COPS: (2,\"SimNet\",\"SimNet\",\"00101\",7),(1,\"Other Mobile\",\"Other\",\"00102\",7),(3,\"Forbidden\",\"Forb\",\"00103\",2),,(0-4),(0-2)") });
            });
            return;
        }
        if (up.startsWith(QLatin1String("AT+COPS="))) { reply({}); return; }
        if (up.startsWith(QLatin1String("AT+CPIN=\""))) {
            if (cmd.contains(QLatin1String("\"0000\""))) reply({}, QStringLiteral("+CME ERROR: 16"));
            else reply({});
            return;
        }
        if (up.startsWith(QLatin1String("AT+CLCK=\"SC\",")) || up.startsWith(QLatin1String("AT+CPWD="))) { reply({}); return; }
        if (up.startsWith(QLatin1String("AT+CGDCONT=")) || up.startsWith(QLatin1String("AT+QURCCFG="))) { reply({}); return; }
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
        if (handleUicc(cmd, up)) return;
        reply({}, QStringLiteral("ERROR"));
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
        if (!up.startsWith(QLatin1String("AT+CGLA="))) return false;
        const QStringList f = cmd.mid(8).split(u',');
        const int ch = f.value(0).toInt();
        const QString apdu = f.value(2).remove(u'"').toUpper();
        if (!m_channels.contains(ch)) { reply({}, QStringLiteral("+CME ERROR: 3")); return true; }

        QByteArray response;
        bool chunked = true;
        if (apdu == QLatin1String("80E2910006BF3E035C015A")) {
            response = tlv(QByteArray::fromHex("BF3E"), tlv(QByteArray::fromHex("5A"), QByteArray::fromHex("89049032123451234512345678901235")));
        } else if (apdu == QLatin1String("80E2910003BF2D00")) {
            auto profile = [](const QString &iccid, bool enabled, const QByteArray &nick, const QByteArray &provider,
                              const QByteArray &name, int cls) {
                QByteArray p;
                p += tlv(QByteArray::fromHex("5A"), bcdSwap(iccid));
                p += tlv(QByteArray::fromHex("4F"), QByteArray::fromHex("A0000005591010FFFFFFFF8900001000"));
                p += tlv(QByteArray::fromHex("9F70"), QByteArray(1, char(enabled ? 1 : 0)));
                if (!nick.isEmpty()) p += tlv(QByteArray::fromHex("90"), nick);
                p += tlv(QByteArray::fromHex("91"), provider);
                p += tlv(QByteArray::fromHex("92"), name);
                p += tlv(QByteArray::fromHex("95"), QByteArray(1, char(cls)));
                return tlv(QByteArray::fromHex("E3"), p);
            };
            const QByteArray list = profile(QStringLiteral("8988211000000000001"), true, "work", "SimNet", "SimNet IoT", 2)
                                  + profile(QStringLiteral("8988211000000000002"), false, "", "Bootstrap", "Provisioning", 1);
            response = tlv(QByteArray::fromHex("BF2D"), tlv(QByteArray::fromHex("A0"), list));
        } else if (apdu == QLatin1String("80E2910003BF2200")) {
            QByteArray info;
            info += tlv(QByteArray::fromHex("81"), QByteArray::fromHex("020300"));
            info += tlv(QByteArray::fromHex("82"), QByteArray::fromHex("020202"));
            info += tlv(QByteArray::fromHex("83"), QByteArray::fromHex("010203"));
            info += tlv(QByteArray::fromHex("84"), QByteArray::fromHex("8101028203012340830200F0"));
            response = tlv(QByteArray::fromHex("BF22"), info);
        } else if (apdu.startsWith(QLatin1String("00C00000")) || apdu.startsWith(QLatin1String("01C00000"))) {
            chunked = false;
            const int le = apdu.mid(8, 2).toInt(nullptr, 16);
            const int take = qMin(le == 0 ? 256 : le, int(m_pending.size()));
            const QByteArray part = m_pending.left(take);
            m_pending.remove(0, take);
            const QString sw = m_pending.isEmpty() ? QStringLiteral("9000")
                                                   : QStringLiteral("61%1").arg(qMin(255, int(m_pending.size())), 2, 16, QLatin1Char('0')).toUpper();
            const QString hex = QString::fromLatin1(part.toHex()).toUpper() + sw;
            reply({ QStringLiteral("+CGLA: %1,\"%2\"").arg(hex.size()).arg(hex) });
            return true;
        } else {
            reply({ QStringLiteral("+CGLA: 4,\"6D00\"") });
            return true;
        }
        if (chunked) {
            m_pending = response;
            const QString sw = QStringLiteral("61%1").arg(qMin(255, int(m_pending.size())), 2, 16, QLatin1Char('0')).toUpper();
            reply({ QStringLiteral("+CGLA: 4,\"%1\"").arg(sw) });
        }
        return true;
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
            m_ci = m_pci == 114 ? QStringLiteral("9B60201") : QStringLiteral("9B60202");
        }
    }

    bool hasFix() const
    {
        return m_gpsOn && QDateTime::currentMSecsSinceEpoch() - m_gpsSince > m_fixDelay * 1000;
    }

    void writeNmea(const QString &body)
    {
        const QByteArray b = (checksum(body) + QStringLiteral("\r\n")).toLatin1();
        if (::write(m_nmea.master, b.constData(), b.size()) < 0) { /* reader gone */ }
    }

    void emitNmea()
    {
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

    Pty m_at, m_nmea;
    QByteArray m_rx;
    QTimer m_nmeaTimer, m_walk;
    bool m_echo = true;
    int m_tick = 0;
    double m_rsrp = -101, m_rsrq = -11, m_sinr = 8, m_rssi = -71;
    int m_pci = 114, m_earfcn = 2825, m_band = 7;
    QString m_ci = QStringLiteral("9B60201");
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
};

} // namespace

int main(int argc, char *argv[])
{
    QCoreApplication app(argc, argv);
    QCoreApplication::setApplicationName(QStringLiteral("qmodem-sim"));
    QCommandLineParser cli;
    cli.setApplicationDescription(QStringLiteral("Fake Quectel EC25 on pseudo terminals"));
    cli.addHelpOption();
    const QCommandLineOption infoOpt(QStringLiteral("info"), QStringLiteral("Write the PTY paths to this file."), QStringLiteral("file"));
    const QCommandLineOption latOpt(QStringLiteral("lat"), QStringLiteral("Simulated latitude."), QStringLiteral("deg"), QStringLiteral("48.85837"));
    const QCommandLineOption lonOpt(QStringLiteral("lon"), QStringLiteral("Simulated longitude."), QStringLiteral("deg"), QStringLiteral("2.29448"));
    const QCommandLineOption delayOpt(QStringLiteral("fix-delay"), QStringLiteral("Seconds from engine start to first fix."), QStringLiteral("s"), QStringLiteral("6"));
    cli.addOptions({ infoOpt, latOpt, lonOpt, delayOpt });
    cli.process(app);

    Simulator sim(cli.value(latOpt).toDouble(), cli.value(lonOpt).toDouble(), cli.value(delayOpt).toInt());
    if (!sim.ok()) {
        fprintf(stderr, "qmodem-sim: could not open pseudo terminals\n");
        return 1;
    }
    const QString info = QStringLiteral("AT=%1\nNMEA=%2\n").arg(sim.atPath(), sim.nmeaPath());
    fputs(qPrintable(info), stdout);
    fflush(stdout);
    if (cli.isSet(infoOpt)) {
        QFile f(cli.value(infoOpt));
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) f.write(info.toLatin1());
    }
    return app.exec();
}
