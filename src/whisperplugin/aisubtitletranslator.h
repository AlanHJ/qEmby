#pragma once

#include "aiproviderutils.h"
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QStringList>

class AiSubtitleTranslator : public QObject
{
    Q_OBJECT
public:
    struct Context {
        QString mediaTitle;
        QStringList recentLines;
    };

    explicit AiSubtitleTranslator(QObject *parent = nullptr);
    QNetworkReply *translate(const AiProviderUtils::Profile &profile, const QString &language,
                             const QString &text, const Context &context = {});
    QNetworkReply *listModels(const AiProviderUtils::Profile &profile, const QString &afterId = QString());
signals:
    void completed(QNetworkReply *request, const QString &translation, const QString &error);
    void modelsReceived(QNetworkReply *request, const QStringList &ids, const QString &next, const QString &error);
private:
    QNetworkRequest requestFor(const AiProviderUtils::Profile &profile, const QString &resource) const;
    QNetworkAccessManager m_network;
    QNetworkAccessManager m_localNetwork;
};
