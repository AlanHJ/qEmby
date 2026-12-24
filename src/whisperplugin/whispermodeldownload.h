#pragma once

#include "whispermodelutils.h"
#include <QCryptographicHash>
#include <QLockFile>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSaveFile>
#include <memory>

class WhisperModelDownload : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
    ~WhisperModelDownload() override;
    bool running() const { return m_reply != nullptr; }
    void start(const WhisperModelUtils::Model &model, const QString &directory);
    void start(const QUrl &url, const QString &path, qint64 bytes, QByteArray sha256);
    void cancel();
signals:
    void progress(int percent);
    void finished(const QString &error);
private:
    bool writeAvailable(qint64 expectedBytes);
    QNetworkAccessManager m_network;
    QNetworkReply *m_reply = nullptr;
    std::unique_ptr<QLockFile> m_lock;
    QSaveFile m_file;
    QCryptographicHash m_hash{QCryptographicHash::Sha256};
    bool m_cancelled = false;
    bool m_writeFailed = false;
};
