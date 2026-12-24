#include "playereffecttextbutton.h"

#include <QFontMetricsF>
#include <QLinearGradient>
#include <QPainter>
#include <QVariant>

PlayerEffectTextButton::PlayerEffectTextButton(const QString &label, QWidget *parent)
    : QPushButton(label, parent)
{
    setProperty("class", "player-hud-btn");
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    setFixedHeight(32);
    setCursor(Qt::PointingHandCursor);
}

QRectF PlayerEffectTextButton::letteringRect() const
{
    QRectF ink = QFontMetricsF(font()).tightBoundingRect(text());
    ink.moveCenter(QRectF(rect()).center());
    return ink;
}

void PlayerEffectTextButton::setLightProgress(qreal progress)
{
    progress = qBound(qreal(0), progress, qreal(1));
    if (m_lightProgress == progress) return;
    m_lightProgress = progress;
    update();
}

void PlayerEffectTextButton::setUnavailableReason(const QString &reason)
{
    m_unavailableReason = reason;
    setAccessibleDescription(reason);
    setToolTip(reason.isEmpty() ? text() : reason);
    update();
}

void PlayerEffectTextButton::nextCheckState()
{
    
    if (m_unavailableReason.isEmpty()) QPushButton::nextCheckState();
}

void PlayerEffectTextButton::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::TextAntialiasing);

    const QRectF ink = QFontMetricsF(font()).tightBoundingRect(text());
    const QPointF baseline = QRectF(rect()).center() - ink.center();
    const bool available = m_unavailableReason.isEmpty();
    const qreal light = available ? m_lightProgress : 0;
    const QColor idle = available ? palette().buttonText().color() : m_unavailableColor;
    const QColor lit = m_highlightColor.isValid() ? m_highlightColor : palette().highlight().color();
    const auto sweep = [light, baseline, ink](QColor off, QColor on) -> QBrush {
        if (light <= 0 || light >= 1) return QBrush(light >= 1 ? on : off);
        constexpr qreal feather = 4;
        const qreal left = baseline.x() + ink.left() - feather + (ink.width() + feather) * light;
        QLinearGradient edge(left, 0, left + feather, 0);
        edge.setColorAt(0, on);
        edge.setColorAt(1, off);
        return QBrush(edge);
    };

    
    const QPointF offset(0, 1.0 / devicePixelRatioF());
    const QRectF face = ink.translated(baseline);
    const auto drawLip = [&](QColor color, QPointF shift, qreal from, qreal to) {
        QLinearGradient shade(0, from, 0, to);
        shade.setColorAt(0, color);
        color.setAlpha(0);
        shade.setColorAt(1, color);
        painter.setPen(QPen(QBrush(shade), 1));
        painter.drawText(baseline + shift, text());
    };
    drawLip(m_engravingShadow, -offset, face.top(), face.bottom());
    drawLip(m_engravingHighlight, offset, face.bottom(), face.top());
    painter.setPen(QPen(sweep(idle, lit), 1));
    painter.drawText(baseline, text());
}
