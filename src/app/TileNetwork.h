#pragma once

#include <QNetworkAccessManager>
#include <QQmlNetworkAccessManagerFactory>

// Network access for QML Image tiles: identifies qmodem with a proper
// User-Agent (OSM tile usage policy) and keeps a 200 MB disk cache in
// ~/.cache/qmodem/tiles (%LOCALAPPDATA%\cache\qmodem\tiles on Windows) so
// panning revisits do not refetch.
class TileNetworkAccessManager : public QNetworkAccessManager
{
public:
    explicit TileNetworkAccessManager(QObject *parent = nullptr);
    static QString cacheDirectory();

protected:
    QNetworkReply *createRequest(Operation op, const QNetworkRequest &request, QIODevice *data) override;
};

class TileNetworkFactory : public QQmlNetworkAccessManagerFactory
{
public:
    QNetworkAccessManager *create(QObject *parent) override;
};
