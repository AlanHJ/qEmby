#include "onlinespeechclient.h"

#include <QDebug>
#include <QHttpMultiPart>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>

QNetworkReply *OnlineSpeechClient::transcribe(const SpeechProviderUtils::Connection &connection, const QByteArray &wave)
{
    QNetworkRequest request{connection.endpoint};
    if (!connection.key.isEmpty()) request.setRawHeader("Authorization", "Bearer " + connection.key);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(25000);

    QHttpPart audio;
    audio.setHeader(QNetworkRequest::ContentDispositionHeader,
                    QStringLiteral("form-data; name=\"file\"; filename=\"speech.wav\""));
    audio.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("audio/wav"));
    audio.setBody(wave);
    auto *body = new QHttpMultiPart(QHttpMultiPart::FormDataType);
    body->append(audio);
    if (!connection.model.isEmpty()) {
        QHttpPart model;
        model.setHeader(QNetworkRequest::ContentDispositionHeader, QStringLiteral("form-data; name=\"model\""));
        model.setBody(connection.model.toUtf8());
        body->append(model);
    }
    auto *reply = m_network.post(request, body);
    body->setParent(reply);
    qDebug() << "[AI subtitles] Online speech request | WAV bytes" << wave.size()
             << "| uses transcription model field" << !connection.model.isEmpty();

    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        const auto networkError = reply->error();
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        QString text;
        QString error;
        bool retryable = false;
        if (networkError != QNetworkReply::NoError || status < 200 || status >= 300) {
            const bool transportError = status == 0 || (status >= 200 && status < 300);
            error = transportError ? tr("Could not reach the speech recognition service.")
                                   : tr("Online speech recognition failed (HTTP %1).").arg(status);
            retryable = status == 408 || status == 429 || status >= 500 ||
                        (transportError && networkError != QNetworkReply::SslHandshakeFailedError);
        } else {
            const auto value = QJsonDocument::fromJson(reply->readAll()).object().value("text");
            if (value.isString()) text = value.toString().trimmed();
            else error = tr("The service returned an invalid speech recognition response.");
        }
        qDebug() << "[AI subtitles] Online speech response | HTTP" << status
                 << "| network error" << networkError << "| transcript characters" << text.size();
        emit completed(reply, text, error, retryable);
    });
    return reply;
}
