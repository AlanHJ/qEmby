#pragma once

#include "../plugins/pluginsettingsapi.h"
#include <QList>
#include <QWidget>

class QLabel;
class QPushButton;
class WhisperModelDownload;

class WhisperModelSettings : public QWidget
{
    Q_OBJECT
public:
    WhisperModelSettings(QWidget *parent, const QEmbyPluginSettings::Ui &ui, QWidget *runtimeSettings);

protected:
    void showEvent(QShowEvent *event) override;

private:
    struct ModelRow {
        QWidget *row;
        QLabel *status;
        QPushButton *action;
        QPushButton *remove;
    };

    void refresh();
    void handleModelAction(int index);
    void deleteModel(int index);
    void chooseModelFile();
    void chooseDirectory();

    const QEmbyPluginSettings::Ui &m_ui;
    WhisperModelDownload *m_download;
    QLabel *m_directoryPath;
    QLabel *m_activePath;
    QPushButton *m_chooseDirectory;
    QPushButton *m_resetDirectory;
    QList<ModelRow> m_models;
    int m_downloading = -1;
    int m_progress = 0;
};
