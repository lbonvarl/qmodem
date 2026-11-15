#pragma once

// The Qmodem.Core QML module, declared at build time so that qmllint and
// qmlcachegen know every type QML uses. The classes stay free of QML macros:
// these foreign declarations register them.

#include <QtQml/qqmlregistration.h>

#include "AppContext.h"
#include "LineChart.h"
#include "SkyPlot.h"
#include "Theme.h"

#include "at/AtEngine.h"
#include "controller/GnssController.h"
#include "controller/ModemController.h"
#include "device/SerialPorts.h"
#include "esim/EsimService.h"
#include "library/CommandLibrary.h"
#include "system/ModemManagerClient.h"
#include "system/NetStats.h"
#include "system/NetworkManagerClient.h"
#include "system/Notifier.h"
#include "system/SystemStatus.h"
#include "terminal/TerminalModel.h"
#include "util/Series.h"
#include "util/Settings.h"

class QJSEngine;
class QQmlEngine;

namespace QmlTypes {
// The instances behind the App and Theme singletons; set before the engine loads QML.
void setInstances(AppContext *app, Theme *theme);
}

struct AppSingleton
{
    Q_GADGET
    QML_FOREIGN(AppContext)
    QML_NAMED_ELEMENT(App)
    QML_SINGLETON
public:
    static AppContext *create(QQmlEngine *, QJSEngine *);
};

struct ThemeSingleton
{
    Q_GADGET
    QML_FOREIGN(Theme)
    QML_NAMED_ELEMENT(Theme)
    QML_SINGLETON
public:
    static Theme *create(QQmlEngine *, QJSEngine *);
};

struct LineChartType
{
    Q_GADGET
    QML_FOREIGN(LineChart)
    QML_NAMED_ELEMENT(LineChart)
};

struct SkyPlotType
{
    Q_GADGET
    QML_FOREIGN(SkyPlot)
    QML_NAMED_ELEMENT(SkyPlot)
};

// Reached through App's properties; QML never creates them.
struct AtEngineType
{
    Q_GADGET
    QML_FOREIGN(AtEngine)
    QML_ANONYMOUS
};

struct CommandLibraryType
{
    Q_GADGET
    QML_FOREIGN(CommandLibrary)
    QML_ANONYMOUS
};

struct EsimServiceType
{
    Q_GADGET
    QML_FOREIGN(EsimService)
    QML_ANONYMOUS
};

struct GnssControllerType
{
    Q_GADGET
    QML_FOREIGN(GnssController)
    QML_ANONYMOUS
};

struct ModemControllerType
{
    Q_GADGET
    QML_FOREIGN(ModemController)
    QML_ANONYMOUS
};

struct ModemManagerClientType
{
    Q_GADGET
    QML_FOREIGN(ModemManagerClient)
    QML_ANONYMOUS
};

struct NetStatsType
{
    Q_GADGET
    QML_FOREIGN(NetStats)
    QML_ANONYMOUS
};

struct NetworkManagerClientType
{
    Q_GADGET
    QML_FOREIGN(NetworkManagerClient)
    QML_ANONYMOUS
};

struct NotifierType
{
    Q_GADGET
    QML_FOREIGN(Notifier)
    QML_ANONYMOUS
};

struct SerialPortsType
{
    Q_GADGET
    QML_FOREIGN(SerialPorts)
    QML_ANONYMOUS
};

struct SeriesType
{
    Q_GADGET
    QML_FOREIGN(Series)
    QML_ANONYMOUS
};

struct SettingsType
{
    Q_GADGET
    QML_FOREIGN(Settings)
    QML_ANONYMOUS
};

struct SystemStatusType
{
    Q_GADGET
    QML_FOREIGN(SystemStatus)
    QML_ANONYMOUS
};

struct TerminalModelType
{
    Q_GADGET
    QML_FOREIGN(TerminalModel)
    QML_ANONYMOUS
};
