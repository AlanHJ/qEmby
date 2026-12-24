#pragma once

#include "speechproviderutils.h"
#include <QNetworkAccessManager>

class OnlineSpeechClient : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
    QNetworkReply *transcribe(const SpeechProviderUtils::Connection &connection, const QByteArray &wave);

signals:
    void completed(QNetworkReply *reply, const QString &text, const QString &error, bool retryable);

private:
    QNetworkAccessManager m_network;
};
