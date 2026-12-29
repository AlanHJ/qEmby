#pragma once

#include "moderncombobox.h"


class DanmakuPreferenceCombo final : public ModernComboBox
{
    Q_OBJECT
public:
    enum class Kind { ResultOrder, MatchStrategy, PreferredEndpoint };
    DanmakuPreferenceCombo(Kind kind, const QString &serverId, QWidget *parent);

private:
    void refreshSources();
    void restoreSelection();

    QString m_serverId;
    QString m_key;
};
