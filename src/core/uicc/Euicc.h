#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>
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
QString configuredAddressesApdu(); // BF3C 00
QString listNotificationApdu();   // BF28 00
QString getResponseApdu(int le);  // 00 C0 00 00 Le
// SGP.32 (IoT eUICC with an eIM)
QString eimConfigurationApdu();     // BF55 00
QString connectivityParametersApdu(); // BF5F 00
QString euiccPackageResultsApdu();  // BF2B 04 A0 02 82 00: RetrieveNotificationsList of eUICC package results

// AT+CSIM path (modems without AT+CCHO/AT+CGLA): logical channels are opened
// with MANAGE CHANNEL and every APDU carries the channel in its class byte.
inline constexpr const char *ManageChannelOpenApdu = "0070000001"; // answer: <channel> 90 00
QString manageChannelCloseApdu(int channel);  // 00 70 80 <channel> 00
QString selectAidApdu(const QString &aid);    // 00 A4 04 00 <len> <aid>
// Puts a logical channel into the class byte: 0-3 in its two low bits, 4-19
// in the further interindustry encoding (claWithChannel); empty when the
// channel cannot be encoded.
QString withChannel(const QString &apdu, int channel);
// The command with its Le set to `le`, as a 6Cxx answer asks; empty when it
// is not a short APDU.
QString withLe(const QString &apdu, int le);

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
// svn, ciVerification and ciSigning (certificate issuer key ids, hex).
QVariantMap decodeEuiccInfo1(const QByteArray &es10Response);
// defaultDp (empty when unset), rootDs.
QVariantMap decodeConfiguredAddresses(const QByteArray &es10Response);
// Pending notifications: [{seqNumber, operation, address, iccid}].
QVariantList decodeNotifications(const QByteArray &es10Response, QString *error = nullptr);
// install, enable, disable, delete from a NotificationEvent bit string.
QStringList notificationEvents(const QByteArray &bitString);
// The certificate issuer behind a key id, when known ("GSMA CI (live)", …).
QString ciName(const QString &keyId);

QString profileStateText(int state);
QString profileClassText(int cls);

// ---- SGP.32: the eIM (eSIM IoT remote Manager) and its eUICC packages

// GetEimConfigurationData: [{eimId, eimFqdn, eimIdType, eimIdTypeText,
// counterValue, associationToken, keyType ("publicKey"/"certificate"),
// key (DER hex: SubjectPublicKeyInfo or Certificate), keyFingerprint,
// tlsType, tlsKey, protocols (["https-retrieve", …]), euiccCiPKId,
// indirectProfileDownload}]. `ok` is false when the card does not answer one
// (an SGP.22 eUICC).
QVariantList decodeEimConfiguration(const QByteArray &es10Response, bool *ok = nullptr);
// GetConnectivityParameters: available, httpParams (hex) or error, errorText.
QVariantMap decodeConnectivityParameters(const QByteArray &es10Response);
// RetrieveNotificationsList of eUICC package results, for the eIM:
// [{kind ("result", "error", "unsignedError"), eimId, counterValue,
// seqNumber, results (["enable: ok", …]), errorCode, errorText}].
QVariantList decodeEuiccPackageResults(const QByteArray &es10Response, QString *error = nullptr);
// "enable", "rollback", … for an EuiccResultData tag, with its result code.
QString euiccResultText(quint32 tag, int code);
QString eimIdTypeText(int type);
// eimSupportedProtocol bits: https-retrieve, coaps-retrieve, https-inject,
// coaps-inject, proprietary.
QStringList eimProtocols(const QByteArray &bitString);

// ESipa ProfileDownloadTriggerRequest (BF54) for `ipa process`: a download
// from an activation code ("1$fqdn$matchingId…"), from the default SM-DP+
// (empty code, smds false) or by SM-DS discovery (smds true, optional
// address in `code`).
QByteArray profileDownloadTrigger(const QString &code, bool smds = false);
// The JSON `ipa process` takes: a GetEimPackageResponse holding `der`
// (an EuiccPackageRequest, IpaEuiccDataRequest or ProfileDownloadTriggerRequest).
QByteArray eimPackageJson(const QByteArray &der);
// An EimPackageResult as `ipa process` returns it (DER): type
// (profileDownloadTriggerResult, euiccPackageResult, ipaEuiccDataResponse,
// eimPackageError), ok, and for a download iccid, errorText.
QVariantMap decodeEimPackageResult(const QByteArray &der);
// ProfileInstallationResult (BF37): ok, iccid, aid, bppCommandId, errorReason, errorText.
QVariantMap decodeProfileInstallationResult(const Tlv::Node &pir);

// ---- Command APDUs as the eSIM bridge sees them (ISO/IEC 7816-4, short form)

struct Apdu
{
    quint8 cla = 0, ins = 0, p1 = 0, p2 = 0;
    QByteArray data;
    int le = -1; // -1: no Le field; 0 is sent as 00 (256)
    bool valid = false;
};
Apdu parseApdu(const QByteArray &bytes);

// Logical channel carried by a class byte: 0-3 in the first interindustry
// encoding, 4-19 in the further one (proprietary classes use the same bits).
int claChannel(quint8 cla);
// The class byte moved to `channel` (0-19), keeping the proprietary,
// command-chaining and secure-messaging bits.
quint8 claWithChannel(quint8 cla, int channel);

// ---- ES10 requests (STORE DATA payloads, SGP.22 and SGP.32)

// First tag and lengths of a BER-TLV object; false when the header is cut short.
bool tlvHeader(const QByteArray &data, quint32 *tag, int *headerSize, qint64 *valueSize);
// Tag of the ES10 request starting the payload (BF3E…), 0 when unparsable.
quint32 es10Tag(const QByteArray &data);
// "GetEID", "EnableProfile", …; the tag in hex when unknown.
QString es10Name(quint32 tag);
// Requests that only read the eUICC (EID, profiles, EuiccInfo, addresses,
// notification lists, RAT, IPA/eIM data, certificates).
bool es10IsRead(quint32 tag);

} // namespace Euicc
