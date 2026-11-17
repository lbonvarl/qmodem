#include "at/AtEngine.h"
#include "controller/GnssController.h"
#include "serial/Cmux.h"
#include "serial/PipePort.h"
#include "serial/Pty.h"
#include <QSocketNotifier>
#include <QtTest>
#ifndef Q_OS_WIN
#include <fcntl.h>
#include <unistd.h>
#endif

// A modem peer, retaining binary PPP data separately from AT text. Its
// handshake may drop the first SABM, reject a channel, or pause transmission.
// On Windows the peer is a named pipe server (serial/PipePort), and the PPP
// channel is never opened (no PTY to hand it to): the modem's SABM for it gets DM.
class Peer : public QObject
{
public:
#ifdef Q_OS_WIN
    Peer() {
        if (!port.open()) return;
        path = port.path();
        port.onData = [this](const QByteArray &bytes){process(bytes);};
    }
    void send(const QByteArray &bytes){port.write(bytes);}
    // Before the same path opens again: the server listens again a turn of the
    // event loop after the client left.
    void waitListening(){QTRY_VERIFY(!port.isConnected());}
    void waitConnected(){QTRY_VERIFY(port.isConnected());}
#else
    Peer() {
        if (!openRawPty(master, slave, path)) return;
        auto *n = new QSocketNotifier(master,QSocketNotifier::Read,this);
        connect(n,&QSocketNotifier::activated,this,[this]{read();});
    }
    ~Peer(){if(master>=0)::close(master);if(slave>=0)::close(slave);}
    void send(const QByteArray &bytes){QVERIFY(::write(master,bytes.constData(),bytes.size())==bytes.size());}
    void waitListening(){}
    void waitConnected(){}
    void read(){
        char bytes[4096];ssize_t n;
        while((n=::read(master,bytes,sizeof bytes))>0) process(QByteArray(bytes,n));
    }
#endif
    void wire(int channel,const QByteArray &data){send(CmuxWire::frame(channel,0xef,data));}
    void pause(bool enabled){wire(0,QByteArray::fromHex(enabled?"6301":"a301"));}
    void process(const QByteArray &chunk){
        {
            if(binary){
                for(const auto &f:decoder.feed(chunk)){
                    const auto type=f.control&~0x10;
                    if(type==0x2f){
                        if(dropSabm){dropSabm=false;continue;}
                        if(f.dlci==0 && opened.contains(0))continue;
                        opened.insert(f.dlci);
                        send(CmuxWire::frame(f.dlci,f.dlci==rejectChannel?0x1f:0x73));
                    }else if(type==0x63||type==0x0f){
                        answers<<qMakePair(f.dlci,type); // the host's UA or DM to our SABM
                    }else if(type==0xef){
                        if(f.dlci==0 && f.data==QByteArray::fromHex("c301")){
                            wire(0,QByteArray::fromHex("c101"));binary=false;decoder.reset();opened.clear();
                        }else if(f.dlci==0){controls<<f.data;}
                        else if(f.dlci==atChannel){atBuffer+=f.data;commands();}
                        else if(f.dlci==pppChannel){ppp+=f.data;wire(pppChannel,f.data);}
                    }
                }
            }else{atBuffer.append(chunk);commands();}
        }
    }
    void commands(){
        while(atBuffer.contains('\n')){
            const int end=atBuffer.indexOf('\n');const auto cmd=QString::fromUtf8(atBuffer.left(end)).trimmed();atBuffer.remove(0,end+1);
            received<<cmd;
            if(cmd.startsWith("AT#XCMUX=")){atChannel=cmd.mid(9).toInt();pppChannel=atChannel==1?2:1;send("\r\nOK\r\n");binary=true;decoder.reset();}
            else if(binary){
                if(cmd=="AT+FAIL")wire(atChannel,"\r\nERROR\r\n");
                else wire(atChannel,"\r\nOK\r\n");
            }else send("\r\nOK\r\n");
        }
    }
    int master=-1,slave=-1,rejectChannel=-1;
    int atChannel=1,pppChannel=2;
    QString path;bool binary=false,dropSabm=false;
    QStringList received;QByteArray ppp,atBuffer;QList<QByteArray>controls;
    QSet<int> opened;
    QList<QPair<int,int>> answers;
    CmuxWire::Decoder decoder;
#ifdef Q_OS_WIN
    PipePort port;
#endif
};

class TstCmux : public QObject
{
    Q_OBJECT
private slots:
    void nmeaBeforeFix(){
        Peer peer;AtEngine engine;GnssController gnss;QString error;
        gnss.setInBand(true);
        connect(&engine,&AtEngine::nmeaSentence,&gnss,&GnssController::feedLine);
        QVERIFY(engine.open(peer.path,true,&error));bool ready=false;
        engine.startCmux("AT#XCMUX=1",1,2,[&](bool ok,const QString&){ready=ok;});QTRY_VERIFY(ready);
        QByteArray stream;
        for(const QByteArray &body: {QByteArray("GPGGA,,,,,,0,00,99.99,,,,,,"),
                                   QByteArray("GPGSV,1,1,02,07,35,080,24,13,55,190,31"),
                                   QByteArray("GPGSA,A,1,,,,,,,,,,,,,99.99,99.99,99.99"),
                                   QByteArray("GPRMC,,V,,,,,,,,,,N")}){
            quint8 checksum=0;for(char b:body)checksum^=quint8(b);
            stream += "$"+body+"*"+QByteArray::number(checksum,16).rightJustified(2,'0').toUpper()+"\r\n";
        }
        bool done=false;engine.send("AT+FAIL",AtRequest::Interactive,[&](const AtResult&r){
            QCOMPARE(r.status,AtResult::Status::Error);QVERIFY(r.lines.isEmpty());done=true;
        });
        // NMEA lines span several UIH frames while the AT queue is active.
        for(qsizetype i=0;i<stream.size();i+=17)peer.wire(1,stream.mid(i,17));
        QTRY_COMPARE(gnss.sentences(),4);QTRY_VERIFY(done);
        QVERIFY(gnss.receiving());QTRY_COMPARE(gnss.satellitesInView(),2);
        QVERIFY(!gnss.fix().value("hasFix").toBool());
        QCOMPARE(engine.transport().value("frameErrors").toInt(),0);
        engine.close();
    }
    void channelLayouts_data(){
        QTest::addColumn<int>("atChannel");
        QTest::addColumn<int>("channels");
        QTest::newRow("at-only") << 1 << 1;
        QTest::newRow("alternate-at") << 2 << 2;
    }
    void channelLayouts(){
        QFETCH(int,atChannel);QFETCH(int,channels);
        Peer peer;AtEngine engine;QString error;
        QVERIFY(engine.open(peer.path,true,&error));bool ready=false;
        engine.startCmux(QString("AT#XCMUX=%1").arg(atChannel),atChannel,channels,[&](bool ok,const QString&){ready=ok;});
        QTRY_VERIFY(ready);
        QCOMPARE(engine.transport().value("atChannel").toInt(),atChannel);
#ifdef Q_OS_WIN
        QCOMPARE(engine.transport().value("pppChannel").toInt(),0);
        QVERIFY(engine.transport().value("pppPort").toString().isEmpty());
#else
        QCOMPARE(engine.transport().value("pppChannel").toInt(),channels==1?0:1);
        QCOMPARE(engine.transport().value("pppPort").toString().isEmpty(),channels==1);
#endif
        bool done=false;engine.send("AT",AtRequest::Interactive,[&](const AtResult&r){QVERIFY(r.ok());done=true;});QTRY_VERIFY(done);
        engine.close();QVERIFY(!peer.binary);
    }
    void knownVectorsAndFragmentation(){
        QCOMPARE(CmuxWire::frame(0,0x3f),QByteArray::fromHex("f9033f011cf9"));
        QCOMPARE(CmuxWire::frame(1,0xef,"AT\r\n"),QByteArray::fromHex("f907ef0941540d0a39f9"));
        CmuxWire::Decoder decoder;
        const QByteArray pvt="\r\n#XGNSS: 48.85837,2.29448,82,5,1,90,\"2026-10-04 12:30:00\"\r\n";
        const QByteArray binary=QByteArray::fromHex("007ef900ff")+QByteArray(250,'x');
        const auto stream=CmuxWire::frame(1,0xef,pvt)+CmuxWire::frame(2,0xef,binary).mid(1);
        QList<CmuxWire::Frame> frames;
        for(char b:stream)frames+=decoder.feed(QByteArray(1,b));
        QCOMPARE(frames.size(),2);QCOMPARE(frames[0].data,pvt);QCOMPARE(frames[1].data,binary);QCOMPARE(frames[1].dlci,2);
        QCOMPARE(decoder.errors,0);
        auto bad=CmuxWire::frame(1,0xef,"bad");bad[bad.size()-2]=0;
        auto recovered=decoder.feed(bad+CmuxWire::frame(1,0xef,"good"));
        QCOMPARE(recovered.size(),1);QCOMPARE(recovered[0].data,QByteArray("good"));QVERIFY(decoder.errors>0);
    }

    void atGnssAndPpp(){
        Peer peer;AtEngine engine;QString error;
        QVERIFY(engine.open(peer.path,true,&error));
        peer.dropSabm=true; // retries must tolerate a lost channel-open response.
        bool ready=false;engine.startCmux("AT#XCMUX=1",1,2,[&](bool ok,const QString&why){QVERIFY2(ok,qPrintable(why));ready=ok;});
        QTRY_VERIFY_WITH_TIMEOUT(ready,5000);
        QCOMPARE(engine.transport().value("state").toString(),QString("cmux"));
        QSignalSpy urc(&engine,&AtEngine::urc);
        peer.wire(1,"\r\n#XGNSSPOS: 48.85837,2.29448,82,5,1,90,\"2026-10-04 12:30:00\"\r\n");
        QTRY_COMPARE(urc.count(),1);
        bool complete=false;engine.send("AT+FAIL",AtRequest::Interactive,[&](const AtResult&r){QCOMPARE(r.status,AtResult::Status::Error);complete=true;});
        QTRY_VERIFY(complete);
#ifdef Q_OS_WIN
        // No PPP channel: the modem's SABM for it gets DM, and AT keeps working.
        QVERIFY(engine.transport().value("pppPort").toString().isEmpty());
        QCOMPARE(engine.transport().value("pppChannel").toInt(),0);
        QVERIFY(!peer.opened.contains(2));
        peer.send(CmuxWire::frame(2,0x3f));
        QTRY_VERIFY(peer.answers.contains(qMakePair(2,0x0f)));
        complete=false;engine.send("AT",AtRequest::Interactive,[&](const AtResult&r){QVERIFY(r.ok());complete=true;});QTRY_VERIFY(complete);
        QCOMPARE(engine.transport().value("state").toString(),QString("cmux"));
        engine.close();QVERIFY(!peer.binary);
#else
        const auto port=engine.transport().value("pppPort").toString();QVERIFY(!port.isEmpty());
        const int client=::open(port.toLocal8Bit(),O_RDWR|O_NOCTTY|O_NONBLOCK);QVERIFY(client>=0);
        const QByteArray bytes=QByteArray::fromHex("007ef900ff")+QByteArray(700,'p');
        QCOMPARE(::write(client,bytes.constData(),bytes.size()),bytes.size());
        QTRY_COMPARE(peer.ppp,bytes);
        QByteArray echoed;char buffer[1024];
        QTRY_VERIFY(([&]{const auto n=::read(client,buffer,sizeof buffer);if(n>0)echoed.append(buffer,n);return echoed==bytes;})());
        ::close(client);
        peer.send(CmuxWire::frame(2,0x53)); // PPP disconnect must leave AT usable.
        QTRY_VERIFY(engine.transport().value("pppPort").toString().isEmpty());
        complete=false;engine.send("AT",AtRequest::Interactive,[&](const AtResult&r){QVERIFY(r.ok());complete=true;});QTRY_VERIFY(complete);
        peer.send(CmuxWire::frame(2,0x3f));
        QTRY_VERIFY(!engine.transport().value("pppPort").toString().isEmpty());
        engine.close();QVERIFY(!peer.binary);QVERIFY(engine.transport().value("pppPort").toString().isEmpty());
#endif
        peer.waitListening();
        QVERIFY(engine.open(peer.path,true,&error));complete=false;
        engine.send("AT",AtRequest::Interactive,[&](const AtResult&r){QVERIFY(r.ok());complete=true;});QTRY_VERIFY(complete);
        engine.close();
    }

    void flowControlAndLateWrites(){
        Peer peer;AtEngine engine;QString err;QVERIFY(engine.open(peer.path,true,&err));bool ready=false;
        engine.startCmux("AT#XCMUX=1",1,2,[&](bool ok,const QString&){ready=ok;});QTRY_VERIFY(ready);
        peer.pause(true);QTest::qWait(50);
        bool timedOut=false;engine.send("AT+MUSTNOTEXECUTE",AtRequest::Action,[&](const AtResult&r){QCOMPARE(r.status,AtResult::Status::Timeout);timedOut=true;},150);
        QTRY_VERIFY(timedOut);QVERIFY(!peer.received.contains("AT+MUSTNOTEXECUTE"));
        peer.pause(false);bool done=false;engine.send("AT",AtRequest::Action,[&](const AtResult&r){QVERIFY(r.ok());done=true;});QTRY_VERIFY(done);
        QVERIFY(!peer.received.contains("AT+MUSTNOTEXECUTE"));engine.close();
    }

    void recoveryAndRejection(){
        Peer peer;peer.binary=true;peer.opened={0,1,2};AtEngine engine;QString err;QVERIFY(engine.open(peer.path,true,&err));bool ready=false;
        engine.attachCmux(1,2,[&](bool ok,const QString&){ready=ok;});QTRY_VERIFY(ready);engine.close();QVERIFY(!peer.binary);
        peer.rejectChannel=1;bool failed=false;
        peer.waitListening();
        QVERIFY(engine.open(peer.path,true,&err));engine.startCmux("AT#XCMUX=1",1,2,[&](bool ok,const QString&why){QVERIFY(!ok);QVERIFY(!why.isEmpty());failed=true;});
        QTRY_VERIFY(failed);QVERIFY(!engine.isOpen());QVERIFY(!peer.binary);
    }
};

QTEST_GUILESS_MAIN(TstCmux)
#include "tst_cmux.moc"
