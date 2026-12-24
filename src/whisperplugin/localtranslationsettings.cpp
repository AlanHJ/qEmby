#include "localtranslationsettings.h"
#include "localtranslationservice.h"
#include "aisubtitleconfig.h"
#ifdef QEMBY_OFFICIAL_WHISPER
#include "officialruntime.h"
#endif
#include <QFutureWatcher>
#include <QtConcurrentRun>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QComboBox>
#include <QCoreApplication>
#include <QDirIterator>
#include <QFileDialog>
#include <QDesktopServices>
#include <QFile>
#include <QHBoxLayout>
#include <QLabel>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStyle>
#include <limits>
#include <QLocale>
#include <QPushButton>
#include <QVBoxLayout>

namespace {
constexpr char backendKey[] = "ai/ui/translation_runtime_backend";
struct Package { const char *file; qint64 bytes; const char *hash; };
#if defined(Q_OS_WIN) && defined(Q_PROCESSOR_X86_64)
constexpr Package runtime{"llama-b8100-bin-win-cpu-x64.zip", 31022080, "5e341b8f855e62ca740b397ed162ccf4e4e1f3a6126415d65a6bc68dc39afc73"};
#elif defined(Q_OS_MACOS) && defined(Q_PROCESSOR_ARM_64)
constexpr Package runtime{"llama-b8100-bin-macos-arm64.tar.gz", 30382483, "931748fe92a0f5f9874bd35726a0a07c81b4f676971b9e1174e0e09b1a18aee8"};
#elif defined(Q_OS_MACOS) && defined(Q_PROCESSOR_X86_64)
constexpr Package runtime{"llama-b8100-bin-macos-x64.tar.gz", 86120936, "364ca3cdd6e455f31ed830766ef81aa45e146d449aee6f10f106cee3a639475e"};
#elif defined(Q_OS_LINUX) && defined(Q_PROCESSOR_X86_64)
constexpr Package runtime{"llama-b8100-bin-ubuntu-x64.tar.gz", 24652735, "b3904681289ef2e380f9bbe9649a1ade7944b79ac6b05376bdd4505caaa410cd"};
#else
constexpr Package runtime{"", 0, ""};
#endif
constexpr Package vulkanRuntime{"llama-b8100-bin-ubuntu-vulkan-x64.tar.gz", 41535031, "28ccf503b7a9b624508e7366d0d06439ebc045251e5da814ca35b6afdb7dcbc7"};
constexpr Package cudaRuntime{"llama-b8100-bin-win-cuda-12.4-x64.zip", 220001953, "2d98d5f7c3c0fa70447b3cb79a81b02d1dadb909801da4976da6afa5a07a29e1"};
constexpr Package cudaLibraries{"cudart-llama-bin-win-cuda-12.4-x64.zip", 391443627, "8c79a9b226de4b3cacfd1f83d24f962d0773be79f1e7b75c6af4ded7e32ae1d6"};
constexpr Package model{"HY-MT1.5-1.8B-Q8_0.gguf", 1908528288, "6789b06d0902f2f5312c0e1703d56ccbddfcfb6c653d22519b7c720f7db9a98e"};
}

LocalTranslationSettings::LocalTranslationSettings(QWidget *parent, const QEmbyPluginSettings::Ui &ui)
    : QWidget(parent), m_ui(ui)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto &service = LocalTranslationService::instance();
    m_start = ui.createButton(this, {});
    layout->addWidget(ui.createCard(this, ":/svg/dark/subtitle-lang.svg", tr("Local offline translation"),
        tr("Install llama-server and download the Hy-MT GGUF model. Starting the service enables it as your translation provider."),
        m_start, {}, {}));
    const auto add = [&](const QString &title, QLabel *&path, QPushButton *&install, bool engine) {
        QHBoxLayout *controls = nullptr;
        auto *row = ui.createRow(this, engine ? ":/svg/dark/settings.svg" : ":/svg/dark/subtitle-lang.svg", &controls);
#if defined(QEMBY_OFFICIAL_WHISPER) || (defined(Q_OS_LINUX) && defined(Q_PROCESSOR_X86_64))
        if (engine) {
            m_backend = ui.createComboBox(row);
            m_backend->setAccessibleName(tr("Translation runtime backend"));
            m_backend->addItem(tr("Recommended"), QStringLiteral("auto"));
            m_backend->addItem(tr("CPU"), QStringLiteral("cpu"));
#ifdef QEMBY_OFFICIAL_WHISPER
            m_backend->addItem(tr("NVIDIA CUDA"), QStringLiteral("cuda"));
#else
            m_backend->addItem(tr("Vulkan GPU"), QStringLiteral("vulkan"));
#endif
            const auto saved = AiSubtitleConfig::get<QString>(backendKey, QStringLiteral("auto"));
            m_backend->setCurrentIndex(qMax(0, m_backend->findData(saved)));
            controls->addWidget(m_backend);
            connect(m_backend, &QComboBox::activated, this, [this] {
                m_update = {};
                m_message.clear();
                AiSubtitleConfig::set(backendKey, m_backend->currentData());
                refresh();
            });
        }
#endif
        auto *heading = new QLabel(title, row);
        heading->setObjectName(QStringLiteral("SettingsCardTitle"));
        controls->addWidget(heading);
        if (engine) m_runtimeHeading = heading;
        path = ui.createLabel(row, false);
        controls->addWidget(path, 1);
        const auto bytes = engine ? runtime.bytes : model.bytes;
        if (bytes > 0) {
            auto *size = new QLabel(locale().formattedDataSize(bytes, 1), row);
            if (engine) m_runtimeSize = size;
            size->setObjectName(QStringLiteral("SettingsCardDesc"));
            size->setToolTip(tr("Download size"));
            controls->addWidget(size);
        }
        if (!engine) {
            m_modelRow = row;
            m_modelStatus = new QLabel(row);
            m_modelStatus->setObjectName(QStringLiteral("WhisperModelStatus"));
            controls->addWidget(m_modelStatus);
        }
        install = ui.createButton(row, engine ? tr("Install runtime") : tr("Download model"));
        controls->addWidget(install);
        if (engine) {
            m_checkUpdates = ui.createButton(row, QCoreApplication::translate("WhisperRuntimeSettings", "Check for updates"));
            controls->addWidget(m_checkUpdates);
            connect(m_checkUpdates, &QPushButton::clicked, this, [this] {
                if (m_update.build > installedBuild()) download(true, true);
                else checkForUpdates();
            });
        }
        auto *remove = ui.createButton(row, tr("Delete"));
        if (engine) m_removeRuntime = remove;
        else m_removeModel = remove;
        controls->addWidget(remove);
        connect(remove, &QPushButton::clicked, this, [this, engine] { removeManaged(engine); });
        layout->addWidget(row);
        ui.expandRow(row);
        connect(install, &QPushButton::clicked, this, [this, engine] { download(engine); });
    };
    QHBoxLayout *directoryControls = nullptr;
    auto *directoryRow = ui.createRow(this, ":/svg/dark/folder.svg", &directoryControls);
    auto *directoryLabels = new QVBoxLayout;
    auto *directoryTitle = ui.createLabel(directoryRow, true);
    ui.setLabelText(directoryTitle, tr("Model save location"));
    directoryLabels->addWidget(directoryTitle);
    m_directoryPath = ui.createLabel(directoryRow, false);
    directoryLabels->addWidget(m_directoryPath);
    directoryControls->addLayout(directoryLabels, 1);
    auto *openDirectory = ui.createButton(directoryRow, tr("Open folder"));
    m_chooseDirectory = ui.createButton(directoryRow, tr("Choose folder…"));
    m_resetDirectory = ui.createButton(directoryRow, tr("Restore default"));
    for (auto *button : {openDirectory, m_chooseDirectory, m_resetDirectory}) directoryControls->addWidget(button);
    layout->addWidget(directoryRow);
    ui.expandRow(directoryRow);
    connect(openDirectory, &QPushButton::clicked, this, [this, &service] {
        const auto directory = service.modelDirectory();
        if (!directory.mkpath(".") || !QDesktopServices::openUrl(QUrl::fromLocalFile(directory.absolutePath())))
            m_ui.showMessage(tr("Could not open the model folder."), 2500);
    });
    connect(m_chooseDirectory, &QPushButton::clicked, this, [this, &service] {
        const auto path = QFileDialog::getExistingDirectory(this, tr("Model save location"), service.modelDirectory().absolutePath());
        if (!path.isEmpty()) AiSubtitleConfig::set(LocalTranslationService::ModelDirectoryKey, QDir::cleanPath(path));
    });
    connect(m_resetDirectory, &QPushButton::clicked, this, [] {
        AiSubtitleConfig::set(LocalTranslationService::ModelDirectoryKey, QString());
    });
    AiSubtitleConfig::storage().observe(this, [this](const QString &key) {
        if (key == LocalTranslationService::ModelDirectoryKey) refresh();
    });
    add(tr("llama-server runtime"), m_runtimePath, m_install, true);
    add(tr("Hy-MT translation model"), m_modelPath, m_download, false);
    m_status = ui.createLabel(this, false);
    layout->addWidget(m_status);
    connect(m_start, &QPushButton::clicked, this, [this, &service] {
        m_message.clear();
        if (service.running()) service.stop();
        else service.start(true);
    });
    connect(&service, &LocalTranslationService::changed, this, &LocalTranslationSettings::refresh);
    connect(&m_transfer, &WhisperModelDownload::progress, this, [this](int percent) {
        if (m_installing && selectedBackend() == QStringLiteral("cuda")) {
            const bool libraries = m_archiveName == m_release.libraries.name;
            const auto received = (libraries ? m_release.engine.bytes * 100 : 0)
                + percent * (libraries ? m_release.libraries.bytes : m_release.engine.bytes);
            percent = static_cast<int>(received / (m_release.engine.bytes + m_release.libraries.bytes));
        }
        const auto progress = m_installing
            ? QCoreApplication::translate("WhisperRuntimeSettings", "Downloading the %1 runtime · %2%")
                  .arg(QStringLiteral("llama-server")).arg(percent)
            : QCoreApplication::translate("WhisperModelSettings", "Downloading (%1%)").arg(percent);
        if (progress == m_message) return;
        m_message = progress;
        auto *label = m_installing ? m_runtimePath : m_modelStatus;
        if (m_installing) m_ui.setLabelText(label, progress);
        else m_modelStatus->setText(progress);
        label->setToolTip(progress);
    });
    connect(&m_transfer, &WhisperModelDownload::finished, this, [this](const QString &error) {
        m_message = error;
        if (m_cancelled) {
            m_staging.reset();
            return refresh();
        }
        if (error.isEmpty() && m_installing) {
            m_message = tr("Extracting the llama-server runtime…");
            m_extract.setWorkingDirectory(m_staging->filePath("payload"));
#ifdef Q_OS_WIN
            const auto tar = QDir(qEnvironmentVariable("SystemRoot")).filePath("System32/tar.exe");
#else
            const QString tar = QStringLiteral("/usr/bin/tar");
#endif
            m_extract.start(tar, {"-xf", m_staging->filePath(m_archiveName)});
        } else {
            if (error.isEmpty()) AiSubtitleConfig::set(LocalTranslationService::ModelKey,
                m_downloadPath);
            m_staging.reset();
        }
        refresh();
    });
    connect(&m_extract, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        if (code == 0 && status == QProcess::NormalExit && selectedBackend() == QStringLiteral("cuda") && m_archiveName == m_release.engine.name) {
            downloadRuntimeArchive(true);
            return;
        }
        if (code == 0 && status == QProcess::NormalExit) finishInstall();
        else m_message = tr("Could not extract the runtime package.");
        m_staging.reset();
        refresh();
    });
    connect(&m_extract, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart) return;
        m_message = tr("Could not extract the runtime package.");
        m_staging.reset();
        refresh();
    });
#if defined(QEMBY_OFFICIAL_WHISPER) || (defined(Q_OS_LINUX) && defined(Q_PROCESSOR_X86_64))
    m_detecting = true;
    auto *watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
#ifdef QEMBY_OFFICIAL_WHISPER
        m_recommendedBackend = watcher->result() ? QStringLiteral("cuda") : QStringLiteral("cpu");
#else
        m_recommendedBackend = watcher->result() ? QStringLiteral("vulkan") : QStringLiteral("cpu");
#endif
        watcher->deleteLater();
        m_detecting = false;
        refresh();
    });
    watcher->setFuture(QtConcurrent::run([] {
#ifdef QEMBY_OFFICIAL_WHISPER
        return OfficialWhisper::recommended() == OfficialWhisper::Backend::Cuda;
#else
        const auto tool = QStandardPaths::findExecutable(QStringLiteral("vulkaninfo"));
        if (tool.isEmpty()) return false;
        QProcess info;
        info.start(tool, {QStringLiteral("--summary")});
        if (!info.waitForFinished(5000) || info.exitStatus() != QProcess::NormalExit || info.exitCode() != 0)
            return false;
        const auto summary = QString::fromUtf8(info.readAllStandardOutput());
        return summary.contains(QRegularExpression(QStringLiteral(R"(deviceType\s*=\s*(?:VK_)?PHYSICAL_DEVICE_TYPE_(DISCRETE|INTEGRATED)_GPU)")));
#endif
    }));
#endif
    refresh();
}

LocalTranslationSettings::~LocalTranslationSettings()
{
    disconnect(&m_extract, nullptr, this, nullptr);
    disconnect(&m_transfer, nullptr, this, nullptr);
    if (m_extract.state() != QProcess::NotRunning) {
        m_extract.kill();
        m_extract.waitForFinished(3000);
    }
}

QString LocalTranslationSettings::selectedBackend() const
{
    if (!m_backend || m_backend->currentIndex() == 0) return m_recommendedBackend;
    return m_backend->currentData().toString();
}

void LocalTranslationSettings::refresh()
{
    auto &service = LocalTranslationService::instance();
    const bool idle = !m_checking && !m_transfer.running() && !m_staging && !service.running();
    const auto display = [this](QLabel *label, const QString &path, bool showMessage) {
        if (showMessage && !m_message.isEmpty()) {
            m_ui.setLabelText(label, m_message);
            label->setToolTip(m_message.toHtmlEscaped());
        } else {
            m_ui.setLabelText(label, path.isEmpty() ? tr("Not selected") : QFileInfo(path).fileName());
            label->setToolTip(QDir::toNativeSeparators(path).toHtmlEscaped());
        }
    };
    const auto directoryPath = QDir::toNativeSeparators(service.modelDirectory().absolutePath());
    m_ui.setLabelText(m_directoryPath, directoryPath);
    m_directoryPath->setToolTip(directoryPath.toHtmlEscaped());
    m_chooseDirectory->setEnabled(!m_transfer.running());
    m_resetDirectory->setEnabled(!m_transfer.running() &&
        !AiSubtitleConfig::get<QString>(LocalTranslationService::ModelDirectoryKey).isEmpty());
    if (m_runtimeSize) {
        const auto release = m_staging ? m_release : m_update.engine.bytes ? m_update : bundledRelease();
        const auto size = locale().formattedDataSize(release.engine.bytes + release.libraries.bytes, 1);
        if (m_backend) {
            const auto recommended = m_backend->itemText(m_backend->findData(m_recommendedBackend));
            const auto label = m_detecting ? tr("Recommended") : tr("Recommended (%1)").arg(recommended);
            if (m_backend->itemText(0) != label) m_backend->setItemText(0, label);
            m_backend->setEnabled(idle);
        }
        m_runtimeSize->setText(m_detecting && m_backend && m_backend->currentIndex() == 0
                               ? tr("Detecting hardware…") : size);
    }
    
    m_runtimeHeading->setVisible(!m_staging);
    if (m_runtimeSize) m_runtimeSize->setVisible(!m_staging);
    display(m_runtimePath, service.executable(), m_installing);
    display(m_modelPath, service.model(), !m_installing && !m_transfer.running());
    const bool gettingRuntime = m_transfer.running() && m_installing;
    const bool gettingModel = m_transfer.running() && !m_installing;
    const bool installed = service.directory().exists(runtimeDirectoryName());
    const bool managedActive = installed && service.directory().relativeFilePath(service.executable()).section('/', 0, 0) == runtimeDirectoryName();
    const int build = installedBuild();
    m_checkUpdates->setVisible(installed && !m_staging && !gettingRuntime);
    m_checkUpdates->setEnabled(idle && !m_detecting);
    m_checkUpdates->setText(m_checking ? QCoreApplication::translate("WhisperRuntimeSettings", "Checking for updates…") : m_update.build > build
                            ? tr("Update to b%1").arg(m_update.build) : QCoreApplication::translate("WhisperRuntimeSettings", "Check for updates"));
    m_install->setVisible(!managedActive || gettingRuntime);
    if (!(m_installing && !m_message.isEmpty())) {
        if (installed || service.executable().isEmpty()) {
            const auto state = installed ? QCoreApplication::translate("PagePlugins", "Installed")
                                         : QCoreApplication::translate("PagePlugins", "Not installed");
            m_ui.setLabelText(m_runtimePath, tr("%1 · b%2").arg(state).arg(build));
        }
    }
    const QFileInfo managedModel(service.modelDirectory().filePath(model.file));
    const bool downloaded = managedModel.isFile() && managedModel.size() == model.bytes;
    const bool enabled = QFileInfo(service.model()).isFile();
    const bool managedModelActive = downloaded && enabled && managedModel == QFileInfo(service.model());
    const QString status = gettingModel ? QStringLiteral("downloading") : managedModelActive ? QStringLiteral("enabled")
                         : downloaded ? QStringLiteral("downloaded") : QStringLiteral("none");
    const auto modelStatus = gettingModel ? m_message
                           : managedModelActive ? QCoreApplication::translate("WhisperModelSettings", "Enabled")
                           : downloaded ? QCoreApplication::translate("WhisperModelSettings", "Downloaded")
                                        : QCoreApplication::translate("WhisperModelSettings", "Not downloaded");
    m_modelStatus->setText(modelStatus);
    m_modelStatus->setToolTip(gettingModel ? modelStatus : QDir::toNativeSeparators(service.model()).toHtmlEscaped());
    if (m_modelStatus->property("statusState").toString() != status) {
        m_modelStatus->setProperty("statusState", status);
        m_modelStatus->style()->unpolish(m_modelStatus);
        m_modelStatus->style()->polish(m_modelStatus);
    }
    if (m_modelRow->property("activeModel").toBool() != managedModelActive) {
        m_modelRow->setProperty("activeModel", managedModelActive);
        m_modelRow->style()->unpolish(m_modelRow);
        m_modelRow->style()->polish(m_modelRow);
    }
    m_download->setVisible(!managedModelActive || gettingModel);
    m_removeRuntime->setVisible(installed && !m_staging);
    m_removeModel->setVisible(managedModel.exists() && !gettingModel);
    m_install->setText(gettingRuntime ? tr("Cancel") : installed ? tr("Use installed runtime") : tr("Install runtime"));
    m_download->setText(gettingModel ? tr("Cancel") : downloaded ? QCoreApplication::translate("WhisperModelSettings", "Enable") : tr("Download model"));
    m_install->setEnabled(gettingRuntime || (idle && (!m_detecting || (m_backend && m_backend->currentIndex() > 0)) && runtime.bytes > 0));
    m_download->setEnabled(gettingModel || idle);
    m_removeRuntime->setEnabled(idle && !m_detecting && service.directory().exists(runtimeDirectoryName()));
    m_removeModel->setEnabled(idle && service.modelDirectory().exists(model.file));
    m_start->setText(service.running() ? tr("Stop service") : tr("Start and use"));
    m_start->setEnabled(service.running() || (idle && QFileInfo(service.executable()).isExecutable() && QFileInfo(service.model()).isFile()));
    m_ui.setLabelText(m_status, service.status());
}

void LocalTranslationSettings::removeManaged(bool engine)
{
    auto &service = LocalTranslationService::instance();
    const auto root = engine ? service.directory() : service.modelDirectory();
    const auto path = root.filePath(engine ? runtimeDirectoryName() : QString::fromLatin1(model.file));
    if (!m_ui.confirmDeletion(this, tr("Delete downloaded files"), QDir::toNativeSeparators(path).toHtmlEscaped(),
                              tr("Delete"), tr("Cancel"))) return;
    m_installing = engine;
    QLockFile use(service.directory().filePath("service.lock"));
    service.directory().mkpath(".");
    QLockFile downloadLock(path + QStringLiteral(".lock"));
    use.setStaleLockTime(0);
    downloadLock.setStaleLockTime(0);
    if (!use.tryLock() || !downloadLock.tryLock()) {
        m_message = tr("Local translation files are in use.");
        return refresh();
    }
    const QFileInfo target(path);
    const auto selected = QFileInfo(engine ? service.executable() : service.model()).canonicalFilePath();
    const auto managed = target.canonicalFilePath();
    if (managed.isEmpty() || target.isSymLink() || target.dir().canonicalPath() != root.canonicalPath() ||
        !(engine ? QDir(path).removeRecursively() : QFile::remove(path))) {
        m_message = tr("Could not delete the downloaded files.");
    } else {
        if (selected == managed || (engine && selected.startsWith(managed + QLatin1Char('/'))))
            AiSubtitleConfig::set(engine ? LocalTranslationService::RuntimeKey : LocalTranslationService::ModelKey, QString());
        m_message.clear();
    }
    refresh();
}

QString LocalTranslationSettings::runtimeDirectoryName() const
{
    if (selectedBackend() == QStringLiteral("vulkan")) return QString::fromLatin1(LocalTranslationService::VulkanDirectory);
    return selectedBackend() == QStringLiteral("cuda") ? QString::fromLatin1(LocalTranslationService::CudaDirectory) : QStringLiteral("llama-b8100");
}

void LocalTranslationSettings::selectInstalledRuntime()
{
    auto root = LocalTranslationService::instance().directory();
    const auto build = installedBuild();
    const auto location = build == 8100 ? runtimeDirectoryName() : runtimeDirectoryName() + QStringLiteral("/b%1").arg(build);
    QDirIterator files(root.filePath(location), {"llama-server", "llama-server.exe"},
                       QDir::Files, QDirIterator::Subdirectories);
    if (files.hasNext()) AiSubtitleConfig::set(LocalTranslationService::RuntimeKey, files.next());
    else m_message = tr("The runtime package does not contain llama-server.");
}

void LocalTranslationSettings::finishInstall()
{
    auto root = LocalTranslationService::instance().directory();
    m_message.clear();
    const auto payload = m_staging->filePath("payload");
    {
        QDirIterator binaries(payload, {"llama-server", "llama-server.exe"}, QDir::Files, QDirIterator::Subdirectories);
        if (!binaries.hasNext()) {
            m_message = tr("The runtime package does not contain llama-server.");
            return;
        }
        if (selectedBackend() == QStringLiteral("cuda")) {
            const auto bin = QFileInfo(binaries.next()).dir();
            for (const auto *dll : {"ggml-cuda.dll", "cudart64_12.dll", "cublas64_12.dll", "cublasLt64_12.dll"}) {
                if (QFileInfo(bin.filePath(dll)).isFile()) continue;
                QDirIterator files(payload, {QString::fromLatin1(dll)}, QDir::Files, QDirIterator::Subdirectories);
                if (!files.hasNext() || !QFile::rename(files.next(), bin.filePath(dll))) {
                    m_message = tr("Could not install the runtime package.");
                    return;
                }
            }
        }
    }
    const QDir base(root.filePath(runtimeDirectoryName()));
    QLockFile lock(base.absolutePath() + QStringLiteral(".lock"));
    lock.setStaleLockTime(0);
    if (!lock.tryLock()) {
        m_message = tr("Local translation files are in use.");
        return;
    }
    const bool updating = m_release.build > 8100;
    const auto selected = LocalTranslationService::instance().executable();
    const bool activate = !updating || selected.isEmpty() ||
        root.relativeFilePath(selected).section('/', 0, 0) == runtimeDirectoryName();
    const auto destination = updating ? base.filePath(QStringLiteral("b%1").arg(m_release.build)) : base.absolutePath();
    if (!root.rename(payload, destination) && !QDir(destination).exists()) {
        m_message = tr("Could not install the runtime package.");
        return;
    }
    if (updating && m_release.build > installedBuild()) {
        QSaveFile marker(base.filePath(QStringLiteral("active-build")));
        const auto bytes = QByteArray::number(m_release.build);
        if (!marker.open(QIODevice::WriteOnly) || marker.write(bytes) != bytes.size() || !marker.commit()) {
            m_message = tr("Could not install the runtime package.");
            return;
        }
    }
    m_update = {};
    if (activate) selectInstalledRuntime();
}

void LocalTranslationSettings::download(bool engine, bool update)
{
    const auto &service = LocalTranslationService::instance();
    auto root = engine ? service.directory() : service.modelDirectory();
    if (m_transfer.running()) {
        m_cancelled = true;
        m_transfer.cancel();
        return;
    }
    m_cancelled = false;
    m_installing = engine;
    m_message.clear();
    if (engine && !update && root.exists(runtimeDirectoryName())) {
        selectInstalledRuntime();
        return refresh();
    }
    if (!engine && QFileInfo(root.filePath(model.file)).size() == model.bytes) {
        AiSubtitleConfig::set(LocalTranslationService::ModelKey, root.filePath(model.file));
        return refresh();
    }
    m_downloadPath = service.modelDirectory().filePath(model.file);
    if (engine) {
        m_release = update ? m_update : bundledRelease();
        root.mkpath(".");
        m_staging = std::make_unique<QTemporaryDir>(root.filePath(".install-XXXXXX"));
        if (!m_staging->isValid() || !QDir(m_staging->path()).mkdir("payload")) {
            m_staging.reset();
            m_message = tr("Could not install the runtime package.");
            return refresh();
        }
        downloadRuntimeArchive(false);
        return;
    }
    QUrl url(QStringLiteral("https://huggingface.co/tencent/HY-MT1.5-1.8B-GGUF/resolve/265b2e615a7dc9b06c435dc878829ad99a512ba2/") + model.file);
    m_transfer.start(url, m_downloadPath, model.bytes, model.hash);
    refresh();
}

void LocalTranslationSettings::downloadRuntimeArchive(bool libraries)
{
    const auto &package = libraries ? m_release.libraries : m_release.engine;
    m_archiveName = package.name;
    const QUrl url(QStringLiteral("https://github.com/ggml-org/llama.cpp/releases/download/b%1/%2").arg(m_release.build).arg(package.name));
    m_transfer.start(url, m_staging->filePath(m_archiveName), package.bytes, package.hash);
    refresh();
}

LocalTranslationSettings::Release LocalTranslationSettings::bundledRelease() const
{
    const auto backend = selectedBackend();
    const auto &package = backend == QStringLiteral("cuda") ? cudaRuntime
                        : backend == QStringLiteral("vulkan") ? vulkanRuntime : runtime;
    Release result;
    result.engine = {QString::fromLatin1(package.file), package.bytes, QByteArray(package.hash)};
    if (backend == QStringLiteral("cuda"))
        result.libraries = {QString::fromLatin1(cudaLibraries.file), cudaLibraries.bytes, QByteArray(cudaLibraries.hash)};
    return result;
}

int LocalTranslationSettings::installedBuild() const
{
    const QDir base(LocalTranslationService::instance().directory().filePath(runtimeDirectoryName()));
    QFile marker(base.filePath(QStringLiteral("active-build")));
    return marker.open(QIODevice::ReadOnly) ? qMax(8100, marker.read(16).trimmed().toInt()) : 8100;
}

void LocalTranslationSettings::checkForUpdates()
{
    if (m_checking) return;
    m_checking = true;
    refresh();
    QNetworkRequest request(QUrl(QStringLiteral("https://api.github.com/repos/ggml-org/llama.cpp/releases?per_page=30")));
    request.setTransferTimeout(15000);
    request.setRawHeader("Accept", "application/vnd.github+json");
    request.setRawHeader("User-Agent", "qEmby");
    auto *reply = m_network.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        m_checking = false;
        const auto releases = QJsonDocument::fromJson(reply->readAll());
        if (reply->error() != QNetworkReply::NoError || !releases.isArray()) {
            refresh();
            m_ui.showMessage(tr("Could not check for runtime updates. Try again."), 3000);
            return;
        }
        const auto bundled = bundledRelease();
        const auto current = installedBuild();
        static const QRegularExpression tagPattern(QStringLiteral("^b([1-9][0-9]{0,8})$"));
        static const QRegularExpression digestPattern(QStringLiteral("^sha256:([0-9a-f]{64})$"));
        for (const auto &item : releases.array()) {
            const auto release = item.toObject();
            const auto tag = release.value("tag_name").toString();
            const int build = tagPattern.match(tag).captured(1).toInt();
            if (release.value("draft").toBool() || build <= qMax(current, m_update.build)) continue;
            auto engineName = bundled.engine.name;
            engineName.replace(QStringLiteral("b8100"), tag);
            Release candidate;
            candidate.build = build;
            for (const auto &entry : release.value("assets").toArray()) {
                const auto asset = entry.toObject();
                const auto name = asset.value("name").toString();
                const auto size = asset.value("size").toInteger();
                const auto hash = digestPattern.match(asset.value("digest").toString()).captured(1).toLatin1();
                if (asset.value("state").toString() != QStringLiteral("uploaded") || size <= 0 ||
                    size > std::numeric_limits<qint64>::max() / 200 || hash.isEmpty()) continue;
                if (name == engineName) candidate.engine = {name, size, hash};
                if (!bundled.libraries.name.isEmpty() && name == bundled.libraries.name)
                    candidate.libraries = {name, size, hash};
            }
            if (candidate.engine.bytes && (bundled.libraries.name.isEmpty() || candidate.libraries.bytes))
                m_update = candidate;
        }
        qInfo() << "[AI subtitles] Runtime update check | backend" << selectedBackend() << "| installed" << current
                << "| available" << m_update.build;
        refresh();
        if (m_update.build <= current) m_ui.showMessage(tr("No newer compatible runtime was found."), 3000);
    });
}
