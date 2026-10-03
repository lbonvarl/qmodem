#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

namespace Tlv {

struct Node
{
    quint32 tag = 0;
    bool constructed = false;
    QByteArray value;
    QList<Node> children;

    const Node *find(quint32 t) const;          // direct child
    const Node *findDeep(quint32 t) const;      // depth-first
    QList<const Node *> findAll(quint32 t) const;
};

// Parses a sequence of BER-TLV objects. Constructed objects are parsed
// recursively. Returns false on truncated input (partial result kept).
bool parse(const QByteArray &data, QList<Node> *out);

QString tagHex(quint32 tag);

} // namespace Tlv

// GSMA SGP.22 ES10 helpers over raw APDUs (sent with AT+CGLA or AT+CSIM).
namespace Euicc {

inline constexpr const char *IsdrAid = "A0000005591010FFFFFFFF8900000100";

// STORE DATA (CLA 80, INS E2, P1 91 = last block, P2 00) wrapping an ES10 request.
QString storeDataApdu(const QByteArray &es10Request);
QString getEidApdu();             // BF3E 03 5C 01 5A
QString euiccInfo1Apdu();         // BF20 00
QString euiccInfo2Apdu();         // BF22 00
QString profilesInfoApdu();       // BF2D 00
QString getResponseApdu(int le);  // 00 C0 00 00 Le

// AT+CSIM path (modems without AT+CCHO/AT+CGLA): logical channels are opened
// with MANAGE CHANNEL and every APDU carries the channel in its class byte.
inline constexpr const char *ManageChannelOpenApdu = "0070000001"; // answer: <channel> 90 00
QString manageChannelCloseApdu(int channel);  // 00 70 80 <channel> 00
QString selectAidApdu(const QString &aid);    // 00 A4 04 00 <len> <aid>
// Puts a basic logical channel (1-3) into the class byte; empty when the
// channel cannot be encoded.
QString withChannel(const QString &apdu, int channel);

struct ApduResponse
{
    QByteArray data;
    quint16 sw = 0;
    bool valid = false;
};
// Splits "<data hex><sw1sw2>" as returned in +CGLA / +CSIM.
ApduResponse splitResponse(const QString &hex);

QString decodeIccid(const QByteArray &bcd);   // nibble-swapped BCD, F padding stripped
QString decodeEid(const QByteArray &es10Response);   // from BF3E response
QVariantList decodeProfiles(const QByteArray &es10Response, QString *error = nullptr);
QVariantMap decodeEuiccInfo2(const QByteArray &es10Response);

QString profileStateText(int state);
QString profileClassText(int cls);

} // namespace Euicc
