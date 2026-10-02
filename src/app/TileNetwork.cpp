#include "TileNetwork.h"

#include <QDir>
#include <QNetworkDiskCache>
#include <QNetworkRequest>
#include <QStandardPaths>

TileNetworkAccessManager::TileNetworkAccessManager(QObject *parent)
    : QNetworkAccessManager(parent)
{
    auto *cache = new QNetworkDiskCache(this);
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + QStringLiteral("/qmodem/tiles");
    QDir().mkpath(dir);
    cache->setCacheDirectory(dir);
    cache->setMaximumCacheSize(200LL * 1024 * 1024);
    setCache(cache);
}

QNetworkReply *TileNetworkAccessManager::createRequest(Operation op, const QNetworkRequest &request, QIODevice *data)
{
    QNetworkRequest r(request);
    r.setHeader(QNetworkRequest::UserAgentHeader,
                QStringLiteral("qmodem/%1 (+https://github.com/lbonvarl/qmodem)").arg(QStringLiteral(QMODEM_VERSION)));
    r.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::PreferCache);
    r.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    return QNetworkAccessManager::createRequest(op, r, data);
}

QNetworkAccessManager *TileNetworkFactory::create(QObject *parent)
{
    return new TileNetworkAccessManager(parent);
}
