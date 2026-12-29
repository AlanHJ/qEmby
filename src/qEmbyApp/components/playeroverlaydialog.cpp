#include "playeroverlaydialog.h"
#include "elidedlabel.h"

#include <QEvent>
#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QMouseEvent>
#include <QPushButton>
#include <QScrollArea>
#include <QShortcut>
#include <QShowEvent>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

namespace
{

constexpr int kOverlayMargin = 28;
constexpr int kMinimumSurfaceWidth = 280;
constexpr int kMinimumSurfaceHeight = 180;

} 

PlayerOverlayDialog::PlayerOverlayDialog(QWidget *parent, bool scrollContent)
    : QWidget(parent)
{
    setAttribute(Qt::WA_StyledBackground);
    setAttribute(Qt::WA_DeleteOnClose, true);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);

    if (parent)
    {
        parent->installEventFilter(this);
    }

    
    m_surface = new QWidget(this);
    m_surface->setAttribute(Qt::WA_StyledBackground, true);
    m_surface->setProperty("playerDialogSurface", true);
    m_surface->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);

    auto *shadow = new QGraphicsDropShadowEffect(m_surface);
    shadow->setBlurRadius(42);
    shadow->setOffset(0, 18);
    shadow->setColor(QColor(0, 0, 0, 110));
    m_surface->setGraphicsEffect(shadow);

    auto *surfaceLayout = new QVBoxLayout(m_surface);
    surfaceLayout->setContentsMargins(0, 0, 0, 0);
    surfaceLayout->setSpacing(0);

    m_titleBarWidget = new QWidget(m_surface);
    m_titleBarWidget->setObjectName("dialog-titlebar");
    m_titleBarWidget->installEventFilter(this);

    m_titleBarLayout = new QHBoxLayout(m_titleBarWidget);
    m_titleBarLayout->setContentsMargins(20, 7, 12, 7);
    m_titleBarLayout->setSpacing(0);

    m_titleLabel = new QLabel(m_titleBarWidget);
    m_titleLabel->setObjectName("dialog-title");
    
    m_titleLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_titleBarLayout->addWidget(m_titleLabel);

    m_titleHint = new ElidedLabel(m_titleBarWidget);
    m_titleHint->setObjectName("playerDialogTitleHint");
    m_titleHint->setTextFormat(Qt::PlainText);
    m_titleHint->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_titleHint->hide();
    m_titleBarLayout->addWidget(m_titleHint, 1);

    m_titleBarLayout->addStretch();

    auto *closeButton = new QPushButton(m_titleBarWidget);
    closeButton->setObjectName("dialog-close-btn");
    closeButton->setCursor(Qt::PointingHandCursor);
    closeButton->setAccessibleName(tr("Close"));
    closeButton->setToolTip(tr("Close"));
    closeButton->setFixedSize(28, 28);
    closeButton->setIconSize(QSize(12, 12));

    closeButton->setIcon(QIcon(QStringLiteral(":/svg/dark/close.svg")));

    connect(closeButton, &QPushButton::clicked, this,
            &PlayerOverlayDialog::reject);
    m_titleBarLayout->addWidget(closeButton);

    surfaceLayout->addWidget(m_titleBarWidget);

    m_contentLayout = new QVBoxLayout();
    m_contentLayout->setContentsMargins(20, 10, 20, 20);
    if (scrollContent) {
        auto *scroll = new QScrollArea(m_surface);
        scroll->setObjectName("playerDialogScroll");
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setWidgetResizable(true);
        auto *body = new QWidget(scroll->viewport());
        body->setObjectName("playerDialogBody");
        body->setLayout(m_contentLayout);
        body->installEventFilter(this);
        scroll->setWidget(body);
        body->setAutoFillBackground(false);
        scroll->viewport()->setObjectName("playerDialogViewport");
        scroll->viewport()->setAutoFillBackground(false);
        surfaceLayout->addWidget(scroll, 1);
    } else {
        surfaceLayout->addLayout(m_contentLayout);
    }

    auto *escapeShortcut = new QShortcut(QKeySequence(Qt::Key_Escape), this);
    connect(escapeShortcut, &QShortcut::activated, this,
            &PlayerOverlayDialog::reject);
}

void PlayerOverlayDialog::setTitle(const QString &title)
{
    if (m_titleLabel)
    {
        m_titleLabel->setText(title);
    }
}

void PlayerOverlayDialog::addTitleBarWidget(QWidget *widget)
{
    if (!widget || !m_titleBarLayout)
    {
        return;
    }

    const int closeIndex = qMax(0, m_titleBarLayout->count() - 1);
    m_titleBarLayout->insertWidget(closeIndex, widget, 0, Qt::AlignVCenter);
    m_titleBarLayout->insertSpacing(closeIndex + 1, 10);
}

void PlayerOverlayDialog::showAutoSaveHint()
{
    m_titleHint->setFullText(tr("Changes are saved automatically."));
    m_titleHint->show();
}

void PlayerOverlayDialog::setCenteredTitleHint(const QString &text)
{
    if (!m_centeredTitleHint) {
        m_centeredTitleHint = true;
        m_titleBarLayout->removeWidget(m_titleHint);
        m_titleHint->setAlignment(Qt::AlignCenter);
        updateCenteredTitleHint();
    }
    m_titleHint->setFullText(text);
    m_titleHint->setVisible(!text.isEmpty());
}

void PlayerOverlayDialog::updateCenteredTitleHint()
{

    const int left = m_titleBarLayout->contentsMargins().left() + m_titleLabel->sizeHint().width();
    const int right = m_titleBarLayout->sizeHint().width() - left;
    const int inset = qMax(left, right) + 10;
    m_titleHint->setGeometry(inset, 0, qMax(0, m_titleBarWidget->width() - 2 * inset),
                             m_titleBarWidget->height());
}

QToolButton *PlayerOverlayDialog::createSettingResetButton(const QString &settingName, QWidget *parent)
{
    auto *button = new QToolButton(parent);
    button->setObjectName("playerSettingResetButton");
    button->setIcon(QIcon(QStringLiteral(":/svg/dark/danmaku-reset.svg")));
    button->setIconSize(QSize(15, 15));
    button->setFixedSize(24, 24);
    button->setCursor(Qt::PointingHandCursor);
    button->setFocusPolicy(Qt::StrongFocus);
    button->setToolTip(tr("Reset %1 to default").arg(settingName));
    button->setAccessibleName(button->toolTip());
    return button;
}

void PlayerOverlayDialog::setSurfaceObjectName(const QString &name)
{
    if (m_surface)
    {
        m_surface->setObjectName(name);
        m_surface->style()->unpolish(m_surface);
        m_surface->style()->polish(m_surface);
    }
}

void PlayerOverlayDialog::setSurfacePreferredSize(const QSize &size)
{
    m_surfacePreferredSize = size;
    updateSurfaceBounds();
}

void PlayerOverlayDialog::setSurfacePreferredWidth(int width)
{
    setSurfacePreferredSize(QSize(width, -1));
}

QWidget *PlayerOverlayDialog::surfaceWidget() const
{
    return m_surface;
}

void PlayerOverlayDialog::open()
{
    syncOverlayGeometry();
    show();
    raise();
    setFocus(Qt::OtherFocusReason);
}

void PlayerOverlayDialog::accept()
{
    if (m_resultEmitted)
    {
        return;
    }

    m_resultEmitted = true;
    emit accepted();
    emit finished(Accepted);
    close();
}

void PlayerOverlayDialog::reject()
{
    if (m_resultEmitted)
    {
        return;
    }

    m_resultEmitted = true;
    emit rejected();
    emit finished(Rejected);
    close();
}

void PlayerOverlayDialog::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    syncOverlayGeometry();
}

void PlayerOverlayDialog::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    updateSurfaceBounds();
}

void PlayerOverlayDialog::mousePressEvent(QMouseEvent *event)
{
    
    if (event && !isInsideSurface(event->position().toPoint()))
    {
        event->accept();
        return;
    }

    QWidget::mousePressEvent(event);
}

bool PlayerOverlayDialog::eventFilter(QObject *watched, QEvent *event)
{
    if (event && event->type() == QEvent::LayoutRequest && isVisible() && m_surfacePreferredSize.height() < 0 &&
        m_contentLayout && watched == m_contentLayout->parentWidget()) {
        updateSurfaceBounds();
    }

    
    if (watched == m_titleBarWidget && event)
    {
        switch (event->type())
        {
        case QEvent::Show:
        case QEvent::Resize:
        case QEvent::LayoutRequest:
            if (m_centeredTitleHint) updateCenteredTitleHint();
            break;
        case QEvent::MouseButtonPress:
        {
            auto *me = static_cast<QMouseEvent *>(event);
            if (me->button() == Qt::LeftButton)
            {
                m_isDragging = true;
                m_dragStartGlobalPos = me->globalPosition().toPoint();
                m_surfaceDragStartPos = m_surface->pos();
                me->accept();
                return true;
            }
            break;
        }
        case QEvent::MouseMove:
        {
            if (m_isDragging)
            {
                auto *me = static_cast<QMouseEvent *>(event);
                const QPoint delta =
                    me->globalPosition().toPoint() - m_dragStartGlobalPos;
                QPoint newPos = m_surfaceDragStartPos + delta;

                
                const int sw = m_surface->width();
                const int sh = m_surface->height();
                newPos.setX(qBound(kOverlayMargin, newPos.x(),
                                   qMax(kOverlayMargin,
                                        width() - sw - kOverlayMargin)));
                newPos.setY(qBound(kOverlayMargin, newPos.y(),
                                   qMax(kOverlayMargin,
                                        height() - sh - kOverlayMargin)));
                m_surface->move(newPos);

                
                const QPoint centered((width() - sw) / 2,
                                      (height() - sh) / 2);
                m_surfaceOffset = newPos - centered;
                me->accept();
                return true;
            }
            break;
        }
        case QEvent::MouseButtonRelease:
        {
            if (m_isDragging)
            {
                m_isDragging = false;
                auto *me = static_cast<QMouseEvent *>(event);
                me->accept();
                return true;
            }
            break;
        }
        default:
            break;
        }
    }

    
    if (watched == parentWidget() && event)
    {
        switch (event->type())
        {
        case QEvent::KeyPress:
        case QEvent::KeyRelease:
            
            
            
            
            if (isVisible())
            {
                event->accept();
                return true;
            }
            break;
        case QEvent::Resize:
        case QEvent::Move:
        case QEvent::Show:
        case QEvent::ZOrderChange:
            syncOverlayGeometry();
            break;
        case QEvent::Hide:
            hide();
            break;
        default:
            break;
        }
    }

    return QWidget::eventFilter(watched, event);
}

void PlayerOverlayDialog::syncOverlayGeometry()
{
    if (!parentWidget())
    {
        return;
    }

    setGeometry(parentWidget()->rect());
    updateSurfaceBounds();
    raise();
}

void PlayerOverlayDialog::updateSurfaceBounds()
{
    if (!m_surface)
    {
        return;
    }

    const int availableWidth = qMax(0, width() - (kOverlayMargin * 2));
    const int availableHeight = qMax(0, height() - (kOverlayMargin * 2));
    if (availableWidth <= 0 || availableHeight <= 0)
    {
        return;
    }

    QSize targetSize = m_surfacePreferredSize;
    if (targetSize.width() < 0) {
        targetSize.setWidth(m_surface->sizeHint().width());
    }
    if (targetSize.height() < 0) {
        m_surface->ensurePolished();
        const int titleHeight = qMax(m_titleBarWidget->sizeHint().height(), m_titleBarWidget->minimumHeight());
        const QMargins margins = m_surface->contentsMargins();
        const int contentWidth = qMax(0, qMin(targetSize.width(), availableWidth) - margins.left() - margins.right());
        const int contentHeight = m_contentLayout->hasHeightForWidth() && contentWidth > 0
            ? m_contentLayout->heightForWidth(contentWidth)
            : m_contentLayout->sizeHint().height();
        targetSize.setHeight(titleHeight + contentHeight + margins.top() + margins.bottom());
    }

    targetSize = targetSize.boundedTo(QSize(availableWidth, availableHeight));

    const QSize minimumVisibleSize(qMin(availableWidth, kMinimumSurfaceWidth),
                                   qMin(availableHeight, kMinimumSurfaceHeight));
    targetSize = targetSize.expandedTo(minimumVisibleSize);

    m_surface->setFixedSize(targetSize);

    
    const QPoint centered((width() - targetSize.width()) / 2,
                          (height() - targetSize.height()) / 2);
    QPoint finalPos = centered + m_surfaceOffset;

    
    finalPos.setX(qBound(kOverlayMargin, finalPos.x(),
                         qMax(kOverlayMargin,
                              width() - targetSize.width() - kOverlayMargin)));
    finalPos.setY(qBound(kOverlayMargin, finalPos.y(),
                         qMax(kOverlayMargin,
                              height() - targetSize.height() - kOverlayMargin)));
    m_surface->move(finalPos);
}

bool PlayerOverlayDialog::isInsideSurface(const QPoint &pos) const
{
    return m_surface && m_surface->geometry().contains(pos);
}
