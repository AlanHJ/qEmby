#include "mediafindbar.h"

#include "mediagridwidget.h"
#include "../managers/thememanager.h"
#include "../utils/imageutils.h"
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>
#include <QShortcut>
#include <QTimer>
#include <QToolButton>
#include <QTransform>

MediaFindBar::MediaFindBar(QWidget* parent)
    : QFrame(parent), m_input(new QLineEdit(this)), m_status(new QLabel(this)),
      m_previous(new QToolButton(this)), m_next(new QToolButton(this)),
      m_queryTimer(new QTimer(this)), m_backdropTimer(new QTimer(this))
{
    setObjectName("MediaFindBar");
    setFixedHeight(36);
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(11, 5, 5, 5);
    layout->setSpacing(0);

    auto* searchIcon = new QLabel(this);
    searchIcon->setFixedSize(14, 14);
    searchIcon->setAlignment(Qt::AlignCenter);
    layout->addWidget(searchIcon, 0, Qt::AlignVCenter);
    layout->addSpacing(7);

    m_input->setObjectName("MediaFindInput");
    m_input->setPlaceholderText(tr("Find on this page…"));
    m_input->setAccessibleName(tr("Find on this page…"));
    m_input->setMinimumWidth(64);
    layout->addWidget(m_input, 1, Qt::AlignVCenter);
    m_status->setObjectName("MediaFindStatus");
    m_status->setAlignment(Qt::AlignCenter);
    layout->addWidget(m_status, 0, Qt::AlignVCenter);
    layout->addSpacing(5);

    auto* close = new QToolButton(this);
    m_previous->setToolTip(tr("Previous match"));
    m_next->setToolTip(tr("Next match"));
    close->setToolTip(tr("Close find bar"));
    for (auto* button : {m_previous, m_next, close}) {
        button->setObjectName("MediaFindButton");
        button->setAccessibleName(button->toolTip());
        button->setCursor(Qt::PointingHandCursor);
        button->setToolButtonStyle(Qt::ToolButtonIconOnly);
        button->setIconSize(QSize(12, 12));
        button->setFixedSize(24, 24);
    }
    close->setIconSize(QSize(9, 9));
    layout->addWidget(m_previous, 0, Qt::AlignVCenter);
    layout->addWidget(m_next, 0, Qt::AlignVCenter);
    layout->addSpacing(3);
    auto* divider = new QFrame(this);
    divider->setObjectName("MediaFindDivider");
    divider->setFixedSize(1, 14);
    layout->addWidget(divider, 0, Qt::AlignVCenter);
    layout->addSpacing(3);
    layout->addWidget(close, 0, Qt::AlignVCenter);

    const auto updateIcons = [this, searchIcon, close]() {
        searchIcon->setPixmap(ThemeManager::getAdaptiveIcon(QStringLiteral(":/svg/light/search.svg"))
                              .pixmap(QSize(14, 14), searchIcon->devicePixelRatioF()));
        const auto chevron = ThemeManager::getAdaptiveIcon(QStringLiteral(":/svg/light/chevron-down.svg"));
        const auto up = chevron.pixmap(QSize(32, 32)).transformed(QTransform::fromScale(1, -1));
        m_previous->setIcon(QIcon(up));
        m_next->setIcon(chevron);
        close->setIcon(ThemeManager::getAdaptiveIcon(QStringLiteral(":/svg/light/close.svg")));
        scheduleBackdrop();
    };
    connect(ThemeManager::instance(), &ThemeManager::themeChanged, this, updateIcons);
    updateIcons();

    m_backdropTimer->setSingleShot(true);
    m_backdropTimer->setInterval(32);
    connect(m_backdropTimer, &QTimer::timeout, this, &MediaFindBar::refreshBackdrop);

    m_queryTimer->setSingleShot(true);
    m_queryTimer->setInterval(120);
    connect(m_input, &QLineEdit::textChanged, this, [this]() { m_queryTimer->start(); });
    connect(m_queryTimer, &QTimer::timeout, this, [this]() { Q_EMIT queryChanged(m_input->text()); });
    connect(m_previous, &QToolButton::clicked, this, [this]() { step(-1); });
    connect(m_next, &QToolButton::clicked, this, [this]() { step(1); });
    connect(m_input, &QLineEdit::returnPressed, this, [this]() { step(1); });
    connect(close, &QToolButton::clicked, this, &MediaFindBar::closeRequested);

    auto* previousShortcut = new QShortcut(QKeySequence(Qt::SHIFT | Qt::Key_Return), m_input);
    previousShortcut->setContext(Qt::WidgetShortcut);
    connect(previousShortcut, &QShortcut::activated, this, [this]() { step(-1); });
    auto* closeShortcut = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    closeShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(closeShortcut, &QShortcut::activated, this, &MediaFindBar::closeRequested);
    setMatchPosition(0, 0);
}

void MediaFindBar::setBackdropSource(MediaGridWidget* source)
{
    if (m_backdropSource == source)
        return;
    if (m_backdropSource)
        disconnect(m_backdropSource.data(), &MediaGridWidget::backdropChanged,
                   this, &MediaFindBar::scheduleBackdrop);
    m_backdropSource = source;
    if (source)
        connect(source, &MediaGridWidget::backdropChanged, this, &MediaFindBar::scheduleBackdrop);
    scheduleBackdrop();
}

void MediaFindBar::scheduleBackdrop()
{
    if (isVisible() && !m_backdropTimer->isActive())
        m_backdropTimer->start();
}

void MediaFindBar::refreshBackdrop()
{
    m_backdrop = {};
    if (isVisible() && m_backdropSource && m_backdropSource->isVisible()) {
        constexpr int padding = 14;
        const QPoint origin = m_backdropSource->mapFromGlobal(mapToGlobal(QPoint()));
        const QRect region = QRect(origin, size()).adjusted(-padding, -padding, padding, padding)
                                 .intersected(m_backdropSource->rect());
        if (!region.isEmpty()) {
            auto sample = m_backdropSource->grab(region);
            if (!sample.isNull()) {
                
                sample = sample.scaled((region.size() / 2).expandedTo(QSize(1, 1)),
                                       Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
                sample.setDevicePixelRatio(0.5);
                m_backdrop = ImageUtils::blurredPixmap(sample, 12);
                m_backdropRect = region.translated(-origin);
            }
        }
    }
    update();
}

void MediaFindBar::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    const QRectF bounds = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    QPainterPath capsule;
    capsule.addRoundedRect(bounds, bounds.height() / 2, bounds.height() / 2);
    painter.save();
    painter.setClipPath(capsule);
    if (!m_backdrop.isNull())
        painter.drawPixmap(m_backdropRect, m_backdrop);
    painter.fillPath(capsule, m_glassTint.isValid() ? m_glassTint : palette().window().color());
    painter.restore();
    if (m_glassBorder.isValid())
        painter.strokePath(capsule, QPen(m_glassBorder));
}

void MediaFindBar::moveEvent(QMoveEvent* event)
{
    QFrame::moveEvent(event);
    scheduleBackdrop();
}

void MediaFindBar::resizeEvent(QResizeEvent* event)
{
    QFrame::resizeEvent(event);
    scheduleBackdrop();
}

void MediaFindBar::showEvent(QShowEvent* event)
{
    QFrame::showEvent(event);
    scheduleBackdrop();
}

void MediaFindBar::hideEvent(QHideEvent* event)
{
    m_backdropTimer->stop();
    m_backdrop = {};
    QFrame::hideEvent(event);
}

void MediaFindBar::focusQuery()
{
    m_input->setFocus(Qt::ShortcutFocusReason);
    m_input->selectAll();
}

void MediaFindBar::clearQuery()
{
    m_input->clear();
    m_queryTimer->stop();
    Q_EMIT queryChanged(QString());
    setMatchPosition(0, 0);
}

void MediaFindBar::setMatchPosition(int position, int total)
{
    if (total > 0)
        m_status->setText(tr("%1 of %2").arg(position).arg(total));
    else
        m_status->setText(m_input->text().trimmed().isEmpty() ? QString() : tr("No matches"));
    m_status->setVisible(!m_status->text().isEmpty());
    m_previous->setEnabled(total > 0);
    m_next->setEnabled(total > 0);
}

void MediaFindBar::step(int direction)
{
    if (m_queryTimer->isActive()) {
        m_queryTimer->stop();
        Q_EMIT queryChanged(m_input->text());
        if (direction > 0)
            return;
    }
    Q_EMIT stepRequested(direction);
}
