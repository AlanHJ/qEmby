#include "whispermodelsettings.h"

#include "whispermodeldownload.h"
#include "whispermodelutils.h"
#include "aisubtitleconfig.h"
#include <QDebug>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QLockFile>
#include <QPushButton>
#include <QStyle>
#include <QUrl>
#include <QVBoxLayout>
#include <utility>

WhisperModelSettings::WhisperModelSettings(QWidget *parent, const QEmbyPluginSettings::Ui &ui, QWidget *runtimeSettings)
    : QWidget(parent), m_ui(ui), m_download(new WhisperModelDownload(this))
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);

    auto addRow = [this, layout](const QString &icon, const QString &label,
                                 const QString &description = QString()) {
        QHBoxLayout *controls = nullptr;
        auto *row = m_ui.createRow(this, icon, &controls);
        auto *title = new QLabel(label, row);
        title->setObjectName(QStringLiteral("SettingsCardTitle"));
        if (description.isEmpty()) {
            controls->addWidget(title);
        } else {
            auto *labels = new QVBoxLayout;
            labels->setSpacing(2);
            labels->addWidget(title);
            auto *detail = m_ui.createLabel(row, false);
            m_ui.setLabelText(detail, description);
            labels->addWidget(detail);
            controls->addLayout(labels, 1);
        }
        layout->addWidget(row);
        return std::pair{row, controls};
    };
    auto addButton = [&ui](QWidget *row, QHBoxLayout *controls, const QString &text) {
        auto *button = ui.createButton(row, text);
        button->setCursor(Qt::PointingHandCursor);
        controls->addWidget(button);
        return button;
    };
    auto addPath = [&ui](QWidget *row, QHBoxLayout *controls) {
        auto *label = ui.createLabel(row, false);
        controls->addWidget(label, 1);
        return label;
    };

    const auto modelIcon = QStringLiteral(":/svg/dark/subtitle-lang.svg");

    const auto [directoryRow, directoryControls] = addRow(QStringLiteral(":/svg/dark/folder.svg"), tr("Model save location"));
    m_directoryPath = addPath(directoryRow, directoryControls);
    auto *openDirectory = addButton(directoryRow, directoryControls, tr("Open folder"));
    m_chooseDirectory = addButton(directoryRow, directoryControls, tr("Choose folder…"));
    m_resetDirectory = addButton(directoryRow, directoryControls, tr("Restore default"));
    ui.expandRow(directoryRow);

    if (runtimeSettings) layout->addWidget(runtimeSettings);

    const auto [activeRow, activeControls] = addRow(modelIcon, tr("Current model"));
    m_activePath = addPath(activeRow, activeControls);
    auto *chooseFile = addButton(activeRow, activeControls, tr("Choose file…"));
    ui.expandRow(activeRow);

    for (const auto &model : WhisperModelUtils::catalog()) {
        auto recommendation = QCoreApplication::translate("WhisperModelSettings", model.recommendation);
        if (model.memoryMb > 0) {
            const auto memory = QLocale().formattedDataSize(model.memoryMb * qint64{1000000}, 1,
                                                            QLocale::DataSizeSIFormat);
            recommendation = tr("%1 · memory estimate %2").arg(recommendation, memory);
        }
        const auto [row, controls] = addRow(modelIcon, QString::fromLatin1(model.name), recommendation);
        auto *size = new QLabel(QLocale().formattedDataSize(model.bytes, 1), row);
        size->setObjectName(QStringLiteral("SettingsCardDesc"));
        controls->addWidget(size);
        auto *status = new QLabel(row);
        status->setObjectName(QStringLiteral("WhisperModelStatus"));
        controls->addWidget(status);
        auto *action = addButton(row, controls, tr("Download"));
        auto *remove = addButton(row, controls, tr("Delete"));
        const int index = m_models.size();
        m_models.append(ModelRow{row, status, action, remove});
        connect(action, &QPushButton::clicked, this, [this, index] { handleModelAction(index); });
        connect(remove, &QPushButton::clicked, this, [this, index] { deleteModel(index); });
        ui.expandRow(row);
    }

    connect(openDirectory, &QPushButton::clicked, this, [this] {
        const auto directory = WhisperModelUtils::downloadDirectory();
        if (directory.isEmpty() || !QDir().mkpath(directory) ||
            !QDesktopServices::openUrl(QUrl::fromLocalFile(directory))) {
            m_ui.showMessage(tr("Could not open the model folder."), 2500);
        }
    });
    connect(m_chooseDirectory, &QPushButton::clicked, this, &WhisperModelSettings::chooseDirectory);
    connect(m_resetDirectory, &QPushButton::clicked, this, [] {
        AiSubtitleConfig::set(AiSubtitleConfig::AiWhisperModelDirectory, QString());
    });
    connect(chooseFile, &QPushButton::clicked, this, &WhisperModelSettings::chooseModelFile);
    AiSubtitleConfig::storage().observe(this, [this](const QString &key) {
        if (key == AiSubtitleConfig::AiWhisperModel || key == AiSubtitleConfig::AiWhisperModelDirectory) {
            refresh();
        }
    });
    connect(m_download, &WhisperModelDownload::progress, this, [this](int percent) {
        if (m_downloading < 0 || m_progress == percent) return;
        m_progress = percent;
        m_models[m_downloading].status->setText(tr("Downloading (%1%)").arg(m_progress));
    });
    connect(m_download, &WhisperModelDownload::finished, this, [this](const QString &error) {
        m_downloading = -1;
        refresh();
        if (!error.isEmpty()) m_ui.showMessage(error, 2500);
    });
    refresh();
}

void WhisperModelSettings::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    refresh();
}

void WhisperModelSettings::refresh()
{
    const QString directory = WhisperModelUtils::downloadDirectory();
    const QString activePath = AiSubtitleConfig::get<QString>(AiSubtitleConfig::AiWhisperModel);
    const QFileInfo activeFile(activePath);
    const QString nativeDirectory = QDir::toNativeSeparators(directory);
    m_ui.setLabelText(m_directoryPath, nativeDirectory);
    m_directoryPath->setToolTip(nativeDirectory.toHtmlEscaped());
    m_chooseDirectory->setEnabled(m_downloading < 0);
    m_resetDirectory->setEnabled(m_downloading < 0 &&
        !AiSubtitleConfig::get<QString>(AiSubtitleConfig::AiWhisperModelDirectory).isEmpty());

    const bool activeReadable = activeFile.isFile() && activeFile.isReadable();
    const QString activeText = activePath.isEmpty() ? tr("No model selected")
        : activeReadable ? activeFile.fileName() : tr("File unavailable: %1").arg(activeFile.fileName());
    m_ui.setLabelText(m_activePath, activeText);
    m_activePath->setToolTip(QDir::toNativeSeparators(activePath).toHtmlEscaped());

    const auto &catalog = WhisperModelUtils::catalog();
    for (int i = 0; i < m_models.size(); ++i) {
        const auto &model = catalog.at(i);
        const auto installed = WhisperModelUtils::installedPath(model, directory, activePath);
        const bool downloaded = !installed.isEmpty();
        const bool enabled = downloaded && installed == activePath;
        const bool downloading = i == m_downloading;
        const auto &row = m_models.at(i);
        const QString statusState = downloading ? QStringLiteral("downloading")
            : enabled ? QStringLiteral("enabled") : downloaded ? QStringLiteral("downloaded") : QStringLiteral("none");
        row.status->setText(downloading ? tr("Downloading (%1%)").arg(m_progress)
                             : enabled ? tr("Enabled") : downloaded ? tr("Downloaded") : tr("Not downloaded"));
        row.status->setToolTip(QDir::toNativeSeparators(installed).toHtmlEscaped());
        if (row.status->property("statusState").toString() != statusState) {
            row.status->setProperty("statusState", statusState);
            row.status->style()->unpolish(row.status);
            row.status->style()->polish(row.status);
        }
        if (row.row->property("activeModel").toBool() != enabled) {
            row.row->setProperty("activeModel", enabled);
            row.row->style()->unpolish(row.row);
            row.row->style()->polish(row.row);
        }
        row.action->setText(downloading ? tr("Cancel") : downloaded ? tr("Enable") : tr("Download"));
        row.action->setEnabled(downloading || (!enabled && (downloaded || m_downloading < 0)));
        row.action->setVisible(!enabled);
        row.remove->setVisible(!downloading && downloaded &&
                               WhisperModelUtils::canDelete(model, directory, installed));
    }
}

void WhisperModelSettings::deleteModel(int index)
{
    if (index == m_downloading) return;
    const auto &model = WhisperModelUtils::catalog().at(index);
    const auto directory = WhisperModelUtils::downloadDirectory();
    const auto path = WhisperModelUtils::installedPath(
        model, directory, AiSubtitleConfig::get<QString>(AiSubtitleConfig::AiWhisperModel));
    if (!WhisperModelUtils::canDelete(model, directory, path)) {
        refresh();
        return;
    }

    if (!m_ui.confirmDeletion(this, tr("Delete local model"),
            tr("Permanently delete %1 from this location?\n%2")
                .arg(QString::fromLatin1(model.name), QDir::toNativeSeparators(path)),
            tr("Delete"), tr("Cancel"))) return;

    QLockFile lock(path + QStringLiteral(".lock"));
    lock.setStaleLockTime(0);
    const auto activePath = AiSubtitleConfig::get<QString>(AiSubtitleConfig::AiWhisperModel);
    const auto canonicalPath = QFileInfo(path).canonicalFilePath();
    const bool active = !canonicalPath.isEmpty() &&
                        canonicalPath == QFileInfo(activePath).canonicalFilePath();
    if (!lock.tryLock() ||
        !WhisperModelUtils::canDelete(model, WhisperModelUtils::downloadDirectory(), path) ||
        !QFile::remove(path)) {
        refresh();
        m_ui.showMessage(tr("Could not delete the model. Check that the file is available and writable."), 2500);
        return;
    }
    qInfo() << "[AI subtitles] Deleted local Whisper model" << model.fileName << "| was active" << active;
    if (active) AiSubtitleConfig::set(AiSubtitleConfig::AiWhisperModel, QString());
    refresh();
}

void WhisperModelSettings::handleModelAction(int index)
{
    if (index == m_downloading) {
        m_download->cancel();
        return;
    }
    const auto &model = WhisperModelUtils::catalog().at(index);
    const auto directory = WhisperModelUtils::downloadDirectory();
    const auto installed = WhisperModelUtils::installedPath(
        model, directory, AiSubtitleConfig::get<QString>(AiSubtitleConfig::AiWhisperModel));
    if (!installed.isEmpty()) {
        AiSubtitleConfig::set(AiSubtitleConfig::AiWhisperModel, installed);
        qInfo() << "[AI subtitles] Selected downloaded Whisper model" << model.fileName;
        return;
    }
    if (m_downloading >= 0) return;
    m_progress = 0;
    m_downloading = index;
    refresh();
    m_download->start(model, directory);
}

void WhisperModelSettings::chooseModelFile()
{
    const auto activePath = AiSubtitleConfig::get<QString>(AiSubtitleConfig::AiWhisperModel);
    const auto path = QFileDialog::getOpenFileName(this, tr("Speech recognition model"),
        activePath.isEmpty() ? WhisperModelUtils::downloadDirectory() : activePath,
        tr("GGML models (*.bin);;All files (*)"));
    if (path.isEmpty()) return;
    const QFileInfo file(path);
    if (!file.isFile() || !file.isReadable() || file.size() == 0) {
        m_ui.showMessage(tr("Choose a readable model file."), 2500);
        return;
    }
    AiSubtitleConfig::set(AiSubtitleConfig::AiWhisperModel, file.absoluteFilePath());
    qInfo() << "[AI subtitles] Selected a local Whisper model file";
}

void WhisperModelSettings::chooseDirectory()
{
    const QFileInfo currentDirectory(WhisperModelUtils::downloadDirectory());
    const auto directory = QFileDialog::getExistingDirectory(this, tr("Model save location"),
        currentDirectory.isDir() ? currentDirectory.absoluteFilePath() : currentDirectory.absolutePath());
    if (!directory.isEmpty()) {
        AiSubtitleConfig::set(AiSubtitleConfig::AiWhisperModelDirectory, QDir::cleanPath(directory));
    }
}
