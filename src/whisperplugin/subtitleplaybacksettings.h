#pragma once

#include "subtitleappearance.h"
#include "subtitlehistory.h"
#include "../plugins/pluginsettingsapi.h"
#include <QPointer>
#include <QWidget>
#include <functional>

class QLabel;
class QPushButton;
class QTimer;
class QToolButton;
class QTreeWidget;

class SubtitlePlaybackSettings : public QWidget
{
    Q_OBJECT
public:
    enum class Pages { Playback, Appearance, History };
    struct Actions {
        std::function<void()> preview;
        std::function<bool()> regenerate;
        std::function<bool(const QList<SubtitleHistory::Range> &)> remove;
        std::function<bool()> clear;
        std::function<QString(const QList<SubtitleHistory::Range> &)> exportSrt;
    };

    SubtitlePlaybackSettings(QWidget *parent, const QEmbyPluginSettings::Ui &ui, Actions actions,
                             Pages pages = Pages::Playback);
    QWidget *titleActions() const { return m_titleActions; }
    void refreshHistory(const QString &title, const QList<SubtitleHistory::Range> &ranges, bool canRegenerate);

signals:
    void dismissed();

protected:
    void hideEvent(QHideEvent *event) override;

private:
    QWidget *createDisplayPage();
    QWidget *createHistoryPage();
    QList<SubtitleHistory::Range> selectedRanges() const;
    void removeSelected();
    void exportSelected();
    void clearHistory();
    void reportFailure();
    void resetConfirmDelete();
    void updateHistoryActions();

    const QEmbyPluginSettings::Ui &m_ui;
    QWidget *const m_surface;
    const Actions m_actions;
    SubtitleAppearance m_appearance;
    QString m_mediaTitle;
    QWidget *m_titleActions = nullptr;
    QLabel *m_title = nullptr;
    QTreeWidget *m_ranges = nullptr;
    QPushButton *m_regenerate = nullptr;
    QPushButton *m_remove = nullptr;
    QPushButton *m_export = nullptr;
    QPushButton *m_clear = nullptr;
    QPointer<QToolButton> m_confirmDeleteButton;
    QTimer *m_confirmDeleteTimer = nullptr;
};
