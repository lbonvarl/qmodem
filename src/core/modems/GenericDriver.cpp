#include "modems/GenericDriver.h"

#include "ec25/Ec25Parsers.h"

QList<DriverStep> GenericDriver::steps(const QString &group) const
{
    if (group == QLatin1String("identity")) {
        return { Common3gpp::ati(),
                 { QStringLiteral("AT+CGMR"), [](const AtResult &r, ModemState &s) {
                       if (r.ok()) s.identity.insert(QStringLiteral("firmware"), Ec25Parsers::firstPlainLine(r.lines));
                   } },
                 Common3gpp::cgsn() };
    }
    if (group == QLatin1String("sim"))
        return { Common3gpp::cpin(), Common3gpp::clck(), Common3gpp::cimi(), Common3gpp::cnum(), Common3gpp::csca() };
    if (group == QLatin1String("config")) return { Common3gpp::cfun() };
    if (group == QLatin1String("fast")) return { Common3gpp::csqSignal() };
    if (group == QLatin1String("packet")) return Common3gpp::packet();
    if (group == QLatin1String("medium")) {
        QList<DriverStep> st = Common3gpp::registration();
        st << Common3gpp::cops();
        st += Common3gpp::packet();
        return st;
    }
    if (group == QLatin1String("slow")) return { Common3gpp::cclk(), Common3gpp::cpin(), Common3gpp::cfun() };
    return {};
}

QVariantMap GenericDriver::capabilities(const ModemState &) const
{
    return {
        { QStringLiteral("bandEditor"), QString() },
        { QStringLiteral("ratModes"), QVariantList() },
        { QStringLiteral("operatorScan"), true },
        { QStringLiteral("gnss"), QString() },
        { QStringLiteral("euicc"), true },
        { QStringLiteral("rebootCommand"), QStringLiteral("AT+CFUN=1,1") },
    };
}
