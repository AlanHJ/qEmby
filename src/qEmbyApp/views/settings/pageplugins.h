#pragma once

#include "settingspagebase.h"

#include <QList>

class PluginSettingsHeader;

class PagePlugins : public SettingsPageBase
{
    Q_OBJECT
public:
    explicit PagePlugins(QEmbyCore *core, QWidget *parent = nullptr);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    struct PluginRow {
        PluginSettingsHeader *header;
        QWidget *headerSlot;
    };

    void addPlugin(const QString &id, const QString &name, const QString &icon,
                   const QString &description, bool installed);
    void updateHeaderPositions();
    QList<PluginRow> m_pluginRows;
    bool m_headerUpdatePending = false;
};
