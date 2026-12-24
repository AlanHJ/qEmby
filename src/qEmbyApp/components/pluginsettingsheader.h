#pragma once

#include <QToolButton>

class QLabel;

class PluginSettingsHeader : public QToolButton
{
public:
    PluginSettingsHeader(const QString &title, const QString &description, const QString &status,
                         const QString &iconPath, QWidget *control, QWidget *parent = nullptr);
    void setExpandable(bool expandable);

private:
    void updateIcons();

    QString m_iconPath;
    QLabel *m_icon;
    QLabel *m_arrow;
};
