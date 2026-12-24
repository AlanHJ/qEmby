#pragma once

#include "subtitlehistory.h"
#include <QWidget>

class QComboBox;
class SubtitlePlaybackSettings;
namespace QEmbyPluginSettings { struct Ui; }

class SubtitleHistoryLibrary : public QWidget
{
    Q_OBJECT
public:
    SubtitleHistoryLibrary(QWidget *parent, const QEmbyPluginSettings::Ui &ui);

private:
    void reloadMedia();
    void selectMedia();
    bool deleteRecords(const std::optional<QList<SubtitleHistory::Range>> &ranges);

    QComboBox *m_media;
    SubtitlePlaybackSettings *m_panel;
    SubtitleHistory m_history;
};
