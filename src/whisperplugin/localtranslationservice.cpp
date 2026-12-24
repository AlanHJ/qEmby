#include "localtranslationservice.h"
#include "aisubtitleconfig.h"
#include "../plugins/aisubtitlesplugin.h"
#include "aiproviderutils.h"
#include <QCoreApplication>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QHostAddress>
#include <QDebug>

LocalTranslationService &LocalTranslationService::instance()
{
    static auto *service = new LocalTranslationService(QCoreApplication::instance());
    return *service;
}

LocalTranslationService::LocalTranslationService(QObject *parent) : QObject(parent)
{
    connect(QCoreApplication::instance(), &QCoreApplication::aboutToQuit, this, [this] {
        if (running()) {
            m_stopping = true;
            m_process.kill();
            m_process.waitForFinished(3000);
        }
    });
    m_network.setProxy(QNetworkProxy(QNetworkProxy::NoProxy));
    m_probeTimer.setSingleShot(true);
    m_process.setStandardOutputFile(QProcess::nullDevice());
    m_process.setStandardErrorFile(QProcess::nullDevice());
    connect(&m_probeTimer, &QTimer::timeout, this, &LocalTranslationService::probe);
    connect(&m_process, &QProcess::started, this, [this] { m_probeTimer.start(500); });
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) return;
        m_useLock.reset();
        setStatus(tr("Could not start llama-server. Check its executable and runtime libraries."));
    });
    connect(&m_process, &QProcess::finished, this, [this](int code) {
        ++m_generation;
        m_probeTimer.stop();
        if (m_retryOnCpu && !m_stopping && !m_ready) {
            m_retryOnCpu = false;
            m_timedOut = false;
            m_loadDeadline.setRemainingTime(180000);
            auto arguments = m_process.arguments();
            arguments << QStringLiteral("--device") << QStringLiteral("none")
                      << QStringLiteral("--gpu-layers") << QStringLiteral("0");
            m_process.setArguments(arguments);
            qWarning() << "[AI subtitles] GPU initialization failed, retrying local translation on CPU | exit code" << code;
            m_process.start();
            return setStatus(tr("Retrying local translation on CPU…"));
        }
        m_useLock.reset();
        qInfo() << "[AI subtitles] Local translation service exited | code" << code << "| requested stop" << m_stopping;
        m_ready = false;
        if (m_timedOut) return setStatus(tr("The translation model took too long to load."));
        setStatus(m_stopping ? tr("Stopped") : tr("llama-server exited (code %1). Check the model and runtime.").arg(code));
    });
}

QDir LocalTranslationService::directory() const
{
    return QDir(QDir(AiSubtitleConfig::storage().dataDirectory()).filePath(QStringLiteral("local-translation")));
}

QDir LocalTranslationService::modelDirectory() const
{
    const auto path = AiSubtitleConfig::get<QString>(ModelDirectoryKey);
    return path.isEmpty() ? directory() : QDir(path);
}

QString LocalTranslationService::model() const
{
    return AiSubtitleConfig::get<QString>(ModelKey);
}

QString LocalTranslationService::executable() const
{
    return AiSubtitleConfig::get<QString>(RuntimeKey);
}

bool LocalTranslationService::running() const
{
    return m_process.state() != QProcess::NotRunning;
}

void LocalTranslationService::setStatus(const QString &message)
{
    m_status = message;
    emit changed();
}

void LocalTranslationService::start(bool activate)
{
    if (running()) return;
    if (!QFileInfo(executable()).isExecutable() || !QFileInfo(model()).isFile())
        return setStatus(tr("Install the llama-server runtime and download the translation model."));
    directory().mkpath(".");
    auto lock = std::make_unique<QLockFile>(directory().filePath("service.lock"));
    lock->setStaleLockTime(0);
    if (!lock->tryLock()) return setStatus(tr("Local translation files are in use."));
    QTcpServer port;
    if (!port.listen(QHostAddress::LocalHost, 18083))
        return setStatus(tr("Local port 18083 is in use."));
    port.close();
    m_useLock = std::move(lock);
    ++m_generation;
    m_activate = activate;
    m_activationServer = AiSubtitleConfig::get<QString>(QEmbyAiSubtitles::ServerContext);
    m_stopping = false;
    m_timedOut = false;
    m_ready = false;
    m_loadDeadline.setRemainingTime(180000);
    const auto installedDirectory = directory().relativeFilePath(executable()).section('/', 0, 0);
    m_retryOnCpu = installedDirectory == QLatin1String(CudaDirectory) || installedDirectory == QLatin1String(VulkanDirectory);
    m_process.setWorkingDirectory(QFileInfo(executable()).absolutePath());
    m_process.start(executable(), {"-m", model(), "--host", "127.0.0.1", "--port", "18083",
                                   "-c", "4096", "--alias", "qemby-hymt"});
    setStatus(tr("Loading translation model…"));
}

void LocalTranslationService::probe()
{
    if (!running() || m_stopping) return;
    QNetworkRequest request{QUrl(QStringLiteral("http://127.0.0.1:18083/v1/models"))};
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    request.setTransferTimeout(2000);
    auto *reply = m_network.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, generation = m_generation] {
        reply->deleteLater();
        if (generation != m_generation || m_stopping || !running()) return;
        const auto models = QJsonDocument::fromJson(reply->readAll()).object().value("data").toArray();
        for (const auto &entry : models) {
            if (reply->error() != QNetworkReply::NoError || entry.toObject().value("id").toString() != "qemby-hymt") continue;
            m_ready = true;
            qInfo() << "[AI subtitles] Managed local translation model ready";
            if (m_activate) {
                AiProviderUtils::Profile profile{ProfileId, "local-hymt", tr("Managed local translation"),
                    "http://127.0.0.1:18083/v1", "qemby-hymt", {}};
                AiProviderUtils::save(profile);
                if (m_activationServer == AiSubtitleConfig::get<QString>(QEmbyAiSubtitles::ServerContext))
                    AiProviderUtils::setActive(profile.id);
            }
            setStatus(m_process.arguments().contains(QStringLiteral("--device"))
                          ? tr("Ready for offline translation on CPU") : tr("Ready for offline translation"));
            return;
        }
        if (m_loadDeadline.hasExpired()) {
            m_timedOut = true;
            m_process.kill();
        } else {
            m_probeTimer.start(1000);
        }
    });
}

void LocalTranslationService::stop()
{
    m_stopping = true;
    ++m_generation;
    m_ready = false;
    m_probeTimer.stop();
    if (AiProviderUtils::activeId() == ProfileId) AiProviderUtils::setActive({});
    if (running()) m_process.kill();
}
