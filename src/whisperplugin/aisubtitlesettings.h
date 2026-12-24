#pragma once

#include <QHash>
#include <QVariant>
#include <QWidget>

#include "../plugins/pluginsettingsapi.h"

class QVBoxLayout;

class AiSubtitleSettings : public QWidget
{
    Q_OBJECT
public:
    AiSubtitleSettings(QWidget *parent, const QEmbyPluginSettings::Ui &ui, const QString &configDirectory);
private:
    void addCard(const QString &title, const QString &description, QWidget *control,
                 const QString &key = QString(), const QVariant &fallback = QVariant());
    void addSpeechSettings(const QString &configDirectory);
    void reloadProviders();
    void updateSwitches();
    const QEmbyPluginSettings::Ui &m_ui;
    QVBoxLayout *m_mainLayout;
    QVBoxLayout *m_rows;
    QVBoxLayout *m_localRows;
    QHash<QString, QAbstractButton *> m_switches;
};
