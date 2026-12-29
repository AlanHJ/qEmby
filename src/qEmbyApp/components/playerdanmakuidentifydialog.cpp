#include "playerdanmakuidentifydialog.h"

#include "loadingoverlay.h"
#include "elidedlabel.h"
#include "moderncombobox.h"
#include "danmakupreferencecombo.h"
#include "inlinetogglebutton.h"
#include <config/config_keys.h>
#include <config/configstore.h>
#include "trailingwidgetlineedit.h"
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
#include <QTimer>
#include <QToolButton>
#include <QShowEvent>
#include <QSize>
#include <QSignalBlocker>
#include <QtGlobal>
#include <QVBoxLayout>
#include <algorithm>
#include <exception>
#include <utility>

namespace {

constexpr int kDanmakuCandidateRole = Qt::UserRole;
constexpr int kFilterTextRole = Qt::UserRole + 1;
constexpr int kSourceKeyRole = Qt::UserRole + 2;
constexpr int kMatchScoreRole = TwoLineItemDelegate::SubtitleRole + 1;
constexpr int kCommentCountRole = kMatchScoreRole + 1;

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
    const QString media = m_context.displayTitle().trimmed();
    if (!media.isEmpty()) m_nowPlayingText = tr("Now playing · %1").arg(media);
    setCenteredTitleHint(m_nowPlayingText);
    m_messageTimer = new QTimer(this);
    m_messageTimer->setSingleShot(true);
    connect(m_messageTimer, &QTimer::timeout, this, [this] { setCenteredTitleHint(m_nowPlayingText); });
    auto *surface = surfaceWidget();
    auto *body = contentLayout();
    body->setContentsMargins(18, 14, 18, 12);
    body->setSpacing(12);

    m_searchRows = new QBoxLayout(QBoxLayout::LeftToRight);
    m_searchRows->setSpacing(6);
    auto *searchRow = new QHBoxLayout;
    searchRow->setSpacing(6);
    m_searchEdit = new TrailingWidgetLineEdit(surface);
    m_searchEdit->setObjectName("matchSearch");
    m_searchEdit->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_searchEdit->setMinimumWidth(100);
    m_searchEdit->setPlaceholderText(tr("Enter title or keyword"));
    m_searchEdit->setAccessibleName(tr("Search Danmaku"));
    m_searchEdit->addAction(QIcon(QStringLiteral(":/svg/dark/search.svg")), QLineEdit::LeadingPosition);
    m_searchClear = addClearButton(m_searchEdit, tr("Clear search"));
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
    m_detailsButton = new QPushButton(tr("Details"), surface);
    m_detailsButton->setObjectName("matchDetailsButton");
    m_detailsButton->setCheckable(true);
    m_detailsButton->setCursor(Qt::PointingHandCursor);
    m_detailsButton->hide();
    searchRow->addWidget(m_detailsButton);
    m_searchRows->addLayout(searchRow, 1);

    auto *preferences = new QHBoxLayout;
    preferences->setSpacing(6);
    m_autoButton = new QPushButton(tr("Auto Match"), surface);
    m_autoButton->setObjectName("matchAutoButton");
    m_autoButton->setCursor(Qt::PointingHandCursor);
    m_autoButton->setToolTip(tr("Choose and load a matching result from this list now"));
    connect(m_autoButton, &QPushButton::clicked, this, &PlayerDanmakuIdentifyDialog::autoMatch);
    preferences->addWidget(m_autoButton);
    using Kind = DanmakuPreferenceCombo::Kind;
    for (const auto kind : {Kind::MatchStrategy, Kind::PreferredEndpoint}) {
        auto *combo = new DanmakuPreferenceCombo(kind, m_context.serverId, surface);
        combo->setPopupSurface(surface, ModernComboBox::Density::Compact);
        combo->setMaxTextWidth(kind == Kind::MatchStrategy ? 108 : 134);
        combo->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        combo->setMinimumWidth(92);
        preferences->addWidget(combo);
    }
    auto *matchOnPlay = new InlineToggleButton(surface);
    matchOnPlay->setObjectName("matchOnPlay");
    matchOnPlay->setText(tr("Match on play"));
    const auto autoKey = ConfigKeys::forServer(m_context.serverId, ConfigKeys::DanmakuAutoMatch);
    auto *store = ConfigStore::instance();
    matchOnPlay->setChecked(store->get<bool>(autoKey, true));
    connect(matchOnPlay, &InlineToggleButton::clicked, this, [store, autoKey](bool enabled) {
        store->set(autoKey, enabled);
    });
    connect(store, &ConfigStore::valueChanged, matchOnPlay,
            [autoKey, matchOnPlay](const QString &key, const QVariant &value) {
        if (key == autoKey) matchOnPlay->setChecked(value.toBool());
    });
    preferences->addWidget(matchOnPlay);
    m_searchRows->addLayout(preferences);
    body->addLayout(m_searchRows);

    auto *panes = new QHBoxLayout;
    panes->setSpacing(12);
    m_resultListContainer = createResultsPane();
    m_detailPanel = createDetailsPane();
    panes->addWidget(m_resultListContainer, 5);
    panes->addWidget(m_detailPanel, 3);
    body->addLayout(panes, 1);

    connect(m_searchButton, &QPushButton::clicked, this, &PlayerDanmakuIdentifyDialog::triggerSearch);
    connect(m_searchEdit, &QLineEdit::returnPressed, this, &PlayerDanmakuIdentifyDialog::triggerSearch);
    connect(m_detailsButton, &QPushButton::toggled, this, &PlayerDanmakuIdentifyDialog::updatePanes);


    connect(m_resultList, &QListWidget::itemPressed, this, [this]() { m_userSelectedResult = true; });
    connect(m_resultList, &QListWidget::currentItemChanged, this, [this]() {
        m_userSelectedResult = m_resultList->currentItem() != nullptr;
        refreshDetail();
        updatePanes();
    });
    connect(m_resultDelegate, &TwoLineItemDelegate::actionTriggered, this, [this](const QModelIndex &index) {
        requestLoad(m_resultList->item(index.row()));
    });
    connect(m_resultList, &QListWidget::itemDoubleClicked, this,
            [this](QListWidgetItem *item) { requestLoad(item); });
    auto *confirm = new QShortcut(m_resultList);
    confirm->setKeys({QKeySequence(Qt::Key_Return), QKeySequence(Qt::Key_Enter)});
    confirm->setContext(Qt::WidgetShortcut);
    confirm->setAutoRepeat(false);
    connect(confirm, &QShortcut::activated, this, [this] { requestLoad(m_resultList->currentItem()); });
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

QToolButton *PlayerDanmakuIdentifyDialog::addClearButton(TrailingWidgetLineEdit *edit,
                                                        const QString &label)
{
    auto *button = new QToolButton(edit);
    button->setObjectName("matchClearButton");
    button->setAccessibleName(label);
    button->setToolTip(label);
    button->setToolButtonStyle(Qt::ToolButtonIconOnly);
    button->setCursor(Qt::PointingHandCursor);
    button->setFocusPolicy(Qt::NoFocus);
    button->setIcon(QIcon(QStringLiteral(":/svg/dark/close.svg")));
    button->setIconSize(QSize(9, 9));
    edit->setTrailingWidget(button);
    button->setVisible(!edit->text().isEmpty());
    connect(edit, &QLineEdit::textChanged, button, [edit, button](const QString &text) {
        button->setVisible(!text.isEmpty() && !edit->isReadOnly());
    });
    connect(button, &QToolButton::clicked, edit, [edit] {
        if (edit->isReadOnly()) return;
        edit->setFocus(Qt::MouseFocusReason);
        edit->clear();
    });
    return button;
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
    header->setSpacing(6);
    m_statusLabel = new ElidedLabel(panel);
    m_statusLabel->setTextFormat(Qt::PlainText);
    m_statusLabel->setObjectName("matchStatus");
    header->addWidget(m_statusLabel, 6);
    m_serverFilter = new ModernComboBox(panel);
    m_serverFilter->setObjectName("matchServerFilter");
    m_serverFilter->setAccessibleName(tr("Filter by danmaku source"));
    m_serverFilter->setPopupSurface(surfaceWidget(), ModernComboBox::Density::Compact);
    m_serverFilter->setMaxVisibleItems(8);
    m_serverFilter->addItem(tr("All sources"), QString());
    m_serverFilter->setMaxTextWidth(68);
    m_serverFilter->setMinimumWidth(88);
    header->addWidget(m_serverFilter);
    m_resultOrder = new DanmakuPreferenceCombo(
        DanmakuPreferenceCombo::Kind::ResultOrder, m_context.serverId, panel);
    m_resultOrder->setPopupSurface(surfaceWidget(), ModernComboBox::Density::Compact);
    m_resultOrder->setMaxTextWidth(96);
    m_resultOrder->setMinimumWidth(94);
    header->addWidget(m_resultOrder);
    connect(m_resultOrder, &QComboBox::currentIndexChanged, this, [this] {
        refreshResults();
        m_resultList->scrollToTop();
    });

    m_filterEdit = new TrailingWidgetLineEdit(panel);
    m_filterEdit->setObjectName("matchFilter");
    m_filterEdit->setPlaceholderText(tr("Filter results"));
    m_filterEdit->setAccessibleName(tr("Filter results (title, series, server)"));
    m_filterEdit->setToolTip(m_filterEdit->accessibleName());
    addClearButton(m_filterEdit, tr("Clear filter"));

    m_filterEdit->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    m_filterEdit->setMinimumWidth(72);
    m_filterEdit->setMaximumWidth(160);
    header->addWidget(m_filterEdit, 5);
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
    m_resultDelegate = new TwoLineItemDelegate(
        m_resultList, QIcon(QStringLiteral(":/svg/dark/danmaku-auto-load.svg")), tr("Load Danmaku"));
    m_resultDelegate->setTitleColumns({
        {kMatchScoreRole, QIcon(QStringLiteral(":/svg/dark/star.svg")), locale().toString(200.0, 'f', 1)},
        {kCommentCountRole, QIcon(QStringLiteral(":/svg/dark/danmaku.svg")), locale().toString(999999)}
    });
    m_resultList->setItemDelegate(m_resultDelegate);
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
    layout->setContentsMargins(16, 12, 1, 12);
    layout->setSpacing(12);
    auto *header = new QHBoxLayout;
    header->setContentsMargins(0, 0, 15, 0);
    auto *heading = new QLabel(tr("Danmaku Details"), panel);
    heading->setObjectName("matchDetailHeading");
    header->addWidget(heading, 1);
    m_detailInUse = new QLabel(tr("In use"), panel);
    m_detailInUse->setObjectName("matchDetailInUse");
    m_detailInUse->hide();
    header->addWidget(m_detailInUse, 0, Qt::AlignVCenter);
    layout->addLayout(header);

    auto *scroll = new QScrollArea(panel);
    scroll->setObjectName("matchDetailScroll");
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    
    auto *content = new QWidget(scroll->viewport());
    auto *fields = new QVBoxLayout(content);
    fields->setContentsMargins(0, 0, 15, 2);
    fields->setSpacing(4);
    const auto addText = [](QWidget *parent, const QString &name) {
        auto *label = new QLabel(parent);
        label->setObjectName(name);
        label->setTextFormat(Qt::PlainText);
        label->setTextInteractionFlags(Qt::TextSelectableByMouse);
        label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        label->setWordWrap(true);
        return label;
    };
    m_detailTitle = addText(content, "matchDetailTitle");
    m_detailSeries = addText(content, "matchDetailSeries");
    fields->addWidget(m_detailTitle);
    fields->addWidget(m_detailSeries);

    auto *metrics = new QFrame(content);
    metrics->setObjectName("matchDetailMetrics");
    auto *metricRow = new QHBoxLayout(metrics);
    metricRow->setContentsMargins(6, 10, 6, 10);
    metricRow->setSpacing(6);
    const auto addMetric = [metrics, metricRow, &addText](const QString &name, const QString &iconPath) {
        auto *column = new QVBoxLayout;
        column->setSpacing(3);
        auto *captionRow = new QHBoxLayout;
        captionRow->setSpacing(5);
        auto *icon = new QLabel(metrics);
        icon->setPixmap(QIcon(iconPath).pixmap(QSize(13, 13), metrics->devicePixelRatioF()));
        auto *caption = new QLabel(name, metrics);
        caption->setObjectName("matchMetricCaption");
        captionRow->addStretch();
        captionRow->addWidget(icon);
        captionRow->addWidget(caption);
        captionRow->addStretch();
        column->addLayout(captionRow);
        auto *value = addText(metrics, "matchMetricValue");
        value->setAlignment(Qt::AlignCenter);
        value->setAccessibleName(name);
        column->addWidget(value);
        metricRow->addLayout(column, 1);
        return value;
    };
    m_scoreValue = addMetric(tr("Match score"), QStringLiteral(":/svg/dark/star.svg"));
    auto *divider = new QFrame(metrics);
    divider->setObjectName("matchDivider");
    divider->setFixedWidth(1);
    metricRow->addWidget(divider);
    m_countValue = addMetric(tr("Comments"), QStringLiteral(":/svg/dark/danmaku.svg"));
    fields->addSpacing(10);
    fields->addWidget(metrics);
    fields->addSpacing(10);

    m_detailForm = new QFormLayout;
    m_detailForm->setContentsMargins(0, 0, 0, 0);
    m_detailForm->setHorizontalSpacing(14);
    m_detailForm->setVerticalSpacing(11);
    m_detailForm->setLabelAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_detailForm->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    const auto addField = [this, content, &addText](const QString &name) {
        auto *caption = new QLabel(name, content);
        caption->setObjectName("matchFieldCaption");
        auto *value = addText(content, "matchFieldValue");
        value->setAlignment(Qt::AlignRight | Qt::AlignTop);
        value->setAccessibleName(name);
        m_detailForm->addRow(caption, value);
        return value;
    };
    m_serverValue = addField(tr("Source"));
    m_providerValue = addField(tr("Provider"));
    m_episodeValue = addField(tr("Episode"));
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
    if (m_detailPanel) updatePanes();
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

    m_isSearching = true;
    m_userSelectedResult = false;
    m_searchFailed = false;
    rebuildResultList({});

    qDebug().noquote()
        << "[Danmaku][IdentifyDialog] Search start"
        << "| mediaId:" << context.mediaId
        << "| keyword:" << queryText;

    try {
        const auto progress = [safeThis](QList<DanmakuMatchCandidate> partial) {
            if (safeThis && safeThis->m_isSearching) safeThis->rebuildResultList(partial);
        };
        const auto results = co_await core->danmakuService()->searchAllCandidates(context, queryText, progress);
        if (!safeThis) {
            co_return;
        }

        safeThis->m_isSearching = false;
        safeThis->rebuildResultList(results);

        qDebug().noquote()
            << "[Danmaku][IdentifyDialog] Search finished"
            << "| mediaId:" << context.mediaId
            << "| resultCount:" << results.size();
    } catch (const std::exception &e) {
        if (!safeThis) {
            co_return;
        }

        safeThis->m_isSearching = false;
        safeThis->m_searchFailed = true;
        safeThis->rebuildResultList({});

        qWarning().noquote()
            << "[Danmaku][IdentifyDialog] Search failed"
            << "| mediaId:" << context.mediaId
            << "| keyword:" << queryText
            << "| error:" << e.what();
        ModernToast::showMessage(
            tr("Failed to search danmaku: %1").arg(QString::fromUtf8(e.what())),
            3000, ModernToast::Appearance::Player);
    }
}

void PlayerDanmakuIdentifyDialog::triggerSearch()
{
    if (!m_searchEdit || m_isSearching) {
        return;
    }
    m_pendingTask = searchMatches(m_searchEdit->text());
}

void PlayerDanmakuIdentifyDialog::autoMatch()
{
    if (!m_core || !m_core->danmakuService() || m_loadingDanmaku || m_isSearching) return;
    QList<DanmakuMatchCandidate> visible;
    for (int row = 0; row < m_resultList->count(); ++row) {
        auto *item = m_resultList->item(row);
        if (!item->isHidden()) visible.append(item->data(kDanmakuCandidateRole).value<DanmakuMatchCandidate>());
    }
    const auto match = m_core->danmakuService()->chooseFromResults(m_context, std::move(visible));
    if (!match.isValid()) {
        showDanmakuMessage(tr("No reliable match in the current results"));
        return;
    }
    for (int row = 0; row < m_resultList->count(); ++row) {
        auto *item = m_resultList->item(row);
        const auto candidate = item->data(kDanmakuCandidateRole).value<DanmakuMatchCandidate>();
        if (!item->isHidden() && candidate.provider == match.provider &&
            candidate.endpointId == match.endpointId && candidate.targetId == match.targetId) {
            m_resultList->scrollToItem(item);

            requestLoad(item, false);
            return;
        }
    }
}

void PlayerDanmakuIdentifyDialog::rebuildResultList(const QList<DanmakuMatchCandidate> &results)
{
    m_results = results;
    refreshResults();
}

void PlayerDanmakuIdentifyDialog::refreshResults()
{
    auto results = m_results;
    for (auto &candidate : results) {
        const auto key = qMakePair(candidateSourceKey(candidate), candidate.targetId);
        if (m_activeCommentCount > 0 && candidate.targetId == m_activeTargetId &&
            (m_activeEndpointId.isEmpty() || candidate.endpointId == m_activeEndpointId) &&
            (m_activeProvider.isEmpty() || candidate.provider == m_activeProvider))
            m_loadedCounts.insert(key, m_activeCommentCount);
        if (const int count = m_loadedCounts.value(key); count > 0) {
            candidate.commentCount = count;
            candidate.confirmedEmpty = false;
        }
    }
    const auto order = m_resultOrder->currentData().toString();
    const bool ascending = order.endsWith(QLatin1String("-asc"));
    const bool byCount = order.startsWith(QLatin1String("comments"));
    if (byCount || order.startsWith(QLatin1String("score"))) {

        std::stable_sort(results.begin(), results.end(), [ascending, byCount](const auto &left, const auto &right) {
            if (byCount) {
                const bool knownLeft = left.commentCount > 0 || left.confirmedEmpty;
                const bool knownRight = right.commentCount > 0 || right.confirmedEmpty;
                if (knownLeft != knownRight) return knownLeft;
                return ascending ? left.commentCount < right.commentCount : left.commentCount > right.commentCount;
            }
            return ascending ? left.score < right.score : left.score > right.score;
        });
    }
    {
        const QSignalBlocker listBlocker(m_resultList);
        const QSignalBlocker filterBlocker(m_serverFilter);
        const QVariant previousSource = m_serverFilter->currentData();
        const auto previous = m_userSelectedResult ? selectedCandidate() : DanmakuMatchCandidate{};
        QListWidgetItem *preserved = nullptr;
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
            if (!series.isEmpty() && series != title) summary << series;

            auto *item = new QListWidgetItem(title, m_resultList);
            if (previous.isValid() && previous.provider == candidate.provider &&
                previous.endpointId == candidate.endpointId && previous.targetId == candidate.targetId)
                preserved = item;
            item->setData(TwoLineItemDelegate::SubtitleRole, summary.join(QStringLiteral(" · ")));
            item->setData(kDanmakuCandidateRole, QVariant::fromValue(candidate));
            item->setData(kSourceKeyRole, sourceKey);
            updateResultMetrics(item, candidate, candidate.commentCount);
        }
        auto *active = refreshActiveResult();
        m_userSelectedResult = preserved != nullptr;
        m_resultList->setCurrentItem(preserved ? preserved : active);
        m_serverFilter->setCurrentIndex(qMax(0, m_serverFilter->findData(previousSource)));
        m_serverFilter->setToolTip(m_serverFilter->currentText());
    }
    applyResultFilter();
}

void PlayerDanmakuIdentifyDialog::updateResultMetrics(QListWidgetItem *item,
                                                     const DanmakuMatchCandidate &candidate,
                                                     int commentCount)
{
    const QString score = candidate.score > 0 ? locale().toString(candidate.score, 'f', 1) : tr("Unknown");
    const bool countKnown = commentCount > 0 || candidate.confirmedEmpty;
    const QString count = countKnown ? locale().toString(commentCount) : tr("Unknown");
    item->setData(kMatchScoreRole, score);
    item->setData(kCommentCountRole, count);

    const QString subtitle = item->data(TwoLineItemDelegate::SubtitleRole).toString();
    const QString metrics = tr("Score: %1").arg(score) + QStringLiteral(" · ") + tr("Comments: %1").arg(count);
    const QString description = subtitle + QChar::LineFeed + metrics;
    item->setData(Qt::AccessibleDescriptionRole, description);
    item->setToolTip(Qt::convertFromPlainText(item->text() + QChar::LineFeed + description));
    QStringList searchTerms{item->text(), candidate.subtitle, candidate.displayText(), subtitle,
        candidate.endpointName, providerDisplayName(candidate.provider), candidate.provider, candidate.targetId};
    if (countKnown) searchTerms << tr("%1 comments").arg(commentCount) << count;
    item->setData(kFilterTextRole, searchTerms.join(QChar::LineFeed));
}

void PlayerDanmakuIdentifyDialog::requestLoad(QListWidgetItem *item, bool saveAsManualMatch)
{
    if (m_loadingDanmaku || !item || item->isHidden()) return;
    m_resultList->setCurrentItem(item);
    const auto candidate = selectedCandidate();
    if (!candidate.isValid()) return;
    m_userSelectedResult = true;
    m_loadingCandidate = candidate;
    emit loadRequested(candidate, saveAsManualMatch);
}

void PlayerDanmakuIdentifyDialog::updateLoadAction()
{

    QModelIndex loadingIndex;
    if (m_loadingDanmaku && m_loadingCandidate.isValid()) {
        for (int row = 0; row < m_resultList->count(); ++row) {
            auto *item = m_resultList->item(row);
            if (item->isHidden()) continue;
            const auto candidate = item->data(kDanmakuCandidateRole).value<DanmakuMatchCandidate>();
            if (candidate.provider == m_loadingCandidate.provider &&
                candidate.endpointId == m_loadingCandidate.endpointId &&
                candidate.targetId == m_loadingCandidate.targetId) {
                loadingIndex = m_resultList->indexFromItem(item);
                break;
            }
        }
    }
    m_resultDelegate->setActionLoading(m_loadingDanmaku, loadingIndex);
}

void PlayerDanmakuIdentifyDialog::setDanmakuLoading(bool loading)
{
    if (m_loadingDanmaku == loading) return;
    m_loadingDanmaku = loading;
    m_autoButton->setEnabled(!loading && !m_isSearching && m_visibleResultCount > 0);
    if (loading) {
        m_messageTimer->stop();
        setCenteredTitleHint(tr("Loading danmaku..."));
    } else {
        m_loadingCandidate = {};
        if (!m_messageTimer->isActive()) setCenteredTitleHint(m_nowPlayingText);
    }
    updateLoadAction();
}

void PlayerDanmakuIdentifyDialog::showDanmakuMessage(const QString &message)
{
    setCenteredTitleHint(message.simplified());
    m_messageTimer->start(4000);
}

void PlayerDanmakuIdentifyDialog::setActiveSource(QString targetId, QString endpointId,
                                                  QString provider, int commentCount)
{
    if (m_activeTargetId == targetId && m_activeEndpointId == endpointId &&
        m_activeProvider == provider && m_activeCommentCount == commentCount) {
        return;
    }
    m_activeTargetId = std::move(targetId);
    m_activeEndpointId = std::move(endpointId);
    m_activeProvider = std::move(provider);
    m_activeCommentCount = commentCount;
    refreshResults();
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
                if (!first) {
                    const auto candidate = item->data(kDanmakuCandidateRole).value<DanmakuMatchCandidate>();

                    const bool relevant = !m_context.isEpisode() || candidate.titleSimilarity > 0;
                    if (candidate.plausible || (!m_isSearching && relevant) ||
                        !filter.isEmpty() || !sourceKey.isEmpty())
                        first = item;
                }
            }
        }
        if (!previous || previous->isHidden()) {
            m_userSelectedResult = false;
            m_resultList->setCurrentItem(first);
        }
    }
    refreshDetail();
    updateUiState();
    if (m_loadingDanmaku) updateLoadAction();
    if (m_resultList->isVisible() && m_resultList->currentItem())
        m_resultList->scrollToItem(m_resultList->currentItem(), QAbstractItemView::EnsureVisible);
}

void PlayerDanmakuIdentifyDialog::refreshDetail()
{
    const auto candidate = selectedCandidate();
    if (!candidate.isValid()) return;

    const auto *item = m_resultList->currentItem();
    m_detailInUse->setVisible(!item->data(TwoLineItemDelegate::HighlightLabelRole).toString().isEmpty());
    m_detailTitle->setText(item->text());
    const QString series = candidate.subtitle.trimmed();
    m_detailSeries->setText(series);
    m_detailSeries->setVisible(!series.isEmpty() && series != m_detailTitle->text());
    m_scoreValue->setText(item->data(kMatchScoreRole).toString());
    m_scoreValue->setEnabled(candidate.score > 0);
    m_countValue->setText(item->data(kCommentCountRole).toString());
    m_countValue->setEnabled(candidate.commentCount > 0 || candidate.confirmedEmpty);

    const auto setField = [this](QLabel *value, const QString &text) {
        value->setText(text);
        m_detailForm->labelForField(value)->setVisible(!text.isEmpty());
        value->setVisible(!text.isEmpty());
    };
    const QString server = candidateServerDisplayName(candidate);
    const QString provider = providerDisplayName(candidate.provider);
    setField(m_serverValue, server);
    setField(m_providerValue, !isLocalCandidate(candidate) && provider != server ? provider : QString());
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
    m_searchEdit->setReadOnly(m_isSearching);
    m_searchClear->setVisible(!m_isSearching && !m_searchEdit->text().isEmpty());
    m_searchButton->setEnabled(!m_isSearching);
    m_autoButton->setEnabled(!m_loadingDanmaku && !m_isSearching && m_visibleResultCount > 0);
    m_filterEdit->setEnabled(total > 0);
    m_serverFilter->setEnabled(m_serverFilter->count() > 1);
    QString status;
    if (m_isSearching && total == 0) {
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
    if (m_isSearching && total > 0) status += QStringLiteral(" · ") + tr("Searching...");
    m_statusLabel->setFullText(status);
    updatePanes();
}

void PlayerDanmakuIdentifyDialog::updatePanes()
{
    const bool compact = surfaceWidget()->width() < 660;
    m_searchRows->setDirection(surfaceWidget()->width() < 780 ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    const bool available = selectedCandidate().isValid();
    if (!compact || !available) {
        const QSignalBlocker blocker(m_detailsButton);
        m_detailsButton->setChecked(false);
    }
    const bool showDetailsOnly = compact && m_detailsButton->isChecked();
    m_detailsButton->setVisible(compact && available);
    m_detailsButton->setText(showDetailsOnly ? tr("Back to results") : tr("Details"));
    m_resultListContainer->setVisible(!showDetailsOnly);
    m_detailPanel->setVisible(available && (!compact || showDetailsOnly));
}
