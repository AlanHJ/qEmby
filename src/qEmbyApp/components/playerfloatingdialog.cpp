#include "playerfloatingdialog.h"

#include "elidedlabel.h"
#include "../utils/imageutils.h"

#include <QColor>
#include <QEvent>
#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QVBoxLayout>
#include <QWindow>

namespace
{
constexpr int kShadowMargin = 14;
constexpr int kSurfaceRadius = 16;
}

PlayerFloatingDialog::PlayerFloatingDialog(QWidget *parent)
    : QDialog(parent, Qt::Dialog | Qt::FramelessWindowHint)
{
    setWindowFlag(Qt::WindowContextHelpButtonHint, false);
    setAttribute(Qt::WA_TranslucentBackground, true);
    setProperty("playerDialogSurface", true);
    setContentsMargins(kShadowMargin, kShadowMargin, kShadowMargin, kShadowMargin);

    auto *outerLayout = new QVBoxLayout(this);
    outerLayout->setContentsMargins(0, 0, 0, 0);
    outerLayout->setSpacing(0);

    m_surface = new QWidget(this);
    m_surface->setObjectName(QStringLiteral("playerFloatingSurface"));
    m_surface->setAttribute(Qt::WA_StyledBackground, true);
    m_surface->installEventFilter(this);

    auto *shadow = new QGraphicsDropShadowEffect(m_surface);
    shadow->setBlurRadius(26);
    shadow->setOffset(0, 6);
    shadow->setColor(QColor(0, 0, 0, 125));
    m_surface->setGraphicsEffect(shadow);

    auto *surfaceLayout = new QVBoxLayout(m_surface);
    surfaceLayout->setContentsMargins(0, 0, 0, 0);
    surfaceLayout->setSpacing(0);

    m_titleBarWidget = new QWidget(m_surface);
    m_titleBarWidget->setObjectName(QStringLiteral("dialog-titlebar"));
    m_titleBarWidget->installEventFilter(this);

    auto *titleBarLayout = new QHBoxLayout(m_titleBarWidget);
    titleBarLayout->setContentsMargins(20, 7, 12, 7);
    titleBarLayout->setSpacing(0);

    m_titleLabel = new QLabel(m_titleBarWidget);
    m_titleLabel->setObjectName(QStringLiteral("dialog-title"));
    m_titleLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    titleBarLayout->addWidget(m_titleLabel);

    m_titleHint = new ElidedLabel(m_titleBarWidget);
    m_titleHint->setObjectName(QStringLiteral("playerDialogTitleHint"));
    m_titleHint->setTextFormat(Qt::PlainText);
    m_titleHint->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    m_titleHint->hide();
    titleBarLayout->addWidget(m_titleHint, 1);

    titleBarLayout->addStretch();

    auto *closeButton = new QPushButton(m_titleBarWidget);
    closeButton->setObjectName(QStringLiteral("dialog-close-btn"));
    closeButton->setCursor(Qt::PointingHandCursor);
    closeButton->setAccessibleName(tr("Close"));
    closeButton->setToolTip(tr("Close"));
    closeButton->setFixedSize(28, 28);
    closeButton->setIconSize(QSize(12, 12));
    closeButton->setIcon(QIcon(QStringLiteral(":/svg/dark/close.svg")));
    connect(closeButton, &QPushButton::clicked, this, &QDialog::reject);
    titleBarLayout->addWidget(closeButton);

    surfaceLayout->addWidget(m_titleBarWidget);

    m_contentLayout = new QVBoxLayout();
    m_contentLayout->setContentsMargins(20, 12, 20, 14);
    surfaceLayout->addLayout(m_contentLayout, 1);

    outerLayout->addWidget(m_surface);
}

void PlayerFloatingDialog::setTitle(const QString &title)
{
    setWindowTitle(title);
    if (m_titleLabel)
    {
        m_titleLabel->setText(title);
    }
}

void PlayerFloatingDialog::showAutoSaveHint()
{
    if (!m_titleHint)
    {
        return;
    }

    m_titleHint->setFullText(tr("Changes are saved automatically."));
    m_titleHint->show();
}

bool PlayerFloatingDialog::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_surface && event && event->type() == QEvent::Paint)
    {
        paintSurface();
        return false;
    }

    if (watched == m_titleBarWidget && event)
    {
        switch (event->type())
        {
        case QEvent::MouseButtonPress:
        {
            auto *me = static_cast<QMouseEvent *>(event);
            if (me->button() == Qt::LeftButton)
            {
                if (windowHandle() && windowHandle()->startSystemMove())
                {
                    me->accept();
                    return true;
                }
                m_isDragging = true;
                m_dragOffset = me->globalPosition().toPoint() - frameGeometry().topLeft();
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
                if (me->buttons() & Qt::LeftButton)
                {
                    move(me->globalPosition().toPoint() - m_dragOffset);
                    me->accept();
                    return true;
                }
                m_isDragging = false;
            }
            break;
        }
        case QEvent::MouseButtonRelease:
        {
            if (m_isDragging)
            {
                m_isDragging = false;
                event->accept();
                return true;
            }
            break;
        }
        default:
            break;
        }
    }

    return QDialog::eventFilter(watched, event);
}

void PlayerFloatingDialog::paintSurface()
{
    if (!m_surface)
    {
        return;
    }

    QColor tint;
    QColor border;
    if (const QWidget *host = parentWidget())
    {
        tint = host->property("glassTint").value<QColor>();
        border = host->property("glassBorder").value<QColor>();
    }
    if (!tint.isValid())
    {
        tint = QColor(15, 23, 42, 220);
    }
    else
    {
        tint.setAlphaF(0.86);
    }
    if (!border.isValid())
    {
        border = QColor(186, 207, 234, 77);
    }

    QPainter painter(m_surface);
    ImageUtils::drawGlassPanel(painter, m_surface->rect(), kSurfaceRadius,
                               tint, border, {}, {});
}
