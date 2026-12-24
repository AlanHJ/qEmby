#pragma once

#include <QByteArray>
#include <QList>
#include <QString>
#include <QUrl>

namespace AiProviderUtils {
struct Profile {
    QString id;       
    QString type;     
    QString name;
    QString baseUrl;
    QString model;
    QByteArray key;
    bool operator==(const Profile &) const = default;
    bool isLocalTranslation() const { return type == QStringLiteral("local-hymt"); }
    QUrl endpoint(const QString &resource) const;
    QString connectionError() const;
    QString validationError() const;
};

QList<Profile> presets();
QString iconPath(const QString &type);
QList<Profile> profiles();
QString activeId();
Profile profileById(const QString &id);
Profile activeProfile();
bool save(const Profile &profile);
void remove(const QString &id);
void setActive(const QString &id);
QString targetLanguage();
}
