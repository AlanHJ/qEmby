#pragma once

#include "../plugins/pluginsettingsapi.h"
#include "whispermodeldownload.h"
#include <QProcess>
#include <QTemporaryDir>
#include <QWidget>

class LocalTranslationSettings : public QWidget
{
    Q_OBJECT
public:
    LocalTranslationSettings(QWidget *parent, const QEmbyPluginSettings::Ui &ui);
    ~LocalTranslationSettings() override;
private:
    void refresh();
    void download(bool runtime, bool update = false);
    void checkForUpdates();
    int installedBuild() const;
    struct Archive {
        QString name;
        qint64 bytes = 0;
        QByteArray hash;
    };
    struct Release {
        int build = 8100;
        Archive engine;
        Archive libraries;
    };
    Release bundledRelease() const;
    Release m_release;
    Release m_update;
    bool m_checking = false;
    QNetworkAccessManager m_network;
    QPushButton *m_checkUpdates;
    QLabel *m_modelStatus;
    QWidget *m_modelRow;
    void removeManaged(bool engine);
    void finishInstall();
    void selectInstalledRuntime();
    void downloadRuntimeArchive(bool libraries);
    QString runtimeDirectoryName() const;
    QString m_archiveName;
    QLabel *m_runtimeSize = nullptr;
    QString selectedBackend() const;
    QComboBox *m_backend = nullptr;
    QString m_recommendedBackend = QStringLiteral("cpu");
    bool m_detecting = false;
    const QEmbyPluginSettings::Ui &m_ui;
    QLabel *m_runtimeHeading;
    QLabel *m_runtimePath;
    QLabel *m_modelPath;
    QLabel *m_directoryPath;
    QPushButton *m_chooseDirectory;
    QPushButton *m_resetDirectory;
    QString m_downloadPath;
    QLabel *m_status;
    QPushButton *m_install;
    QPushButton *m_download;
    QPushButton *m_removeRuntime;
    QPushButton *m_removeModel;
    QPushButton *m_start;
    bool m_cancelled = false;
    bool m_installing = false;
    QString m_message;
    std::unique_ptr<QTemporaryDir> m_staging;
    WhisperModelDownload m_transfer;
    QProcess m_extract;
};
