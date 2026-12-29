#ifndef PLAYERDANMAKUIDENTIFYDIALOG_H
#define PLAYERDANMAKUIDENTIFYDIALOG_H

#include "playeroverlaydialog.h"

#include <models/danmaku/danmakumodels.h>

#include <QHash>
#include <QList>
#include <QPointer>
#include <QString>
#include <optional>
#include <qcorotask.h>

class ElidedLabel;
class QBoxLayout;
class ModernComboBox;
class QFormLayout;
class QLabel;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QResizeEvent;
class QShowEvent;
class QStackedWidget;
class QTimer;
class QToolButton;
class QEmbyCore;
class QWidget;
class LoadingOverlay;
class TrailingWidgetLineEdit;
class TwoLineItemDelegate;

class PlayerDanmakuIdentifyDialog : public PlayerOverlayDialog
{
    Q_OBJECT

public:
    explicit PlayerDanmakuIdentifyDialog(QEmbyCore *core,
                                         DanmakuMediaContext context,
                                         QString initialKeyword,
                                         QWidget *parent = nullptr);

    void setActiveSource(QString targetId, QString endpointId, QString provider, int commentCount);
    void setDanmakuLoading(bool loading);
    void showDanmakuMessage(const QString &message);

signals:
    void loadRequested(DanmakuMatchCandidate candidate, bool saveAsManualMatch);

protected:
    void showEvent(QShowEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    QToolButton *addClearButton(TrailingWidgetLineEdit *edit, const QString &label);
    QWidget *createResultsPane();
    QWidget *createDetailsPane();
    DanmakuMatchCandidate selectedCandidate() const;
    void requestLoad(QListWidgetItem *item, bool saveAsManualMatch = true);
    void updateLoadAction();
    QCoro::Task<void> searchMatches(QString queryText);
    void triggerSearch();
    void autoMatch();
    void refreshResults();
    void rebuildResultList(const QList<DanmakuMatchCandidate> &results);
    void updateResultMetrics(QListWidgetItem *item, const DanmakuMatchCandidate &candidate, int commentCount);
    QListWidgetItem *refreshActiveResult();
    void applyResultFilter();
    void refreshDetail();
    void updateUiState();
    void updatePanes();

    QPointer<QEmbyCore> m_core;
    DanmakuMediaContext m_context;
    TrailingWidgetLineEdit *m_searchEdit = nullptr;
    QToolButton *m_searchClear = nullptr;
    QPushButton *m_searchButton = nullptr;
    QPushButton *m_autoButton = nullptr;
    QBoxLayout *m_searchRows = nullptr;
    ModernComboBox *m_resultOrder = nullptr;
    QList<DanmakuMatchCandidate> m_results;
    QHash<QPair<QString, QString>, int> m_loadedCounts;
    ElidedLabel *m_statusLabel = nullptr;
    QTimer *m_messageTimer = nullptr;
    QString m_nowPlayingText;
    QWidget *m_resultListContainer = nullptr;
    ModernComboBox *m_serverFilter = nullptr;
    TrailingWidgetLineEdit *m_filterEdit = nullptr;
    QListWidget *m_resultList = nullptr;
    TwoLineItemDelegate *m_resultDelegate = nullptr;
    QStackedWidget *m_resultStack = nullptr;
    QLabel *m_emptyLabel = nullptr;
    QWidget *m_detailPanel = nullptr;
    QLabel *m_detailInUse = nullptr;
    QLabel *m_detailTitle = nullptr;
    QLabel *m_detailSeries = nullptr;
    QFormLayout *m_detailForm = nullptr;
    QLabel *m_serverValue = nullptr;
    QLabel *m_providerValue = nullptr;
    QLabel *m_countValue = nullptr;
    QLabel *m_episodeValue = nullptr;
    QLabel *m_scoreValue = nullptr;
    QLabel *m_reasonValue = nullptr;
    QLabel *m_targetValue = nullptr;
    QPushButton *m_detailsButton = nullptr;
    LoadingOverlay *m_loadingOverlay = nullptr;
    bool m_loaded = false;
    bool m_isSearching = false;
    bool m_loadingDanmaku = false;
    DanmakuMatchCandidate m_loadingCandidate;
    bool m_searchFailed = false;
    bool m_userSelectedResult = false;
    int m_serverCount = 0;
    int m_visibleResultCount = 0;
    std::optional<QCoro::Task<void>> m_pendingTask;
    QString m_activeTargetId;
    QString m_activeEndpointId;
    QString m_activeProvider;
    int m_activeCommentCount = 0;
};

#endif 
