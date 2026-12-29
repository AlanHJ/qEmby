#include "danmakupreferencecombo.h"

#include <config/config_keys.h>
#include <config/configstore.h>
#include <services/danmaku/danmakusettings.h>
#include <QHash>
#include <QSignalBlocker>

DanmakuPreferenceCombo::DanmakuPreferenceCombo(Kind kind, const QString &serverId, QWidget *parent)
    : ModernComboBox(parent), m_serverId(serverId.trimmed())
{
    switch (kind) {
    case Kind::ResultOrder:
        m_key = ConfigKeys::forServer(m_serverId, ConfigKeys::DanmakuResultOrder);
        setAccessibleName(tr("Result order"));
        addItem(tr("Relevance"), QStringLiteral("relevance"));
        addItem(tr("Highest score"), QStringLiteral("score"));
        addItem(tr("Lowest score"), QStringLiteral("score-asc"));
        addItem(tr("Most comments"), QStringLiteral("comments"));
        addItem(tr("Fewest comments"), QStringLiteral("comments-asc"));
        break;
    case Kind::MatchStrategy:
        m_key = ConfigKeys::forServer(m_serverId, ConfigKeys::DanmakuMatchStrategy);
        setAccessibleName(tr("Auto match by"));
        addItem(tr("Highest score"), QStringLiteral("score"));
        addItem(tr("Most comments"), QStringLiteral("comments"));
        break;
    case Kind::PreferredEndpoint:
        m_key = ConfigKeys::forServer(m_serverId, ConfigKeys::DanmakuPreferredEndpoint);
        setAccessibleName(tr("Preferred danmaku server"));
        refreshSources();
        break;
    }
    setMaxVisibleItems(8);
    setMaxTextWidth(196);
    restoreSelection();
    connect(this, &QComboBox::currentIndexChanged, this, [this](int index) {
        if (index < 0) return;
        setToolTip(accessibleName() + QChar::LineFeed + currentText());
        auto *store = ConfigStore::instance();
        if (store->get<QString>(m_key) != currentData().toString()) store->set(m_key, currentData());
    });
    const auto serversKey = ConfigKeys::forServer(m_serverId, ConfigKeys::DanmakuServers);
    connect(ConfigStore::instance(), &ConfigStore::valueChanged, this,
            [this, kind, serversKey](const QString &key, const QVariant &) {
        if (kind == Kind::PreferredEndpoint && key == serversKey) {
            refreshSources();
            restoreSelection();
        } else if (key == m_key) {
            restoreSelection();
        }
    });
}

void DanmakuPreferenceCombo::refreshSources()
{
    const QSignalBlocker blocker(this);
    clear();
    addItem(tr("Any source"), QString());
    QHash<QString, int> names;
    const auto servers = DanmakuSettings::loadServers(m_serverId);
    for (const auto &server : servers) {
        if (!server.enabled || !server.isValid()) continue;
        QString label = server.name.trimmed();
        const int index = ++names[label];
        if (index > 1) label = tr("%1 (%2)").arg(label).arg(index);
        addItem(label, server.id);
    }
}

void DanmakuPreferenceCombo::restoreSelection()
{
    const auto value = ConfigStore::instance()->get<QString>(m_key);
    const int index = findData(value);
    setCurrentIndex(index < 0 ? 0 : index);
    setToolTip(accessibleName() + QChar::LineFeed + currentText());
}
