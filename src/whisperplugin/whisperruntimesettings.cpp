#include "whisperruntimesettings.h"

#include "officialruntime.h"
#include "aisubtitleconfig.h"
#include <QComboBox>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFutureWatcher>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPushButton>
#include <QTemporaryDir>
#include <QtConcurrentRun>
#include <QVariant>
#include <QVBoxLayout>
#include <memory>

using OfficialWhisper::Backend;
using OfficialWhisper::RemoveResult;

WhisperRuntimeSettings::WhisperRuntimeSettings(QWidget *parent, const QEmbyPluginSettings::Ui &ui,
                                               const QByteArray &runtimeRoot, const InitialState &state)
    : QWidget(parent), m_ui(ui), m_runtimeRoot(runtimeRoot)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(10);
    layout->addWidget(ui.createCard(this, QStringLiteral(":/svg/dark/subtitle-lang.svg"), tr("Whisper runtime"),
        tr("With the CUDA runtime installed, local recognition prefers a supported NVIDIA GPU and falls back to the CPU with automatic thread allocation."),
        nullptr, {}, {}));

    QHBoxLayout *controls = nullptr;
    auto *row = ui.createRow(this, QStringLiteral(":/svg/dark/settings.svg"), &controls);
    layout->addWidget(row);

    m_backend = ui.createComboBox(row);
    m_backend->setAccessibleName(tr("Whisper backend"));
    m_backend->addItem(tr("CPU"), static_cast<int>(Backend::Cpu));
    const bool cudaRecommended = state.cudaRecommended;
    if (cudaRecommended || state.cuda.size >= 0) {
        m_backend->addItem(cudaRecommended ? tr("NVIDIA CUDA 12.4 (recommended)") : tr("NVIDIA CUDA 12.4"),
                           static_cast<int>(Backend::Cuda));
        if (cudaRecommended) m_backend->setCurrentIndex(1);
    }
    const int savedPackage = AiSubtitleConfig::get<int>(AiSubtitleConfig::RuntimePackage, -1);
    const int packageIndex = m_backend->findData(savedPackage);
    if (packageIndex >= 0) m_backend->setCurrentIndex(packageIndex);
    controls->addWidget(m_backend);

    m_status = ui.createLabel(row, false);
    controls->addWidget(m_status, 1);

    m_install = ui.createButton(row, tr("Install runtime"));
    m_checkUpdates = ui.createButton(row, tr("Check for updates"));
    m_remove = ui.createButton(row, tr("Delete"));
    controls->addWidget(m_install);
    controls->addWidget(m_checkUpdates);
    controls->addWidget(m_remove);
    displayStatus(m_backend->currentData().toInt() == static_cast<int>(Backend::Cuda) ? state.cuda : state.cpu);
    ui.expandRow(row);

    connect(m_backend, &QComboBox::currentIndexChanged, this, [this] {
        AiSubtitleConfig::set(AiSubtitleConfig::RuntimePackage, m_backend->currentData());
        refreshStatus();
    });
    connect(m_install, &QPushButton::clicked, this, &WhisperRuntimeSettings::installWhisper);
    connect(m_remove, &QPushButton::clicked, this, &WhisperRuntimeSettings::removeWhisper);
    connect(m_checkUpdates, &QPushButton::clicked, this, &WhisperRuntimeSettings::checkForUpdates);
}

void WhisperRuntimeSettings::setStatusText(const QString &text)
{
    m_ui.setLabelText(m_status, text);
}

void WhisperRuntimeSettings::refreshStatus()
{
    const auto backend = static_cast<Backend>(m_backend->currentData().toInt());
    displayStatus({OfficialWhisper::installed(backend, m_runtimeRoot.constData()),
                   OfficialWhisper::installedSize(backend, m_runtimeRoot.constData())});
}

void WhisperRuntimeSettings::displayStatus(Installation installation)
{
    m_backend->setEnabled(!m_busy);
    const auto backend = static_cast<Backend>(m_backend->currentData().toInt());
    const auto *package = OfficialWhisper::package(backend);
    const auto [installed, size] = installation;
    const auto build = QString::fromLatin1(package->build);
    m_install->setVisible(!installed && size < 0);
    m_remove->setVisible(size >= 0);
    m_checkUpdates->setVisible(installed);
    m_install->setEnabled(!m_busy);
    m_remove->setEnabled(!m_busy);
    m_checkUpdates->setEnabled(!m_busy);
    setStatusText(installed
        ? tr("Installed · %1 · %2").arg(build, locale().formattedDataSize(qMax<qint64>(0, size)))
        : size >= 0 ? tr("Incomplete installation · %1").arg(locale().formattedDataSize(size))
        : tr("Ready to install · %1 · %2").arg(build, locale().formattedDataSize(package->size)));
}

void WhisperRuntimeSettings::removeWhisper()
{
    if (m_busy) return;
    const auto backend = static_cast<Backend>(m_backend->currentData().toInt());
    if (!m_ui.confirmDeletion(this, tr("Delete Whisper runtime"),
            tr("Delete the %1 runtime? Downloaded models will be kept.").arg(m_backend->currentText()),
            tr("Delete"), tr("Cancel"))) return;

    m_busy = true;
    refreshStatus();
    auto *watcher = new QFutureWatcher<RemoveResult>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        const auto result = watcher->result();
        watcher->deleteLater();
        m_busy = false;
        refreshStatus();
        if (result == RemoveResult::InUse) {
            m_ui.showMessage(tr("Whisper is in use. Close all qEmby instances, then reopen qEmby and delete it before starting local recognition."), 6000);
        } else if (result == RemoveResult::Failed) {
            m_ui.showMessage(tr("Could not delete the Whisper runtime. Try again."), 2500);
        }
    });
    watcher->setFuture(QtConcurrent::run([backend, root = m_runtimeRoot] {
        return OfficialWhisper::removeRuntime(backend, root.constData());
    }));
}

void WhisperRuntimeSettings::checkForUpdates()
{
    if (m_busy) return;
    const auto backend = static_cast<Backend>(m_backend->currentData().toInt());
    const auto *package = OfficialWhisper::package(backend);
    m_busy = true;
    refreshStatus();
    m_checkUpdates->setText(tr("Checking for updates…"));
    QNetworkRequest request(QUrl(QStringLiteral("https://api.github.com/repos/ggml-org/whisper.cpp/releases?per_page=30")));
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(15000);
    request.setRawHeader("Accept", "application/vnd.github+json");
    request.setRawHeader("User-Agent", "qEmby");
    auto *reply = m_network.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, package] {
        reply->deleteLater();
        m_busy = false;
        m_checkUpdates->setText(tr("Check for updates"));
        refreshStatus();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto latest = status == 200 && reply->error() == QNetworkReply::NoError
            ? OfficialWhisper::newerRelease(reply->readAll(), *package) : std::nullopt;
        qInfo() << "[Whisper runtime] Update check | package" << package->archive
                << "| HTTP" << status << "| parsed" << latest.has_value() << "| newer build" << latest.value_or(QString());
        if (!latest) {
            m_ui.showMessage(tr("Could not check for Whisper runtime updates. Try again."), 2500);
        } else if (latest->isEmpty()) {
            m_ui.showMessage(tr("No newer official release was found for this Whisper package."), 2500);
        } else {
            m_ui.showMessage(tr("Official Whisper %1 is available. A compatible qEmby update is required to install it.").arg(*latest), 5000);
        }
    });
}

void WhisperRuntimeSettings::installWhisper()
{
    if (m_busy) return;
    const auto backend = static_cast<Backend>(m_backend->currentData().toInt());
    const auto *package = OfficialWhisper::package(backend);
    const auto scratch = std::make_shared<QTemporaryDir>();
    if (!scratch->isValid()) {
        setStatusText(tr("Could not install the Whisper runtime. Try again."));
        return;
    }
    const auto archivePath = scratch->filePath(QStringLiteral("whisper.zip"));
    auto *archive = new QFile(archivePath, this);
    if (!archive->open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
        archive->deleteLater();
        setStatusText(tr("Could not install the Whisper runtime. Try again."));
        return;
    }

    m_busy = true;
    refreshStatus();
    setStatusText(tr("Downloading the Whisper runtime…"));
    const QUrl url(QStringLiteral("https://github.com/ggml-org/whisper.cpp/releases/download/%1/%2")
        .arg(QString::fromLatin1(package->build), QString::fromLatin1(package->archive)));
    QNetworkRequest request(url);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(30000);
    qInfo() << "[Whisper runtime] Downloading" << package->build << package->archive;
    auto *reply = m_network.get(request);
    archive->setParent(reply);
    reply->setReadBufferSize(1024 * 1024);
    const auto writeAvailable = [reply, archive, size = package->size] {
        const auto bytes = reply->readAll();
        return archive->pos() + bytes.size() <= size && archive->write(bytes) == bytes.size();
    };
    connect(reply, &QIODevice::readyRead, this, [reply, writeAvailable] {
        if (!writeAvailable()) reply->abort();
    });
    connect(reply, &QNetworkReply::downloadProgress, this, [this, size = package->size](qint64 received, qint64) {
        const qint64 percent = qBound(qint64{0}, received * 100 / size, qint64{100});
        setStatusText(tr("Downloading the %1 runtime · %2%").arg(QStringLiteral("Whisper")).arg(percent));
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, archive, scratch, writeAvailable, backend, package] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const bool complete = status == 200 && reply->error() == QNetworkReply::NoError && writeAvailable() &&
            archive->size() == package->size && archive->flush();
        archive->close();
        if (!complete) {
            qWarning() << "[Whisper runtime] Download incomplete | HTTP" << status << "| error" << reply->error();
            m_busy = false;
            refreshStatus();
            setStatusText(tr("Could not install the Whisper runtime. Try again."));
            return;
        }
        setStatusText(tr("Verifying and installing the Whisper runtime…"));
        auto *watcher = new QFutureWatcher<bool>(this);
        connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, package] {
            const bool installed = watcher->result();
            watcher->deleteLater();
            m_busy = false;
            refreshStatus();
            m_ui.showMessage(installed
                ? tr("Installed · %1. Restart qEmby to use the runtime.").arg(QString::fromLatin1(package->build))
                : tr("Could not install the Whisper runtime. Try again."), 2500);
        });
        watcher->setFuture(QtConcurrent::run([backend, root = m_runtimeRoot, scratch] {
            const auto path = scratch->filePath(QStringLiteral("whisper.zip")).toUtf8();
            return OfficialWhisper::install(backend, root.constData(), path.constData());
        }));
    });
}
