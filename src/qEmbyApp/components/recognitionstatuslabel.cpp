#include "recognitionstatuslabel.h"

#include <QPainter>

namespace {
constexpr int spectrumSlot = 30;
}

RecognitionStatusLabel::RecognitionStatusLabel(QWidget *parent) : QLabel(parent)
{
    setContentsMargins(0, 6, 0, 0);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    setTextFormat(Qt::PlainText);
    m_transition.setDuration(140);
    m_transition.setStartValue(0.0);
    m_transition.setEndValue(1.0);
    m_transition.setEasingCurve(QEasingCurve::OutQuad);
    connect(&m_transition, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        const qreal t = value.toReal();
        for (size_t i = 0; i < m_levels.size(); ++i)
            m_levels[i] = m_from[i] + t * (m_target[i] - m_from[i]);
        update();
    });
}

QSize RecognitionStatusLabel::sizeHint() const
{
    return {fontMetrics().horizontalAdvance(text()) + spectrumSlot, minimumSizeHint().height()};
}

QSize RecognitionStatusLabel::minimumSizeHint() const
{
    return {0, qMax(10, fontMetrics().height()) + contentsMargins().top() + contentsMargins().bottom()};
}

void RecognitionStatusLabel::setSpectrum(const QString &frame)
{
    m_transition.stop();
    m_hasSpectrum = frame.size() == qsizetype(m_levels.size());
    if (!m_hasSpectrum) {
        m_levels.fill(0);
        update();
        return;
    }
    m_from = m_levels;
    for (size_t i = 0; i < m_levels.size(); ++i)
        m_target[i] = qBound(0, int(frame.at(i).unicode()) - 0x2581, 7) / 7.0;
    if (isVisible()) m_transition.start();
    else m_levels = m_target;
    update();
}

void RecognitionStatusLabel::paintEvent(QPaintEvent *)
{
    const QRect area = contentsRect();
    const auto metrics = fontMetrics();
    
    const int left = area.x() + qMax(0, area.width() / 2 - 8 * metrics.height());
    const int textLeft = left + spectrumSlot;
    const QRect textArea(textLeft, area.y(), qMax(0, area.right() - textLeft + 1), area.height());
    const auto label = metrics.elidedText(text(), Qt::ElideRight, textArea.width());
    QPainter painter(this);
    const auto foreground = palette().color(foregroundRole());
    if (m_hasSpectrum) {
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(Qt::NoPen);
        const qreal center = area.y() + area.height() * 0.5;
        for (size_t i = 0; i < m_levels.size(); ++i) {
            const qreal level = m_levels[i];
            
            const qreal edge = qAbs(static_cast<qreal>(i) - 3.5) / 3.5;
            const qreal height = 1.5 + (9.0 - 3.5 * edge) * level;
            QColor tint = foreground;
            tint.setAlphaF(0.38 + 0.52 * level);
            painter.setBrush(tint);
            painter.drawRoundedRect(QRectF(left + 3.0 * i, center - height / 2, 1.5, height), 0.75, 0.75);
        }
    }
    painter.setPen(foreground);
    painter.drawText(textArea, Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, label);
}
