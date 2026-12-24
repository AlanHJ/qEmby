#pragma once

#include "../plugins/pluginsettingsapi.h"
#include "speechproviderutils.h"
#include <QDialog>
#include <QPointer>

class QLabel;
class QLineEdit;

class SpeechProviderDialog : public QObject
{
    Q_OBJECT
public:
    SpeechProviderDialog(QWidget *parent, const QEmbyPluginSettings::Ui &ui);
    ~SpeechProviderDialog() override;
    int exec() { return m_dialog->exec(); }

private:
    SpeechProviderUtils::Settings draft() const;
    void refreshKeySources(const QString &selected);

    const QEmbyPluginSettings::Ui &m_ui;
    QPointer<QDialog> m_dialog;
    QComboBox *m_backend;
    QComboBox *m_keySource;
    QLineEdit *m_endpoint;
    QLineEdit *m_model;
    QLineEdit *m_key;
    QLabel *m_status;
    QUrl m_keyOrigin;
};
