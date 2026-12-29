#include "modernscrollpanel.h"

#include "elidedlabel.h"
#include "modernmenuscrollbar.h"
#include "modernswitch.h"

#include <QGraphicsDropShadowEffect>
#include <QIcon>
#include <QKeyEvent>
#include <QPushButton>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QTimer>
#include <QVBoxLayout>
#include <QWheelEvent>
#include <QtGlobal>

namespace {

constexpr int kMenuPadding = 7;
constexpr int kScrollableMenuRightPadding = 1;
constexpr int kMenuAnchorGap = 8;
constexpr double kMenuMaxHeightRatio = 0.45;
constexpr int kMinAdaptiveMaxHeight = 240;
constexpr int kMaxAdaptiveMaxHeight = 480;

}

ModernScrollPanel::ModernScrollPanel(const QString &title, QWidget *parent)
    : QFrame(parent)
{
    setObjectName("playerMenuSurface");
    setAttribute(Qt::WA_StyledBackground);
    setAttribute(Qt::WA_NoMousePropagation);
    setAccessibleName(title);
    auto *shadow = new QGraphicsDropShadowEffect(this);
    shadow->setBlurRadius(18);
    shadow->setOffset(0, 4);
    shadow->setColor(QColor(0, 0, 0, 110));
    setGraphicsEffect(shadow);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(kMenuPadding, kMenuPadding, kMenuPadding, kMenuPadding);
    layout->setSpacing(4);
    m_title = new QLabel(title, this);
    m_title->setObjectName("playerMenuTitle");
    layout->addWidget(m_title);

    m_scrollArea = new QScrollArea(this);
    m_scrollArea->setObjectName("modernMenuScrollArea");
    m_scrollArea->installEventFilter(this);
    m_scrollArea->setFrameShape(QFrame::NoFrame);
    m_scrollArea->setWidgetResizable(true);
    m_scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *bar = new ModernMenuScrollBar(Qt::Vertical, m_scrollArea);
    bar->setObjectName("modernMenuScrollBar");
    m_scrollArea->setVerticalScrollBar(bar);
    m_container = new QWidget;
    m_container->setObjectName("modernMenuContainer");
    m_rows = new QVBoxLayout(m_container);
    m_rows->setContentsMargins(0, 0, 0, 0);
    m_rows->setSpacing(2);
    m_rows->setAlignment(Qt::AlignTop);
    m_scrollArea->setWidget(m_container);
    m_container->setAutoFillBackground(false);
    auto *viewport = m_scrollArea->viewport();
    viewport->setObjectName("modernMenuViewport");
    viewport->setAttribute(Qt::WA_StyledBackground);
    viewport->setAutoFillBackground(false);
    layout->addWidget(m_scrollArea, 1);
}

void ModernScrollPanel::addItem(const QString &text, const QVariant &data, bool selected)
{
    addRow({text, data, {}}, RowType::Choice, selected);
}

void ModernScrollPanel::addToggle(const QString &text, const QVariant &data, bool enabled,
                                  const Action &inlineAction)
{
    addRow({text, data, {}}, RowType::Toggle, enabled, inlineAction);
}

void ModernScrollPanel::addAction(const QString &text, const QVariant &data, const QString &icon,
                                  const QString &toolTip)
{
    addRow({text, data, icon, toolTip}, RowType::Action, false);
}

void ModernScrollPanel::setMaxWidth(int maxWidth)
{
    m_maxWidth = qMax(194, maxWidth);
}

void ModernScrollPanel::registerButton(QPushButton *button, const Action &action)
{
    button->setFocusPolicy(Qt::StrongFocus);
    button->setCursor(Qt::PointingHandCursor);
    button->setAccessibleName(action.text);
    button->setToolTip(action.toolTip.isEmpty() ? action.text : action.toolTip);
    button->installEventFilter(this);
    m_buttons.append(button);
    connect(button, &QPushButton::clicked, this, [this, text = action.text, data = action.data]() {
        emit dismissRequested();
        emit itemTriggered(data, text);
    });
}

void ModernScrollPanel::addRow(const Action &row, RowType type, bool selected, const Action &inlineAction)
{
    auto *button = new QPushButton(m_container);
    button->setObjectName("playerMenuRow");
    button->setProperty("currentChoice", type == RowType::Choice && selected);
    button->setCheckable(type != RowType::Action);
    button->setChecked(selected);
    registerButton(button, row);

    auto *layout = new QHBoxLayout(button);
    layout->setContentsMargins(11, 0, 11, 0);
    layout->setSpacing(12);
    auto *label = new ElidedLabel(button);
    label->setObjectName("playerMenuText");
    label->setTextFormat(Qt::PlainText);
    label->setAttribute(Qt::WA_TransparentForMouseEvents);
    label->setFullText(row.text);
    label->ensurePolished();
    layout->addWidget(label, 1);
    int indicatorWidth = type == RowType::Toggle ? 0 : 16;
    if (type == RowType::Toggle) {
        if (!inlineAction.icon.isEmpty()) {
            auto *actionButton = new QPushButton(button);
            actionButton->setObjectName("playerMenuInlineAction");
            actionButton->setIcon(QIcon(inlineAction.icon));
            actionButton->setIconSize(QSize(16, 16));
            actionButton->setFixedSize(26, 26);
            registerButton(actionButton, inlineAction);
            layout->setSpacing(8);
            layout->addWidget(actionButton);
            indicatorWidth = actionButton->width() + layout->spacing();
        }
        auto *toggle = new ModernSwitch(button);
        toggle->setObjectName("playerMenuToggle");
        toggle->setFixedSize(30, 17);
        toggle->setFocusPolicy(Qt::NoFocus);
        toggle->setAttribute(Qt::WA_TransparentForMouseEvents);
        const QSignalBlocker blocker(toggle);
        toggle->setChecked(selected);
        layout->addWidget(toggle);
        indicatorWidth += toggle->width();
    } else if (type == RowType::Action || selected) {
        auto *mark = new QLabel(button);
        mark->setAttribute(Qt::WA_TransparentForMouseEvents);
        const QIcon glyph(type == RowType::Action ? row.icon : QStringLiteral(":/svg/dark/check.svg"));
        mark->setPixmap(glyph.pixmap(QSize(16, 16), devicePixelRatioF()));
        layout->addWidget(mark);
    }

    const auto metrics = label->fontMetrics();
    button->setFixedHeight(qMax(34, metrics.height() + 12));
    m_rowWidth = qMax(m_rowWidth, 22 + metrics.horizontalAdvance(row.text) + layout->spacing() + indicatorWidth);
    m_rows->addWidget(button);
    if (type == RowType::Choice && selected && !m_selected) m_selected = button;
}

void ModernScrollPanel::addSeparator()
{
    auto *line = new QFrame(m_container);
    line->setObjectName("playerMenuDivider");
    line->setFixedHeight(1);
    m_rows->addSpacing(2);
    m_rows->addWidget(line);
    m_rows->addSpacing(2);
}

void ModernScrollPanel::placeAbove(QWidget *anchor, int topInset)
{
    QWidget *host = parentWidget();
    if (!host || !anchor) return;
    ensurePolished();
    const QPoint top = anchor->mapTo(host, QPoint(anchor->width() / 2, 0));
    const int safeTop = qMax(0, topInset) + kMenuAnchorGap;
    const int room = qMax(1, top.y() - kMenuAnchorGap - safeTop);
    const int preferredMaxHeight = qBound(
        kMinAdaptiveMaxHeight,
        qRound(host->height() * kMenuMaxHeightRatio),
        kMaxAdaptiveMaxHeight);
    const int maxHeight = qMin(room, preferredMaxHeight);
    const int frame = 2 * frameWidth();
    const int chrome = 2 * kMenuPadding + layout()->spacing() + m_title->sizeHint().height() + frame;
    const int rowsHeight = m_rows->sizeHint().height();
    const int wantedHeight = chrome + rowsHeight;
    const bool scroll = wantedHeight > maxHeight;
    const int rightPadding = scroll ? kScrollableMenuRightPadding : kMenuPadding;
    layout()->setContentsMargins(kMenuPadding, kMenuPadding, rightPadding, kMenuPadding);
    m_container->setMinimumHeight(rowsHeight);
    m_scrollArea->setVerticalScrollBarPolicy(scroll ? Qt::ScrollBarAlwaysOn : Qt::ScrollBarAlwaysOff);
    if (!scroll) m_scrollArea->verticalScrollBar()->setValue(0);
    const int scrollWidth = scroll ? m_scrollArea->verticalScrollBar()->sizeHint().width() : 0;
    const int wantedWidth = qMax(m_rowWidth + scrollWidth, m_title->sizeHint().width())
                            + kMenuPadding + rightPadding + frame;
    const int w = qMin(qBound(194, wantedWidth, m_maxWidth), qMax(1, host->width() - 2 * kMenuAnchorGap));
    const int h = qMin(wantedHeight, maxHeight);
    setFixedSize(w, h);
    move(qBound(kMenuAnchorGap, top.x() - w / 2, qMax(kMenuAnchorGap, host->width() - kMenuAnchorGap - w)),
         qMax(safeTop, top.y() - kMenuAnchorGap - h));
}

void ModernScrollPanel::showEvent(QShowEvent *event)
{
    QFrame::showEvent(event);
    if (m_buttons.isEmpty()) return;
    if (!m_selected) {
        m_scrollArea->setFocus(Qt::PopupFocusReason);
        return;
    }
    auto *item = m_selected;
    item->setFocus(Qt::PopupFocusReason);
    QTimer::singleShot(0, this, [this, item]() {
        if (!isVisible() || !item->hasFocus()) return;
        layout()->activate();
        m_rows->activate();
        const int center = item->mapTo(m_container, item->rect().center()).y();
        m_scrollArea->verticalScrollBar()->setValue(center - m_scrollArea->viewport()->height() / 2);
    });
}

bool ModernScrollPanel::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() != QEvent::KeyPress) return QFrame::eventFilter(watched, event);
    auto *key = static_cast<QKeyEvent *>(event);
    auto *button = qobject_cast<QPushButton *>(watched);
    const int count = static_cast<int>(m_buttons.size());
    const int index = m_buttons.indexOf(button);
    if (count == 0 || (!button && watched != m_scrollArea)) return false;
    int next = index;
    switch (key->key()) {
    case Qt::Key_Escape: emit dismissRequested(); return true;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (button) button->click();
        return true;
    case Qt::Key_Space: return !button;
    case Qt::Key_Up:
    case Qt::Key_Backtab: next = index <= 0 ? count - 1 : index - 1; break;
    case Qt::Key_Down:
    case Qt::Key_Tab: next = (index + 1) % count; break;
    case Qt::Key_Home: next = 0; break;
    case Qt::Key_End: next = count - 1; break;
    default: return false;
    }
    m_buttons.at(next)->setFocus(Qt::TabFocusReason);
    m_scrollArea->ensureWidgetVisible(m_buttons.at(next), 0, 4);
    return true;
}

void ModernScrollPanel::wheelEvent(QWheelEvent *event)
{
    event->accept();
}
