#pragma once

#include "../plugins/pluginsettingsapi.h"
#include <QByteArray>
#include <QNetworkAccessManager>
#include <QWidget>

class WhisperRuntimeSettings : public QWidget
{
    Q_OBJECT
public:
    struct Installation {
        bool installed;
        qint64 size;
    };
    struct InitialState {
        bool cudaRecommended;
        Installation cpu;
        Installation cuda;
    };
    WhisperRuntimeSettings(QWidget *parent, const QEmbyPluginSettings::Ui &ui, const QByteArray &runtimeRoot,
                           const InitialState &state);

private:
    void installWhisper();
    void removeWhisper();
    void checkForUpdates();
    void refreshStatus();
    void displayStatus(Installation installation);
    void setStatusText(const QString &text);

    const QEmbyPluginSettings::Ui &m_ui;
    const QByteArray m_runtimeRoot;
    QLabel *m_status;
    QPushButton *m_install;
    QPushButton *m_remove;
    QPushButton *m_checkUpdates;
    QComboBox *m_backend;
    QNetworkAccessManager m_network;
    bool m_busy = false;
};
