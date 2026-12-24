#include "playerdanmakuidentifydialog.h"

#include "loadingoverlay.h"
#include "elidedlabel.h"
#include "moderncombobox.h"
#include "twolineitemdelegate.h"
#include "moderntoast.h"

#include <qembycore.h>
#include <services/danmaku/danmakuservice.h>

#include <QAbstractItemView>
#include <QFormLayout>
#include <QFrame>
#include <QCoreApplication>
#include <QHash>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QLocale>
#include <QPointer>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QShortcut>
#include <QSet>
#include <QStackedWidget>
#include <QTextDocument>
#include <QShowEvent>
#include <QSize>
#include <QSignalBlocker>
#include <QtGlobal>
#include <QVBoxLayout>
#include <exception>
#include <utility>

namespace {

constexpr int kDanmakuCandidateRole = Qt::UserRole;
constexpr int kFilterTextRole = Qt::UserRole + 1;
constexpr int kSourceKeyRole = Qt::UserRole + 2;

QString providerDisplayName(const QString &provider)
{
    if (provider == QLatin1String("local-file")) {
        return QCoreApplication::translate("PlayerDanmakuIdentifyDialog",
                                           "Local File");
    }
    if (provider == QLatin1String("dandanplay")) {
        return QCoreApplication::translate("PlayerDanmakuIdentifyDialog",
                                           "DandanPlay");
    }
    if (provider == QLatin1String("danmu_api")) {
        return QCoreApplication::translate("PlayerDanmakuIdentifyDialog",
                                           "LogVar / danmu_api");
    }
    return provider.trimmed().isEmpty() ? QCoreApplication::translate(
                                              "PlayerDanmakuIdentifyDialog",
                                              "Unknown Source")
                                        : provider.trimmed();
}

bool isLocalCandidate(const DanmakuMatchCandidate &candidate)
{
    return candidate.provider == QLatin1String("local-file");
}

QString candidateServerDisplayName(const DanmakuMatchCandidate &candidate)
{
    if (isLocalCandidate(candidate)) {
        return providerDisplayName(candidate.provider);
    }

    const QString endpointName = candidate.endpointName.trimmed();
    if (!endpointName.isEmpty()) {
        return endpointName;
    }

    return providerDisplayName(candidate.provider);
}

QString candidateSourceKey(const DanmakuMatchCandidate &candidate)
{
    if (isLocalCandidate(candidate)) return QStringLiteral("local:");

    const QString endpointId = candidate.endpointId.trimmed();
    if (!endpointId.isEmpty()) {
        return QStringLiteral("endpoint:") + endpointId;
    }

    const QString endpointName = candidate.endpointName.trimmed();
    if (!endpointName.isEmpty()) {
        return QStringLiteral("name:") + endpointName;
    }
    return QStringLiteral("provider:") + candidate.provider.trimmed();
}

} 

PlayerDanmakuIdentifyDialog::PlayerDanmakuIdentifyDialog(
    QEmbyCore *core, DanmakuMediaContext context, QString initialKeyword, QWidget *parent)
    : PlayerOverlayDialog(parent),
      m_core(core),
      m_context(std::move(context))
{
    setSurfaceObjectName("playerDanmakuIdentifyDialog");
    setSurfacePreferredSize(QSize(860, 540));
    setTitle(tr("Search Danmaku"));
    auto *surface = surfaceWidget();
    auto *body = contentLayout();
    body->setContentsMargins(18, 14, 18, 12);
    body->setSpacing(12);

    auto *searchRow = new QHBoxLayout;
    searchRow->setSpacing(8);
    m_searchEdit = new QLineEdit(surface);
    m_searchEdit->setObjectName("matchSearch");
    m_searchEdit->setPlaceholderText(tr("Enter title or keyword"));
    m_searchEdit->setAccessibleName(tr("Search Danmaku"));
    m_searchEdit->setClearButtonEnabled(true);
    m_searchEdit->addAction(QIcon(QStringLiteral(":/svg/dark/search.svg")), QLineEdit::LeadingPosition);
    QString keyword = initialKeyword.trimmed();
    if (keyword.isEmpty()) {
        keyword = m_context.isEpisode() && !m_context.seriesName.trimmed().isEmpty()
                    ? m_context.seriesName.trimmed() : m_context.title.trimmed();
    }
    m_searchEdit->setText(keyword);
    searchRow->addWidget(m_searchEdit, 1);
    m_searchButton = new QPushButton(tr("Search"), surface);
    m_searchButton->setObjectName("matchSearchButton");
    m_searchButton->setCursor(Qt::PointingHandCursor);
    searchRow->addWidget(m_searchButton);
    body->addLayout(searchRow);

    auto *panes = new QHBoxLayout;
    panes->setSpacing(12);
    m_resultListContainer = createResultsPane();
    m_detailPanel = createDetailsPane();
    panes->addWidget(m_resultListContainer, 5);
    panes->addWidget(m_detailPanel, 3);
    body->addLayout(panes, 1);

    auto *footer = new QFrame(surface);
    footer->setObjectName("matchFooter");
    auto *actions = new QHBoxLayout(footer);
    actions->setContentsMargins(0, 10, 0, 0);
    actions->setSpacing(8);
    m_mediaLabel = new ElidedLabel(footer);
    m_mediaLabel->setObjectName("matchMedia");
    m_mediaLabel->setTextFormat(Qt::PlainText);
    const QString media = m_context.displayTitle().trimmed();
    if (!media.isEmpty()) m_mediaLabel->setFullText(tr("Now playing · %1").arg(media));
    actions->addWidget(m_mediaLabel, 6);
    m_detailsButton = new QPushButton(tr("Danmaku Details"), footer);
    m_detailsButton->setObjectName("matchDetailsButton");
    m_detailsButton->setCheckable(true);
    m_detailsButton->setCursor(Qt::PointingHandCursor);
    actions->addWidget(m_detailsButton);
    actions->addStretch(1);
    auto *cancelButton = new QPushButton(tr("Cancel"), footer);
    cancelButton->setObjectName("matchCancelButton");
    cancelButton->setCursor(Qt::PointingHandCursor);
    actions->addWidget(cancelButton);
    m_applyButton = new QPushButton(tr("Load Danmaku"), footer);
    m_applyButton->setObjectName("matchLoadButton");
    m_applyButton->setCursor(Qt::PointingHandCursor);
    actions->addWidget(m_applyButton);
    body->addWidget(footer);

    connect(cancelButton, &QPushButton::clicked, this, &PlayerOverlayDialog::reject);
    connect(m_applyButton, &QPushButton::clicked, this, [this]() {
        if (!m_isLoading && selectedCandidate().isValid()) accept();
    });
    connect(m_searchButton, &QPushButton::clicked, this, &PlayerDanmakuIdentifyDialog::triggerSearch);
    connect(m_searchEdit, &QLineEdit::returnPressed, this, &PlayerDanmakuIdentifyDialog::triggerSearch);
    connect(m_detailsButton, &QPushButton::toggled, this, &PlayerDanmakuIdentifyDialog::updatePanes);
    connect(m_resultList, &QListWidget::currentItemChanged, this, [this]() {
        refreshDetail();
        updatePanes();
    });
    connect(m_resultList, &QListWidget::itemDoubleClicked, m_applyButton, &QPushButton::click);
    auto *confirm = new QShortcut(m_resultList);
    confirm->setKeys({QKeySequence(Qt::Key_Return), QKeySequence(Qt::Key_Enter)});
    confirm->setContext(Qt::WidgetShortcut);
    connect(confirm, &QShortcut::activated, m_applyButton, &QPushButton::click);
    connect(m_filterEdit, &QLineEdit::textChanged, this, &PlayerDanmakuIdentifyDialog::applyResultFilter);
    connect(m_serverFilter, &QComboBox::currentIndexChanged, this, [this](int index) {
        applyResultFilter();
        qDebug() << "[Danmaku][IdentifyDialog] Source filter changed"
                 << "| specificSource:" << (index > 0)
                 << "| visibleCount:" << m_visibleResultCount
                 << "| totalCount:" << m_resultList->count();
    });
    setFocusProxy(m_searchEdit);
    updateUiState();
}

QWidget *PlayerDanmakuIdentifyDialog::createResultsPane()
{
    
    auto *panel = new QFrame(surfaceWidget());
    panel->setObjectName("matchResultsPanel");
    auto *layout = new QVBoxLayout(panel);
    layout->setContentsMargins(6, 6, 1, 6);
    layout->setSpacing(4);

    auto *header = new QHBoxLayout;
    header->setContentsMargins(8, 2, 7, 4);
    header->setSpacing(8);
    m_statusLabel = new ElidedLabel(panel);
    m_statusLabel->setTextFormat(Qt::PlainText);
    m_statusLabel->setObjectName("matchStatus");
    header->addWidget(m_statusLabel, 1);
    m_serverFilter = new ModernComboBox(panel);
    m_serverFilter->setObjectName("matchServerFilter");
    m_serverFilter->setAccessibleName(tr("Filter by danmaku source"));
    m_serverFilter->setPopupSurface(surfaceWidget());
    m_serverFilter->setMaxVisibleItems(8);
    m_serverFilter->setMaxTextWidth(112);
    m_serverFilter->addItem(tr("All sources"), QString());
    header->addWidget(m_serverFilter);

    m_filterEdit = new QLineEdit(panel);
    m_filterEdit->setObjectName("matchFilter");
    m_filterEdit->setPlaceholderText(tr("Filter results"));
    m_filterEdit->setAccessibleName(tr("Filter results (title, series, server)"));
    m_filterEdit->setToolTip(m_filterEdit->accessibleName());
    m_filterEdit->setClearButtonEnabled(true);
    m_filterEdit->setMaximumWidth(160);
    header->addWidget(m_filterEdit);
    layout->addLayout(header);

    m_resultStack = new QStackedWidget(panel);
    m_resultList = new QListWidget(m_resultStack);
    m_resultList->setObjectName("matchResults");
    m_resultList->setAccessibleName(tr("Search results"));
    m_resultList->setFrameShape(QFrame::NoFrame);
    m_resultList->setSelectionMode(QAbstractItemView::SingleSelection);
    m_resultList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_resultList->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_resultList->setUniformItemSizes(true);
    m_resultList->setMouseTracking(true);
    m_resultList->setItemDelegate(new TwoLineItemDelegate(m_resultList));
    m_resultStack->addWidget(m_resultList);

    m_emptyLabel = new QLabel(m_resultStack);
    m_emptyLabel->setObjectName("matchEmpty");
    m_emptyLabel->setAlignment(Qt::AlignCenter);
    m_emptyLabel->setTextFormat(Qt::PlainText);
    m_emptyLabel->setWordWrap(true);
    m_resultStack->addWidget(m_emptyLabel);
    m_loadingOverlay = new LoadingOverlay(m_resultStack);
    m_loadingOverlay->setHudPanelVisible(false);
    m_loadingOverlay->setSubtleOverlay(true);
    m_resultStack->addWidget(m_loadingOverlay);
    layout->addWidget(m_resultStack, 1);
    return panel;
}

QWidget *PlayerDanmakuIdentifyDialog::createDetailsPane()
{
    auto *panel = new QFrame(surfaceWidget());
    panel->setObjectName("matchDetailPanel");
    auto *layout = new QVBoxLayout(panel);
    layout->setContentsMargins(14, 12, 1, 10);
    layout->setSpacing(10);
    auto *heading = new QLabel(tr("Danmaku Details"), panel);
    heading->setObjectName("matchStatus");
    layout->addWidget(heading);

    auto *scroll = new QScrollArea(panel);
    scroll->setObjectName("matchDetailScroll");
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    
    auto *content = new QWidget(scroll->viewport());
    auto *fields = new QVBoxLayout(content);
    fields->setContentsMargins(0, 0, 12, 2);
    fields->setSpacing(6);
    const auto addText = [content](const QString &name) {
        auto *label = new QLabel(content);
        label->setObjectName(name);
        label->setTextFormat(Qt::PlainText);
        label->setTextInteractionFlags(Qt::TextSelectableByMouse);
        label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        label->setWordWrap(true);
        return label;
    };
    m_detailTitle = addText("matchDetailTitle");
    m_detailSeries = addText("matchDetailSeries");
    fields->addWidget(m_detailTitle);
    fields->addWidget(m_detailSeries);
    auto *rule = new QFrame(content);
    rule->setObjectName("matchDivider");
    rule->setFixedHeight(1);
    fields->addSpacing(4);
    fields->addWidget(rule);
    fields->addSpacing(4);
    m_detailForm = new QFormLayout;
    m_detailForm->setContentsMargins(0, 0, 0, 0);
    m_detailForm->setHorizontalSpacing(12);
    m_detailForm->setVerticalSpacing(8);
    m_detailForm->setLabelAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_detailForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    const auto addField = [this, content, &addText](const QString &name) {
        auto *caption = new QLabel(name, content);
        caption->setObjectName("matchFieldCaption");
        auto *value = addText("matchFieldValue");
        value->setAccessibleName(name);
        m_detailForm->addRow(caption, value);
        return value;
    };
    m_serverValue = addField(tr("Source"));
    m_providerValue = addField(tr("Provider"));
    m_countValue = addField(tr("Comments"));
    m_episodeValue = addField(tr("Episode"));
    m_scoreValue = addField(tr("Match score"));
    m_reasonValue = addField(tr("Matched by"));
    m_targetValue = addField(tr("Source ID"));
    fields->addLayout(m_detailForm);
    fields->addStretch(1);
    scroll->setWidget(content);
    content->setAutoFillBackground(false);
    scroll->viewport()->setAutoFillBackground(false);
    layout->addWidget(scroll, 1);
    return panel;
}

DanmakuMatchCandidate PlayerDanmakuIdentifyDialog::selectedCandidate() const
{
    const QListWidgetItem *item =
        m_resultList ? m_resultList->currentItem() : nullptr;
    if (!item || item->isHidden()) {
        return {};
    }

    const QVariant data = item->data(kDanmakuCandidateRole);
    if (!data.canConvert<DanmakuMatchCandidate>()) {
        return {};
    }
    return data.value<DanmakuMatchCandidate>();
}

void PlayerDanmakuIdentifyDialog::showEvent(QShowEvent *event)
{
    PlayerOverlayDialog::showEvent(event);
    updatePanes();
    if (m_searchEdit) {
        m_searchEdit->setFocus();
        m_searchEdit->selectAll();
    }

    if (!m_loaded) {
        m_loaded = true;
        triggerSearch();
    }
}

void PlayerDanmakuIdentifyDialog::resizeEvent(QResizeEvent *event)
{
    PlayerOverlayDialog::resizeEvent(event);
    if (m_detailsButton) updatePanes();
}

QCoro::Task<void> PlayerDanmakuIdentifyDialog::searchMatches(QString queryText)
{
    QPointer<PlayerDanmakuIdentifyDialog> safeThis(this);
    QPointer<QEmbyCore> core(m_core);
    const DanmakuMediaContext context = m_context;
    queryText = queryText.trimmed();
    if (queryText.isEmpty()) {
        queryText = context.displayTitle().trimmed();
    }
    if (queryText.isEmpty()) {
        queryText = context.title.trimmed();
    }

    if (!core || !core->danmakuService()) {
        m_searchFailed = true;
        rebuildResultList({});
        co_return;
    }

    m_isLoading = true;
    m_searchFailed = false;
    updateUiState();

    qDebug().noquote()
        << "[Danmaku][IdentifyDialog] Search start"
        << "| mediaId:" << context.mediaId
        << "| keyword:" << queryText;

    try {
        const QList<DanmakuMatchCandidate> results =
            co_await core->danmakuService()->searchAllCandidates(context,
                                                                 queryText);
        if (!safeThis) {
            co_return;
        }

        safeThis->m_isLoading = false;
        safeThis->rebuildResultList(results);

        qDebug().noquote()
            << "[Danmaku][IdentifyDialog] Search finished"
            << "| mediaId:" << context.mediaId
            << "| resultCount:" << results.size();
    } catch (const std::exception &e) {
        if (!safeThis) {
            co_return;
        }

        safeThis->m_isLoading = false;
        safeThis->m_searchFailed = true;
        safeThis->rebuildResultList({});

        qWarning().noquote()
            << "[Danmaku][IdentifyDialog] Search failed"
            << "| mediaId:" << context.mediaId
            << "| keyword:" << queryText
            << "| error:" << e.what();
        ModernToast::showMessage(
            tr("Failed to search danmaku: %1").arg(QString::fromUtf8(e.what())),
            3000);
    }
}

void PlayerDanmakuIdentifyDialog::triggerSearch()
{
    if (!m_searchEdit || m_isLoading) {
        return;
    }
    m_pendingTask = searchMatches(m_searchEdit->text());
}

void PlayerDanmakuIdentifyDialog::rebuildResultList(const QList<DanmakuMatchCandidate> &results)
{
    {
        const QSignalBlocker listBlocker(m_resultList);
        const QSignalBlocker filterBlocker(m_serverFilter);
        const QVariant previousSource = m_serverFilter->currentData();
        m_serverFilter->clear();
        m_serverFilter->addItem(tr("All sources"), QString());
        m_serverCount = 0;
        QSet<QString> sourceKeys;
        QHash<QString, int> sourceNameCounts;
        m_resultList->clear();
        for (const auto &candidate : results) {
            const QString series = candidate.subtitle.trimmed();
            QString title = candidate.title.trimmed();
            if (title.isEmpty()) title = series.isEmpty() ? tr("Unknown Danmaku") : series;
            const QString server = candidateServerDisplayName(candidate);
            const QString sourceKey = candidateSourceKey(candidate);
            if (candidate.isValid() && !sourceKeys.contains(sourceKey)) {
                sourceKeys.insert(sourceKey);
                const int nameCount = ++sourceNameCounts[server];
                const QString label = nameCount == 1 ? server : tr("%1 (%2)").arg(server).arg(nameCount);
                m_serverFilter->addItem(label, sourceKey);
                m_serverFilter->setItemData(m_serverFilter->count() - 1, label, Qt::ToolTipRole);
                if (!isLocalCandidate(candidate)) ++m_serverCount;
            }
            QStringList summary{server};
            if (candidate.commentCount > 0)
                summary << tr("%1 comments").arg(candidate.commentCount);
            if (!series.isEmpty() && series != title) summary << series;

            auto *item = new QListWidgetItem(title, m_resultList);
            const QString description = summary.join(QStringLiteral(" · "));
            item->setData(Qt::AccessibleDescriptionRole, description);
            item->setData(kDanmakuCandidateRole, QVariant::fromValue(candidate));
            item->setData(kSourceKeyRole, sourceKey);
            const QStringList searchTerms{title, series, candidate.displayText(), description, candidate.endpointName,
                providerDisplayName(candidate.provider), candidate.provider, candidate.targetId};
            item->setData(kFilterTextRole, searchTerms.join(QChar::LineFeed));
            item->setToolTip(Qt::convertFromPlainText(title + QChar::LineFeed + description));
        }
        if (auto *active = refreshActiveResult()) m_resultList->setCurrentItem(active);
        m_serverFilter->setCurrentIndex(qMax(0, m_serverFilter->findData(previousSource)));
        m_serverFilter->setToolTip(m_serverFilter->currentText());
    }
    applyResultFilter();
}

void PlayerDanmakuIdentifyDialog::setActiveSource(QString targetId, QString endpointId, QString provider)
{
    if (m_activeTargetId == targetId && m_activeEndpointId == endpointId && m_activeProvider == provider) {
        return;
    }
    m_activeTargetId = std::move(targetId);
    m_activeEndpointId = std::move(endpointId);
    m_activeProvider = std::move(provider);
    refreshActiveResult();
}

QListWidgetItem *PlayerDanmakuIdentifyDialog::refreshActiveResult()
{
    QListWidgetItem *active = nullptr;
    for (int i = 0; i < m_resultList->count(); ++i) {
        auto *item = m_resultList->item(i);
        const auto candidate = item->data(kDanmakuCandidateRole).value<DanmakuMatchCandidate>();
        const bool inUse = !active && !m_activeTargetId.isEmpty() && candidate.targetId == m_activeTargetId
            && (m_activeEndpointId.isEmpty() || candidate.endpointId == m_activeEndpointId)
            && (m_activeProvider.isEmpty() || candidate.provider == m_activeProvider);
        if (inUse) active = item;
        const bool wasHighlighted = !item->data(TwoLineItemDelegate::HighlightLabelRole).toString().isEmpty();
        if (inUse == wasHighlighted) continue;

        const QString label = inUse ? tr("In use") : QString();
        item->setData(TwoLineItemDelegate::HighlightLabelRole, label);
        item->setData(Qt::AccessibleTextRole, inUse ? QVariant(label + QStringLiteral(" · ") + item->text())
                                                   : QVariant());
    }
    return active;
}

void PlayerDanmakuIdentifyDialog::applyResultFilter()
{
    const QString filter = m_filterEdit->text().trimmed();
    const QString sourceKey = m_serverFilter->currentData().toString();
    {
        const QSignalBlocker blocker(m_resultList);
        auto *previous = m_resultList->currentItem();
        QListWidgetItem *first = nullptr;
        m_visibleResultCount = 0;
        for (int i = 0; i < m_resultList->count(); ++i) {
            auto *item = m_resultList->item(i);
            const bool sourceMatches = sourceKey.isEmpty() || item->data(kSourceKeyRole).toString() == sourceKey;
            const bool textMatches = filter.isEmpty() ||
                item->data(kFilterTextRole).toString().contains(filter, Qt::CaseInsensitive);
            const bool match = sourceMatches && textMatches;
            item->setHidden(!match);
            if (match) {
                ++m_visibleResultCount;
                if (!first) first = item;
            }
        }
        m_resultList->setCurrentItem(previous && !previous->isHidden() ? previous : first);
    }
    refreshDetail();
    updateUiState();
    if (m_resultList->isVisible() && m_resultList->currentItem())
        m_resultList->scrollToItem(m_resultList->currentItem(), QAbstractItemView::EnsureVisible);
}

void PlayerDanmakuIdentifyDialog::refreshDetail()
{
    const auto candidate = selectedCandidate();
    if (!candidate.isValid()) return;

    m_detailTitle->setText(m_resultList->currentItem()->text());
    const QString series = candidate.subtitle.trimmed();
    m_detailSeries->setText(series);
    m_detailSeries->setVisible(!series.isEmpty() && series != m_detailTitle->text());
    const auto setField = [this](QLabel *value, const QString &text) {
        value->setText(text);
        m_detailForm->labelForField(value)->setVisible(!text.isEmpty());
        value->setVisible(!text.isEmpty());
    };
    const QString server = candidateServerDisplayName(candidate);
    const QString provider = providerDisplayName(candidate.provider);
    setField(m_serverValue, server);
    setField(m_providerValue, !isLocalCandidate(candidate) && provider != server ? provider : QString());
    setField(m_countValue, candidate.commentCount > 0 ? locale().toString(candidate.commentCount)
                                                      : tr("Unknown"));
    QString episode;
    if (candidate.seasonNumber >= 0 && candidate.episodeNumber >= 0) {
        episode = tr("S%1E%2").arg(candidate.seasonNumber, 2, 10, QChar('0'))
                              .arg(candidate.episodeNumber, 2, 10, QChar('0'));
    } else if (candidate.episodeNumber >= 0) {
        episode = tr("Episode %1").arg(candidate.episodeNumber);
    } else if (candidate.seasonNumber >= 0) {
        episode = tr("Season %1").arg(candidate.seasonNumber);
    }
    setField(m_episodeValue, episode);
    setField(m_scoreValue, candidate.score > 0 ? locale().toString(candidate.score, 'f', 1) : QString());
    QString reason = candidate.matchReason.trimmed();
    if (reason == "search") reason = tr("Title search");
    else if (reason == "filename") reason = tr("File name");
    else if (candidate.isHashMatch()) reason = tr("File hash");
    else if (candidate.isProviderIdMatch()) reason = tr("TMDB ID");
    else if (reason == "match-candidate") reason = tr("Provider suggestion");
    else if (reason == "local-file" || reason == "manual-local-file") reason = tr("Local File");
    setField(m_reasonValue, reason);
    const QString targetLabel = isLocalCandidate(candidate) ? tr("File path") : tr("Source ID");
    qobject_cast<QLabel *>(m_detailForm->labelForField(m_targetValue))->setText(targetLabel);
    m_targetValue->setAccessibleName(targetLabel);
    setField(m_targetValue, candidate.targetId.trimmed());
}

void PlayerDanmakuIdentifyDialog::updateUiState()
{
    const int total = m_resultList->count();
    m_searchEdit->setReadOnly(m_isLoading);
    m_searchButton->setEnabled(!m_isLoading);
    m_filterEdit->setEnabled(!m_isLoading && total > 0);
    m_serverFilter->setEnabled(!m_isLoading && m_serverFilter->count() > 1);
    QString status;
    if (m_isLoading) {
        status = tr("Searching...");
        m_resultStack->setCurrentWidget(m_loadingOverlay);
        m_loadingOverlay->start();
    } else {
        if (m_resultStack->currentWidget() == m_loadingOverlay) m_loadingOverlay->forceStop();
        if (m_visibleResultCount > 0) {
            m_resultStack->setCurrentWidget(m_resultList);
        } else {
            const QString emptyText = m_searchFailed ? tr("Search failed. Try again.")
                : total > 0 ? tr("No matches for this filter. Clear it to see all results.")
                            : tr("No matches found. Try another title or keyword.");
            m_emptyLabel->setText(emptyText);
            m_resultStack->setCurrentWidget(m_emptyLabel);
        }
        if (total == 0) status = tr("Search results");
        else if (m_serverFilter->currentIndex() > 0 || !m_filterEdit->text().trimmed().isEmpty())
            status = tr("%1 of %2 matches").arg(m_visibleResultCount).arg(total);
        else {
            status = total == 1 ? tr("1 match") : tr("%1 matches").arg(total);
            if (m_serverCount > 0) {
                const QString servers = m_serverCount == 1 ? tr("1 server") : tr("%1 servers").arg(m_serverCount);
                status += QStringLiteral(" · ") + servers;
            }
        }
    }
    m_statusLabel->setFullText(status);
    updatePanes();
}

void PlayerDanmakuIdentifyDialog::updatePanes()
{
    const bool compact = surfaceWidget()->width() < 660;
    const bool available = !m_isLoading && selectedCandidate().isValid();
    if (!compact || !available) {
        const QSignalBlocker blocker(m_detailsButton);
        m_detailsButton->setChecked(false);
    }
    const bool showDetailsOnly = compact && m_detailsButton->isChecked();
    m_detailsButton->setVisible(compact && available);
    m_detailsButton->setText(showDetailsOnly ? tr("Back to results") : tr("Details"));
    m_resultListContainer->setVisible(!showDetailsOnly);
    m_detailPanel->setVisible(available && (!compact || showDetailsOnly));
    m_mediaLabel->setVisible(!compact || (!available && surfaceWidget()->width() >= 440));
    m_applyButton->setEnabled(available);
}
