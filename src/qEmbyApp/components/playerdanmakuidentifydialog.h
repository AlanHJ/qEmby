#ifndef PLAYERDANMAKUIDENTIFYDIALOG_H
#define PLAYERDANMAKUIDENTIFYDIALOG_H

#include "playeroverlaydialog.h"

#include <models/danmaku/danmakumodels.h>

#include <QList>
#include <QPointer>
#include <QString>
#include <optional>
#include <qcorotask.h>

class ElidedLabel;
class ModernComboBox;
class QFormLayout;
class QLabel;
class QLineEdit;
class QListWidget;
class QListWidgetItem;
class QPushButton;
class QResizeEvent;
class QShowEvent;
class QStackedWidget;
class QEmbyCore;
class QWidget;
class LoadingOverlay;

class PlayerDanmakuIdentifyDialog : public PlayerOverlayDialog
{
    Q_OBJECT

public:
    explicit PlayerDanmakuIdentifyDialog(QEmbyCore *core,
                                         DanmakuMediaContext context,
                                         QString initialKeyword,
                                         QWidget *parent = nullptr);

    DanmakuMatchCandidate selectedCandidate() const;
    void setActiveSource(QString targetId, QString endpointId, QString provider);

protected:
    void showEvent(QShowEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    QWidget *createResultsPane();
    QWidget *createDetailsPane();
    QCoro::Task<void> searchMatches(QString queryText);
    void triggerSearch();
    void rebuildResultList(const QList<DanmakuMatchCandidate> &results);
    QListWidgetItem *refreshActiveResult();
    void applyResultFilter();
    void refreshDetail();
    void updateUiState();
    void updatePanes();

    QPointer<QEmbyCore> m_core;
    DanmakuMediaContext m_context;
    QLineEdit *m_searchEdit = nullptr;
    QPushButton *m_searchButton = nullptr;
    ElidedLabel *m_statusLabel = nullptr;
    ElidedLabel *m_mediaLabel = nullptr;
    QWidget *m_resultListContainer = nullptr;
    ModernComboBox *m_serverFilter = nullptr;
    QLineEdit *m_filterEdit = nullptr;
    QListWidget *m_resultList = nullptr;
    QStackedWidget *m_resultStack = nullptr;
    QLabel *m_emptyLabel = nullptr;
    QWidget *m_detailPanel = nullptr;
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
    QPushButton *m_applyButton = nullptr;
    bool m_loaded = false;
    bool m_isLoading = false;
    bool m_searchFailed = false;
    int m_serverCount = 0;
    int m_visibleResultCount = 0;
    std::optional<QCoro::Task<void>> m_pendingTask;
    QString m_activeTargetId;
    QString m_activeEndpointId;
    QString m_activeProvider;
};

#endif 
