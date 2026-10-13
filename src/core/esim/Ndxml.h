#pragma once

#include <QList>
#include <QMap>
#include <QString>
#include <QStringDecoder>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>

// Output of the Kigen SDK tools with KDM_OUTPUT_FORMAT=xml ("NDXML"): one
// top-level element per result, <request> first and <exit> last, prompts on
// standard error. Attributes are escaped; element bodies are not (a log line
// may hold '<'), <data> may be written in several chunks over several lines
// (common_out_data) and the confirmation-code
// prompt is plain text without a newline.
namespace Ndxml {

struct Record
{
    // request, data, info, log, error, response, exit, prompt; "text" for a
    // line that is not an element.
    QString element;
    QMap<QString, QString> attributes;
    QString content; // inner text or markup; the line itself for "text"
    bool fromStderr = false;

    QString attribute(const QString &name) const { return attributes.value(name); }
    QVariantMap toMap() const;
};

// Splits a stream into records as bytes arrive.
class Reader
{
public:
    explicit Reader(bool fromStderr = false) : m_stderr(fromStderr) {}

    QList<Record> feed(const QByteArray &bytes);
    // Whatever is left once the stream ended, as text.
    QList<Record> finish();
    // A partial line that is not markup: a prompt waiting for input.
    QString pendingText() const;
    void dropPendingText();

private:
    QStringDecoder m_decoder { QStringDecoder::Utf8 };
    QString m_buffer;
    bool m_stderr = false;
};

QString unescape(const QString &text);

// ASN.1 XER as the tools print it (ProfileInfo, EUICCInfo1/2, RAT) to nested
// values: an element with children becomes a map (a repeated child, a list),
// a leaf its text, and an element holding one empty element that element's
// name (<false/>, <enabled/>). Several top-level elements give a map of them.
QVariant xer(const QString &xml);
// A value that may be one item or a list of them, as a list.
QVariantList list(const QVariant &value);

// ---- Results of `lpa` commands

// One ProfileInfo, with the keys of Euicc::decodeProfiles (iccid, isdpAid,
// state, stateText, enabled, nickname, provider, name, class, classText) plus
// iconType, icon (hex), policyRules and fallback.
QVariantMap profile(const QVariant &profileInfo);
QVariantList profiles(const QList<Record> &records);
// `lpa config`: defaultDp, rootDs.
QVariantMap configuredAddresses(const QList<Record> &records);
// `lpa info`: EUICCInfo1 and EUICCInfo2 as nested maps. `ipa info` adds
// GetConnectivityParametersResponse, GetEimConfigurationDataResponse,
// EuiccConfiguredAddressesResponse and GetCertsResponse.
QVariantMap euiccInfo(const QList<Record> &records);
// `ipa list`: the eIM configurations with the keys of
// Euicc::decodeEimConfiguration (eimId, eimFqdn, eimIdType, eimIdTypeText,
// counterValue, keyType, tlsKeyType, protocols, euiccCiPKId,
// indirectProfileDownload).
QVariantMap eim(const QVariant &eimConfigurationData);
QVariantList eims(const QList<Record> &records);
// The program that wrote the records ("lpa", "ipa"), from <request>.
QString program(const QList<Record> &records);
// `lpa discover`: [{index, eventId, server}].
QVariantList events(const QList<Record> &records);
// The decoded result of `command` (getEid: eid, listProfiles: profiles,
// config: addresses, info: info, rat: rat, discover: events); empty otherwise.
// For `ipa`: getEid: eid, list: eims, poll: packages, process: result (the
// EimPackageResult, see Euicc::decodeEimPackageResult) and output (its JSON),
// eis: file, and the SGP.32 result code of single operations: code, text.
QVariantMap decode(const QString &command, const QList<Record> &records);

} // namespace Ndxml
