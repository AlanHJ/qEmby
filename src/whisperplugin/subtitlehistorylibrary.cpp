#include "subtitlehistorylibrary.h"
#include "aisubtitleconfig.h"
#include "../plugins/aisubtitlesplugin.h"
#include "subtitleplaybacksettings.h"

#include <QComboBox>
#include <QDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <utility>

SubtitleHistoryLibrary::SubtitleHistoryLibrary(QWidget *parent, const QEmbyPluginSettings::Ui &ui)
    : QWidget(parent), m_media(ui.createComboBox(this))
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *picker = new QHBoxLayout;
    auto *label = new QLabel(tr("Media"), this);
    label->setObjectName(QStringLiteral("playerInspectorLabel"));
    label->setBuddy(m_media);
    m_media->setAccessibleName(label->text());
    m_media->setObjectName(QStringLiteral("playerSubtitleFontCombo"));
    label->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
    m_media->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    ui.setComboMaxTextWidth(m_media, 480);
    ui.setComboPopupSurface(m_media, parent);
    picker->addWidget(label);
    picker->addWidget(m_media, 1);
    layout->addLayout(picker);

    SubtitlePlaybackSettings::Actions actions;
    actions.remove = [this](const QList<SubtitleHistory::Range> &ranges) { return deleteRecords(ranges); };
    actions.clear = [this] { return deleteRecords(std::nullopt); };
    actions.exportSrt = [this](const QList<SubtitleHistory::Range> &ranges) { return m_history.exportSrt(ranges); };
    m_panel = new SubtitlePlaybackSettings(parent, ui, std::move(actions), SubtitlePlaybackSettings::Pages::History);
    layout->addWidget(m_panel, 1);
    connect(m_media, &QComboBox::currentIndexChanged, this, &SubtitleHistoryLibrary::selectMedia);
    AiSubtitleConfig::storage().observe(this, [this](const QString &key) {
        if (key == QEmbyAiSubtitles::ServerContext) {
            m_history.begin({}, false);
            m_media->clear();
            if (auto *dialog = qobject_cast<QDialog *>(window())) dialog->reject();
        }
    });
    reloadMedia();
}

void SubtitleHistoryLibrary::reloadMedia()
{
    const auto previous = m_media->currentData().toString();
    const QSignalBlocker guard(m_media);
    m_media->clear();
    for (const auto &media : SubtitleHistory::library(AiSubtitleConfig::get<QString>(QEmbyAiSubtitles::ServerContext))) {
        const auto label = media.title.isEmpty() ? tr("Untitled media (%1)").arg(media.key.left(8)) : media.title;
        m_media->addItem(label, media.key);
    }
    const bool hasMedia = m_media->count() > 0;
    if (hasMedia) {
        m_media->setCurrentIndex(qMax(0, m_media->findData(previous)));
    } else {
        m_media->addItem(tr("No saved subtitles on this server"));
    }
    m_media->setEnabled(hasMedia);
    m_media->setToolTip(hasMedia ? m_media->currentText() : QString());
    selectMedia();
}

void SubtitleHistoryLibrary::selectMedia()
{
    m_history.begin(m_media->currentData().toString(), true);
    m_panel->refreshHistory(m_history.available() ? m_media->currentText() : QString(), m_history.ranges(), false);
}

bool SubtitleHistoryLibrary::deleteRecords(const std::optional<QList<SubtitleHistory::Range>> &ranges)
{
    const auto media = m_history.mediaKey();
    if (media.isEmpty() || (ranges && ranges->isEmpty())) return false;
    bool deleted = false;
    if (!ranges) {
        deleted = m_history.clear();
        if (deleted) {
            emit SubtitleHistoryEvents::instance().deletedFromLibrary(media, QString(), 0.0, 0.0);
        }
    } else {
        deleted = true;
        for (const auto &range : *ranges) {
            if (m_history.remove(range.track, range.start, range.end)) {
                emit SubtitleHistoryEvents::instance().deletedFromLibrary(media, range.track, range.start, range.end);
            } else {
                deleted = false;
            }
        }
    }
    reloadMedia();
    return deleted;
}
