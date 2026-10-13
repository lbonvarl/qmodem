#pragma once

#include <QByteArray>
#include <QString>

#include <functional>

// Logical-channel access to the UICC for the eSIM bridge. ModemController
// implements it over AT+CCHO/AT+CGLA or AT+CSIM with MANAGE CHANNEL; tests
// use a fake.
class EuiccLink
{
public:
    virtual ~EuiccLink() = default;

    // False while no modem session can carry APDUs.
    virtual bool linkReady() const = 0;

    // Opens a logical channel and selects `aid`. `selectResponse` is the
    // SELECT answer (data + status word) when the transport returns one; it
    // is empty over AT+CCHO. `channel` is 0 on failure.
    virtual void openLogicalChannel(const QByteArray &aid,
                                    std::function<void(int channel, const QByteArray &selectResponse,
                                                       const QString &error)> done) = 0;
    virtual void closeLogicalChannel(int channel, std::function<void()> done) = 0;

    // One command APDU, class byte without channel bits, on `channel`. The
    // response is data + status word; 61xx is returned as is (the caller
    // sends GET RESPONSE). `error` is set when the modem did not deliver one;
    // `refused` then says the modem turned the command down at once (ERROR,
    // +CME ERROR), so the card never saw it, unlike a timeout or an ERROR
    // after a long wait.
    virtual void transmitApdu(int channel, const QByteArray &apdu,
                              std::function<void(const QByteArray &response, const QString &error, bool refused)> done) = 0;
};
