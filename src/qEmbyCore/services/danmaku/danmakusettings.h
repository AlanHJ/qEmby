#ifndef DANMAKUSETTINGS_H
#define DANMAKUSETTINGS_H

#include "../../models/danmaku/danmakumodels.h"

#include <QList>
#include <QString>


struct DanmakuMatchPreferences {
    DanmakuMatchPreferences() = default;
    explicit DanmakuMatchPreferences(const QString &serverId);
    bool compareSources() const { return mostComments || !preferredEndpoint.isEmpty(); }
    QString cacheKey() const;

    bool mostComments = false;
    QString preferredEndpoint;
    QString sourceMode;
};

class QEMBYCORE_EXPORT DanmakuSettings final
{
public:
    static DanmakuServerDefinition builtInOfficialDandanplayServer();
    static QList<DanmakuServerDefinition> loadServers(QString serverId);
    static DanmakuServerDefinition selectedServer(QString serverId);
    static QString selectedServerId(QString serverId);
    static void saveServers(QString serverId,
                            QList<DanmakuServerDefinition> servers,
                            QString selectedServerId);
};

#endif 
