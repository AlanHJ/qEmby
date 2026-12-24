#include "discreteslider.h"

#include <QApplication>
#include <QEasingCurve>
#include <QMouseEvent>
#include <QPainter>
#include <QPalette>
#include <QStyleOptionSlider>

DiscreteSlider::DiscreteSlider(const QStringList &labels, QWidget *parent)
    : QSlider(Qt::Horizontal, parent), m_labels(labels)
{
    setRange(0, qMax(0, int(m_labels.size()) - 1));
    setPageStep(1);
    setTracking(false);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    setAccessibleDescription(m_labels.value(value()));

    m_handleAnimation.setEasingCurve(QEasingCurve::OutCubic);
    connect(&m_handleAnimation, &QVariantAnimation::valueChanged, this, [this](const QVariant &position) {
        m_handlePosition = position.toReal();
        update();
    });
}

QSize DiscreteSlider::sizeHint() const
{
    const QFontMetrics metrics(font());
    int stopWidth = 44;
    for (const auto &label : m_labels)
        stopWidth = qMax(stopWidth, metrics.horizontalAdvance(label) + 12);

    return {stopWidth * int(m_labels.size()) + 6, minimumSizeHint().height()};
}

QSize DiscreteSlider::minimumSizeHint() const
{
    return {36 * int(m_labels.size()) + 6, qMax(32, fontMetrics().height() + 14)};
}

bool DiscreteSlider::event(QEvent *event)
{
    if (isSliderDown() && (event->type() == QEvent::Hide || event->type() == QEvent::UngrabMouse)) {
        setSliderPosition(value());
        setSliderDown(false);
        setHandlePosition(value(), false);
    }

    return QSlider::event(event);
}

void DiscreteSlider::paintEvent(QPaintEvent *)
{
    if (m_labels.isEmpty()) return;

    QStyleOptionSlider option;
    initStyleOption(&option);
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    if (!isEnabled()) painter.setOpacity(0.5);

    const auto track = m_trackColor.isValid() ? m_trackColor : palette().color(QPalette::Base);
    const auto border = m_borderColor.isValid() ? m_borderColor : palette().color(QPalette::Mid);
    const auto focus = m_focusColor.isValid() ? m_focusColor : palette().color(QPalette::Highlight);
    const auto handle = m_handleColor.isValid() ? m_handleColor : palette().color(QPalette::Highlight);
    const auto label = m_labelColor.isValid() ? m_labelColor : palette().color(QPalette::WindowText);
    const auto selectedLabel = m_selectedLabelColor.isValid()
        ? m_selectedLabelColor : palette().color(QPalette::HighlightedText);

    painter.setBrush(track);
    painter.setPen(QPen(hasFocus() ? focus : border, 1));
    painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 10, 10);

    const QRectF area = segmentArea();
    const qreal stopWidth = area.width() / m_labels.size();
    const qreal handleSlot = option.upsideDown ? maximum() - m_handlePosition : m_handlePosition;
    const QRectF handleRect(area.x() + handleSlot * stopWidth, area.y(), stopWidth, area.height());
    painter.setPen(Qt::NoPen);
    painter.setBrush(handle);
    painter.drawRoundedRect(handleRect, 7, 7);

    const auto metrics = fontMetrics();
    for (int index = 0; index < m_labels.size(); ++index) {
        const int slot = option.upsideDown ? maximum() - index : index;
        const QRectF labelRect(area.x() + slot * stopWidth + 4, area.y(), stopWidth - 8, area.height());
        const auto text = metrics.elidedText(m_labels.at(index), Qt::ElideRight, int(labelRect.width()));
        const qreal emphasis = qMax(qreal(0), 1.0 - qAbs(m_handlePosition - index));
        painter.setPen(QColor::fromRgbF(
            label.redF() * (1 - emphasis) + selectedLabel.redF() * emphasis,
            label.greenF() * (1 - emphasis) + selectedLabel.greenF() * emphasis,
            label.blueF() * (1 - emphasis) + selectedLabel.blueF() * emphasis));
        painter.drawText(labelRect, Qt::AlignCenter, text);
    }
}

void DiscreteSlider::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) {
        event->ignore();
        return;
    }

    m_pressX = event->position().x();
    m_dragging = false;
    setSliderDown(true);
    event->accept();
}

void DiscreteSlider::mouseMoveEvent(QMouseEvent *event)
{
    if (!isSliderDown()) {
        event->ignore();
        return;
    }

    const qreal x = event->position().x();
    if (m_dragging || qAbs(x - m_pressX) >= QApplication::startDragDistance()) {
        m_dragging = true;
        moveTo(x, false);
    }
    event->accept();
}

void DiscreteSlider::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton || !isSliderDown()) {
        event->ignore();
        return;
    }

    moveTo(m_dragging ? event->position().x() : m_pressX, true);
    setSliderDown(false);
    event->accept();
}

void DiscreteSlider::wheelEvent(QWheelEvent *event)
{
    event->ignore();
}

void DiscreteSlider::sliderChange(SliderChange change)
{
    QSlider::sliderChange(change);
    if (change == SliderValueChange) {
        setAccessibleDescription(m_labels.value(value()));
        setHandlePosition(value(), isVisible());
    }
}

QRectF DiscreteSlider::segmentArea() const
{
    return QRectF(rect()).adjusted(3, 3, -3, -3);
}

void DiscreteSlider::moveTo(qreal x, bool animated)
{
    const QRectF area = segmentArea();
    if (area.width() <= 0 || m_labels.isEmpty()) return;

    QStyleOptionSlider option;
    initStyleOption(&option);
    const qreal offset = (x - area.left()) * m_labels.size() / area.width();
    const qreal slot = qBound(qreal(0), offset - 0.5, qreal(maximum()));
    const qreal position = option.upsideDown ? maximum() - slot : slot;
    setSliderPosition(qRound(position));
    setHandlePosition(animated ? sliderPosition() : position, animated);
}

void DiscreteSlider::setHandlePosition(qreal position, bool animated)
{
    if (animated && m_handleAnimation.state() == QAbstractAnimation::Running &&
        m_handleAnimation.endValue().toReal() == position)
        return;

    m_handleAnimation.stop();
    if (animated && position != m_handlePosition) {
        const qreal distance = qAbs(position - m_handlePosition);
        m_handleAnimation.setDuration(qMin(260, qRound(145 + 28 * distance)));
        m_handleAnimation.setStartValue(m_handlePosition);
        m_handleAnimation.setEndValue(position);
        m_handleAnimation.start();
    } else {
        m_handlePosition = position;
        update();
    }
}
