#include "searchscopelineedit.h"

#include "flowlayout.h"
#include "searchhistorychip.h"
#include "../managers/thememanager.h"
#include <config/config_keys.h>
#include <config/configstore.h>
#include <QAction>
#include <QEasingCurve>
#include <QFrame>
#include <QGraphicsOpacityEffect>
#include <QHideEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QScreen>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QVariantAnimation>
#include <QVBoxLayout>
#include <utility>

namespace {
constexpr int kPopupMinWidth = 240;
constexpr int kPopupInset = 8;
constexpr int kPopupGap = 3;
constexpr int kMaxLibraryScrollHeight = 218;
}

SearchScopeLineEdit::SearchScopeLineEdit(QWidget* parent)
    : QLineEdit(parent),
      m_scopePopup(new QFrame(this, Qt::Popup | Qt::FramelessWindowHint |
                                     Qt::NoDropShadowWindowHint)),
      m_popupLayout(new QVBoxLayout(m_scopePopup)),
      m_popupAnimation(new QVariantAnimation(this)),
      m_scopeAction(new QAction(this))
{
    m_scopePopup->setObjectName("SearchScopePopup");
    m_scopePopup->setAttribute(Qt::WA_TranslucentBackground);
    m_scopePopup->installEventFilter(this);
    m_popupLayout->setContentsMargins(0, 0, 0, 0);
    connect(m_popupAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        applyPopupProgress(value.toReal());
    });
    connect(m_popupAnimation, &QVariantAnimation::finished, this, [this]() {
        if (m_popupClosing)
            m_scopePopup->hide();
        else if (m_popupOpacity)
            m_popupOpacity->setEnabled(false);
    });

    addAction(m_scopeAction, QLineEdit::TrailingPosition);
    connect(m_scopeAction, &QAction::triggered, this, &SearchScopeLineEdit::openScopeMenu);
    auto* shortcut = new QShortcut(QKeySequence(Qt::ALT | Qt::Key_Down), this);
    shortcut->setContext(Qt::WidgetShortcut);
    connect(shortcut, &QShortcut::activated, this, &SearchScopeLineEdit::openScopeMenu);
    auto* dismiss = new QShortcut(QKeySequence(Qt::Key_Escape), m_scopePopup);
    dismiss->setContext(Qt::WidgetWithChildrenShortcut);
    connect(dismiss, &QShortcut::activated, this, [this]() { dismissScopeMenu(); });
    connect(ThemeManager::instance(), &ThemeManager::themeChanged,
            this, &SearchScopeLineEdit::updateScopeAction);
    updateScopeAction();
}

void SearchScopeLineEdit::setSearchScope(const QList<QPair<QString, QString>>& libraries,
                                         const QString& currentLibraryId,
                                         const QStringList& selectedLibraryIds)
{
    if (isScopeMenuVisible() && (m_libraries != libraries || m_currentLibraryId != currentLibraryId))
        dismissScopeMenu(true);

    m_libraries = libraries;
    m_currentLibraryId = currentLibraryId;
    m_selectedLibraryIds = selectedLibraryIds;
    updateScopeAction();
    if (isScopeMenuVisible())
        syncPopupSelection();
}

bool SearchScopeLineEdit::isScopeMenuVisible() const
{
    return m_scopePopup->isVisible();
}

void SearchScopeLineEdit::hideEvent(QHideEvent* event)
{
    dismissScopeMenu(true);
    QLineEdit::hideEvent(event);
}

bool SearchScopeLineEdit::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_scopePopup) {
        if (event->type() == QEvent::Hide) {
            m_popupAnimation->stop();
            m_popupClosing = false;
        } else if (event->type() == QEvent::MouseButtonPress ||
                   event->type() == QEvent::MouseButtonDblClick) {
            const auto* mouse = static_cast<QMouseEvent*>(event);
            if (!m_scopePopup->rect().contains(m_scopePopup->mapFromGlobal(mouse->globalPosition().toPoint()))) {
                dismissScopeMenu();
                return true;
            }
        }
    }
    return QLineEdit::eventFilter(watched, event);
}

void SearchScopeLineEdit::dismissScopeMenu(bool immediate)
{
    if (!isScopeMenuVisible())
        return;
    if (immediate || ConfigStore::instance()->get<bool>(ConfigKeys::UiAnimations, false)) {
        m_scopePopup->hide();
    } else if (!m_popupClosing) {
        m_popupCard->setAttribute(Qt::WA_TransparentForMouseEvents);
        animatePopup(false);
    }
}

void SearchScopeLineEdit::animatePopup(bool opening)
{
    m_popupAnimation->stop();
    m_popupClosing = !opening;
    m_popupOpacity->setEnabled(true);
    m_popupAnimation->setDuration(opening ? 180 : 140);
    m_popupAnimation->setEasingCurve(opening ? QEasingCurve::OutCubic : QEasingCurve::InCubic);
    m_popupAnimation->setStartValue(m_popupProgress);
    m_popupAnimation->setEndValue(opening ? 1.0 : 0.0);
    m_popupAnimation->start();
}

void SearchScopeLineEdit::applyPopupProgress(qreal progress)
{
    m_popupProgress = progress;
    m_popupOpacity->setOpacity(progress);
    m_scopePopup->move(m_popupAnchor + QPoint(0, qRound((1.0 - progress) * m_popupSlide)));
}

void SearchScopeLineEdit::openScopeMenu()
{
    if (isScopeMenuVisible()) {
        dismissScopeMenu();
        return;
    }
    Q_EMIT scopeMenuOpening();
    m_libraryButtons.clear();
    delete m_popupCard;

    const QRect screenRect = screen()->availableGeometry();
    const int popupWidth = qMin(qMax(kPopupMinWidth, width() + 12), screenRect.width());
    const int cardContentWidth = popupWidth - 2;

    m_popupCard = new QFrame(m_scopePopup);
    m_popupCard->setObjectName("SearchScopePopupCard");
    m_popupCard->setAttribute(Qt::WA_StyledBackground);
    m_popupOpacity = new QGraphicsOpacityEffect(m_popupCard);
    m_popupCard->setGraphicsEffect(m_popupOpacity);
    m_popupLayout->addWidget(m_popupCard);
    auto* cardLayout = new QVBoxLayout(m_popupCard);
    cardLayout->setContentsMargins(0, kPopupInset, 0, kPopupInset);
    cardLayout->setSpacing(6);

    auto* shortcuts = new QWidget(m_popupCard);
    auto* shortcutLayout = new FlowLayout(shortcuts, 0, 2, 2);
    shortcutLayout->setContentsMargins(kPopupInset, 0, kPopupInset, 0);
    cardLayout->addWidget(shortcuts);

    const auto makeChip = [](const QString& label, QWidget* parent, bool checkable = true) {
        auto* button = new SearchHistoryChip(parent, SearchHistoryChip::Mode::Choice);
        button->setCheckable(checkable);
        button->setTerm(label);
        button->setAccessibleName(label);
        return button;
    };

    m_allButton = makeChip(tr("All Libraries"), shortcuts);
    shortcutLayout->addWidget(m_allButton);
    connect(m_allButton, &SearchHistoryChip::clicked, this, [this]() {
        dismissScopeMenu();
        Q_EMIT scopeSelectionRequested({});
    });

    m_currentButton = nullptr;
    for (const auto& [id, name] : std::as_const(m_libraries)) {
        if (id != m_currentLibraryId)
            continue;
        m_currentButton = makeChip(tr("Current Library (%1)").arg(name), shortcuts);
        shortcutLayout->addWidget(m_currentButton);
        connect(m_currentButton, &SearchHistoryChip::clicked, this, [this, id]() {
            dismissScopeMenu();
            Q_EMIT scopeSelectionRequested({id});
        });
        break;
    }
    shortcuts->setFixedHeight(shortcutLayout->heightForWidth(cardContentWidth));

    if (!m_libraries.isEmpty()) {
        auto* heading = new QLabel(tr("Select Libraries"), m_popupCard);
        heading->setObjectName("SearchScopeHeading");
        heading->setContentsMargins(kPopupInset, 0, kPopupInset, 0);
        cardLayout->addWidget(heading);

        auto* area = new QScrollArea(m_popupCard);
        area->setObjectName("SearchScopeScrollArea");
        area->viewport()->setObjectName("SearchScopeScrollViewport");
        area->setFrameShape(QFrame::NoFrame);
        area->setWidgetResizable(false);
        area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        area->setFixedWidth(cardContentWidth);
        area->verticalScrollBar()->setSingleStep(24);
        cardLayout->addWidget(area);

        auto* panel = new QWidget();
        panel->setObjectName("SearchScopeChipHost");
        auto* chips = new FlowLayout(panel, kPopupInset, 2, 2);
        chips->setContentsMargins(kPopupInset, 0, kPopupInset, 0);
        for (const auto& [id, name] : std::as_const(m_libraries)) {
            auto* button = makeChip(name, panel);
            chips->addWidget(button);
            m_libraryButtons.append({id, button});
            connect(button, &SearchHistoryChip::clicked, this, [this, id](bool checked) {
                QStringList ids = m_selectedLibraryIds;
                if (checked)
                    ids.append(id);
                else
                    ids.removeAll(id);
                Q_EMIT scopeSelectionRequested(ids);
            });
        }

        const int unscrolledHeight = chips->heightForWidth(cardContentWidth);
        const bool needsScroll = unscrolledHeight > kMaxLibraryScrollHeight;
        area->setVerticalScrollBarPolicy(needsScroll ? Qt::ScrollBarAlwaysOn : Qt::ScrollBarAlwaysOff);
        const int scrollBarWidth = needsScroll ? area->verticalScrollBar()->sizeHint().width() : 0;
        const int panelWidth = cardContentWidth - scrollBarWidth;
        panel->setFixedSize(panelWidth, chips->heightForWidth(panelWidth));
        area->setWidget(panel);
        area->setFixedHeight(qMin(panel->height(), kMaxLibraryScrollHeight));

        auto* done = makeChip(tr("Done"), m_popupCard, false);
        auto* footer = new QHBoxLayout();
        footer->setContentsMargins(kPopupInset, 0, kPopupInset, 0);
        footer->addStretch();
        footer->addWidget(done);
        cardLayout->addLayout(footer);
        connect(done, &SearchHistoryChip::clicked, this, [this]() { dismissScopeMenu(); });
    }

    syncPopupSelection();
    m_scopePopup->setFixedWidth(popupWidth);
    m_scopePopup->adjustSize();
    const auto anchor = mapToGlobal(QPoint(width() / 2, height()));
    const int x = qBound(screenRect.left(), anchor.x() - popupWidth / 2,
                         screenRect.right() - popupWidth + 1);
    const int below = anchor.y() + kPopupGap;
    const int above = anchor.y() - height() - m_scopePopup->height() - kPopupGap;
    const bool opensBelow = below + m_scopePopup->height() <= screenRect.bottom() + 1;
    const int y = opensBelow ? below : qMax(screenRect.top(), above);
    m_popupAnchor = QPoint(x, y);
    m_popupSlide = opensBelow ? qMin(8, screenRect.bottom() + 1 - y - m_scopePopup->height())
                             : -qMin(8, y - screenRect.top());
    const bool reduceAnimations = ConfigStore::instance()->get<bool>(ConfigKeys::UiAnimations, false);
    applyPopupProgress(reduceAnimations ? 1.0 : 0.0);
    m_popupOpacity->setEnabled(!reduceAnimations);
    m_scopePopup->show();
    m_allButton->setFocus(Qt::PopupFocusReason);
    if (!reduceAnimations)
        animatePopup(true);
}

void SearchScopeLineEdit::syncPopupSelection()
{
    m_allButton->setChecked(m_selectedLibraryIds.isEmpty());
    if (m_currentButton) {
        m_currentButton->setChecked(m_selectedLibraryIds.size() == 1 &&
                                    m_selectedLibraryIds.contains(m_currentLibraryId));
    }
    for (const auto& [id, button] : std::as_const(m_libraryButtons))
        button->setChecked(m_selectedLibraryIds.contains(id));
}

void SearchScopeLineEdit::updateScopeAction()
{
    QStringList names;
    for (const auto& [id, name] : std::as_const(m_libraries)) {
        if (m_selectedLibraryIds.contains(id))
            names.append(name);
    }
    const QString scope = names.isEmpty() ? tr("All Libraries") : names.join(QStringLiteral(", "));
    const QString description = tr("Search scope: %1").arg(scope);
    m_scopeAction->setText(description);
    m_scopeAction->setToolTip(description);

    QString iconPath = QStringLiteral(":/svg/light/library.svg");
    if (names.size() == 1) {
        iconPath = QStringLiteral(":/svg/light/folder.svg");
    } else if (names.size() > 1) {
        iconPath = QStringLiteral(":/svg/light/folder-stack.svg");
    }
    m_scopeAction->setIcon(ThemeManager::getAdaptiveIcon(iconPath));
}
