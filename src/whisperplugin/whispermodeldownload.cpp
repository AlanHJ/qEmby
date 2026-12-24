#include "whispermodeldownload.h"
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <utility>

WhisperModelDownload::~WhisperModelDownload()
{
    if (m_reply) {
        disconnect(m_reply, nullptr, this, nullptr);
        m_reply->abort();
    }
}

void WhisperModelDownload::start(const WhisperModelUtils::Model &model, const QString &directory)
{
    start(WhisperModelUtils::downloadUrl(model), WhisperModelUtils::filePath(model, directory), model.bytes, model.sha256);
}

void WhisperModelDownload::start(const QUrl &url, const QString &path, qint64 bytes, QByteArray sha256)
{
    if (running()) return;
    const auto directory = QFileInfo(path).absolutePath();
    const auto writeError = tr("Could not write to the model folder. Choose a writable folder.");
    if (!QDir().mkpath(directory) || !QFileInfo(directory).isWritable()) {
        emit finished(writeError);
        return;
    }
    auto lock = std::make_unique<QLockFile>(path + QStringLiteral(".lock"));
    lock->setStaleLockTime(0);
    if (!lock->tryLock()) {
        emit finished(lock->error() == QLockFile::LockFailedError
                          ? tr("Another instance is downloading this model.")
                          : writeError);
        return;
    }
    const QFileInfo destination(path);
    if (destination.exists() || destination.isSymLink()) {
        lock.reset();
        emit finished(tr("A file with this model name already exists. Choose a different save location."));
        return;
    }
    m_file.setFileName(path);
    if (!m_file.open(QIODevice::WriteOnly)) {
        lock.reset();
        emit finished(writeError);
        return;
    }
    m_lock = std::move(lock);
    m_cancelled = false;
    m_writeFailed = false;
    m_hash.reset();
    qInfo() << "[AI subtitles] Downloading verified file" << QFileInfo(m_file.fileName()).fileName() << "| bytes" << bytes;
    QNetworkRequest request{url};
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(60000);
    m_reply = m_network.get(request);
    m_reply->setReadBufferSize(1024 * 1024);
    connect(m_reply, &QIODevice::readyRead, this, [this, bytes] {
        if (!writeAvailable(bytes)) {
            m_writeFailed = true;
            m_reply->abort();
        }
    });
    connect(m_reply, &QNetworkReply::downloadProgress, this, [this, bytes](qint64 received, qint64) {
        emit progress(static_cast<int>(qBound(qint64{0}, received * 100 / bytes, qint64{100})));
    });
    connect(m_reply, &QNetworkReply::finished, this, [this, bytes, sha256] {
        QString error;
        if (!m_cancelled) {
            if (m_writeFailed || m_reply->error() != QNetworkReply::NoError || !writeAvailable(bytes) ||
                m_file.pos() != bytes || m_hash.result().toHex() != sha256 || !m_file.commit())
                error = tr("The model download failed or the file did not pass verification. Please retry.");
        }
        if (m_file.isOpen()) {
            m_file.cancelWriting();
            m_file.commit(); 
        }
        qInfo() << "[AI subtitles] File download finished" << QFileInfo(m_file.fileName()).fileName()
                << "| cancelled" << m_cancelled << "| saved" << (!m_cancelled && error.isEmpty())
                << "| network error" << m_reply->error();
        m_reply->deleteLater();
        m_reply = nullptr;
        m_lock.reset();
        emit finished(error);
    });
    emit progress(0);
}

bool WhisperModelDownload::writeAvailable(qint64 expectedBytes)
{
    if (!m_reply->bytesAvailable()) return true;
    const auto bytes = m_reply->readAll();
    if (m_file.pos() + bytes.size() > expectedBytes || m_file.write(bytes) != bytes.size()) return false;
    m_hash.addData(bytes);
    return true;
}

void WhisperModelDownload::cancel()
{
    if (!running()) return;
    m_cancelled = true;
    m_reply->abort();
}
