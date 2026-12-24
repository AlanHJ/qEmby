#pragma once

#include "../plugins/pluginsettingsapi.h"
#include "aisubtitletranslator.h"
#include <QDialog>
#include <QPointer>
#include <QSet>
#include <QTimer>

class QAction;
class QLabel;
class QLineEdit;
class QPushButton;

class AiProviderDialog : public QObject
{
    Q_OBJECT
public:
    AiProviderDialog(const AiProviderUtils::Profile &profile, QWidget *parent, const QEmbyPluginSettings::Ui &ui);
    ~AiProviderDialog() override;
    int exec() { return m_dialog->exec(); }
private:
    AiProviderUtils::Profile draft() const;
    void applyProfile(const AiProviderUtils::Profile &profile);
    void connectionChanged();
    void fetchModels();
    void cancelRequests();
    void updateKeyVisibility();

    const QEmbyPluginSettings::Ui &m_ui;
    QPointer<QDialog> m_dialog;
    QList<AiProviderUtils::Profile> m_presets;
    QString m_id;
    QUrl m_keyOrigin;
    QComboBox *m_type;
    QLineEdit *m_name;
    QLineEdit *m_url;
    QLineEdit *m_key;
    QComboBox *m_model;
    QAction *m_toggleKey;
    QLabel *m_status;
    QPushButton *m_test;
    AiSubtitleTranslator m_api;
    QTimer m_debounce;
    QPointer<QNetworkReply> m_discovery;
    QPointer<QNetworkReply> m_testReply;
    QStringList m_ids;
    QSet<QString> m_cursors;
    bool m_keepModel = false;
};
