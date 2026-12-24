#include "serverwheelview.h"

#include <QCursor>
#include <QEasingCurve>
#include <QGraphicsProxyWidget>
#include <QGraphicsScene>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>
#include <QWheelEvent>
#include <QtMath>
#include <cmath>
#include <utility>

namespace {
constexpr int CardHeight = 72;
constexpr qreal CardPitch = 79.0;
constexpr qreal ArcStep = qDegreesToRadians(30.0);
constexpr qreal Damping = 26.0;
}

ServerWheelView::ServerWheelView(QWidget *parent) : QGraphicsView(parent)
{
    setScene(new QGraphicsScene(this));
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    viewport()->setAutoFillBackground(false);
    setMouseTracking(true);
    setRenderHint(QPainter::Antialiasing);
    setRenderHint(QPainter::SmoothPixmapTransform);

    m_reveal.setStartValue(0.0);
    m_reveal.setEndValue(1.0);
    m_reveal.setDuration(240);
    m_reveal.setEasingCurve(QEasingCurve::OutCubic);
    connect(&m_reveal, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        m_spread = value.toReal();
        updateLayout();
    });

    m_frameTimer.setTimerType(Qt::PreciseTimer);
    connect(&m_frameTimer, &QTimer::timeout, this, &ServerWheelView::advanceMotion);
    m_snapTimer.setSingleShot(true);
    m_snapTimer.setInterval(100);
    connect(&m_snapTimer, &QTimer::timeout, this, [this] { scrollTo(qRound(m_target)); });
}

void ServerWheelView::addCard(QWidget *card, std::function<void()> onActivate, QWidget *actions)
{
    
    auto *surface = new QWidget;
    surface->setAttribute(Qt::WA_TranslucentBackground);
    surface->setFixedSize(width(), CardHeight);
    card->setParent(surface);
    card->setGeometry(surface->rect());
    auto *proxy = scene()->addWidget(surface);
    proxy->setTransformOriginPoint(width() / 2.0, CardHeight / 2.0);
    proxy->setCacheMode(QGraphicsItem::ItemCoordinateCache);
    proxy->setData(0, count());
    proxy->hide();
    m_cards.append(Card{proxy, actions, std::move(onActivate)});
}

void ServerWheelView::clear()
{
    stopMotion();
    m_reveal.stop();
    m_spread = 0.0;
    m_offset = m_target = 0.0;
    m_currentIndex = 0;
    m_hoverIndex = -1;
    m_cards.clear();
    scene()->clear(); 
}

int ServerWheelView::count() const
{
    return m_cards.size();
}

void ServerWheelView::setCurrentIndex(int index, bool animated)
{
    if (m_cards.isEmpty())
        return;

    const int n = count();
    const qreal delta = index - m_offset;
    if (animated) {
        m_snapTimer.stop();
        scrollTo(m_offset + delta - n * qRound(delta / n));
    } else {
        stopMotion();
        m_offset = m_target = (index % n + n) % n;
        updateLayout();
    }
}

int ServerWheelView::currentIndex() const
{
    return m_currentIndex;
}

void ServerWheelView::revealCards(bool reducedMotion)
{
    m_reducedMotion = reducedMotion;
    m_reveal.stop();
    if (reducedMotion) {
        m_spread = 1.0;
        updateLayout();
    } else {
        m_reveal.start();
    }
}

void ServerWheelView::collapseCards()
{
    stopMotion();
    m_reveal.stop();
    m_offset = m_target = m_currentIndex;
    m_spread = 0.0;
    updateLayout();
}

void ServerWheelView::resizeEvent(QResizeEvent *event)
{
    QGraphicsView::resizeEvent(event);
    setSceneRect(QRectF(viewport()->rect()));
    updateLayout();
}

void ServerWheelView::hideEvent(QHideEvent *event)
{
    stopMotion();
    m_reveal.stop();
    m_offset = m_target = m_currentIndex;
    if (m_spread > 0.0)
        m_spread = 1.0;
    showActions(-1);
    updateLayout();
    QGraphicsView::hideEvent(event);
}

void ServerWheelView::stopMotion()
{
    m_frameTimer.stop();
    m_snapTimer.stop();
    m_velocity = 0.0;
    m_pressed = m_dragging = false;
    m_pressedIndex = -1;
}

void ServerWheelView::scrollTo(qreal target)
{
    m_target = target;
    const qreal distance = m_target - m_offset;
    if (m_reducedMotion || qAbs(distance) < 0.001) {
        m_frameTimer.stop();
        m_velocity = 0.0;
        m_offset = m_target;
        updateLayout();
        return;
    }

    
    const qreal bound = Damping * distance;
    m_velocity = qBound(qMin(0.0, bound), m_velocity, qMax(0.0, bound));
    if (!m_frameTimer.isActive()) {
        showActions(-1);
        const qreal hz = screen() ? screen()->refreshRate() : 60.0;
        m_frameClock.start();
        m_frameTimer.start(qBound(6, qRound(1000.0 / qMax(hz, 60.0)), 16));
    }
}

void ServerWheelView::advanceMotion()
{
    
    const qreal dt = m_frameClock.nsecsElapsed() * 1e-9;
    m_frameClock.restart();
    const qreal error = m_offset - m_target;
    const qreal impulse = (m_velocity + Damping * error) * dt;
    const qreal decay = std::exp(-Damping * dt);
    m_offset = m_target + (error + impulse) * decay;
    m_velocity = (m_velocity - Damping * impulse) * decay;
    if (qAbs(m_target - m_offset) < 0.001 && qAbs(m_velocity) < 0.03) {
        m_frameTimer.stop();
        m_offset = m_target;
        m_velocity = 0.0;
    }
    updateLayout();
}

void ServerWheelView::wheelEvent(QWheelEvent *event)
{
    if (m_cards.isEmpty() || m_pressed) {
        event->ignore();
        return;
    }

    const int pixels = event->pixelDelta().y();
    const int angle = event->angleDelta().y();
    if (!pixels && !angle && event->phase() != Qt::ScrollEnd) {
        event->ignore();
        return;
    }
    event->accept();
    m_snapTimer.stop();
    if (pixels) {
        
        m_frameTimer.stop();
        m_velocity = 0.0;
        m_offset -= pixels / CardPitch;
        m_target = m_offset;
        m_snapTimer.start();
        updateLayout();
    } else if (angle) {
        const qreal step = -angle / 120.0;
        qreal base = m_target;
        if (step * (m_target - m_offset) < 0.0) {
            
            base = m_offset;
            if (angle % 120 == 0)
                base = step < 0.0 ? std::ceil(m_offset) : std::floor(m_offset);
        }
        const qreal target = base + step;
        if (!qFuzzyIsNull(target - qRound(target)))
            m_snapTimer.start();
        scrollTo(target);
    }
    if (event->phase() == Qt::ScrollEnd) {
        m_snapTimer.stop();
        scrollTo(qRound(m_target));
    }
}

void ServerWheelView::mousePressEvent(QMouseEvent *event)
{
    const QPoint pos = event->position().toPoint();
    const int index = cardAt(pos);
    if (event->button() != Qt::LeftButton || m_cards.isEmpty()) {
        QGraphicsView::mousePressEvent(event);
        return;
    }
    if (index >= 0) {
        const auto &card = m_cards.at(index);
        const QPointF local = card.proxy->mapFromScene(mapToScene(pos));
        if (card.actions && card.actions->isVisible() && card.actions->geometry().contains(local.toPoint())) {
            QGraphicsView::mousePressEvent(event);
            return;
        }
    }

    stopMotion();
    m_pressed = true;
    m_pressedIndex = index;
    m_lastPos = event->position();
    m_dragClock.start();
    event->accept();
}

void ServerWheelView::mouseMoveEvent(QMouseEvent *event)
{
    if (!m_pressed) {
        showActions(cardAt(event->position().toPoint()));
        QGraphicsView::mouseMoveEvent(event);
        return;
    }

    event->accept();
    const qreal dy = event->position().y() - m_lastPos.y();
    if (!m_dragging && qAbs(dy) <= 4.0)
        return;
    m_dragging = true;

    
    const qreal dt = qMax(0.001, m_dragClock.nsecsElapsed() * 1e-9);
    m_dragClock.restart();
    const qreal delta = -dy / CardPitch;
    m_velocity += (delta / dt - m_velocity) * (1.0 - std::exp(-dt / 0.045));
    m_lastPos = event->position();
    m_offset += delta;
    updateLayout();
}

void ServerWheelView::mouseReleaseEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton || !m_pressed) {
        QGraphicsView::mouseReleaseEvent(event);
        return;
    }

    event->accept();
    m_pressed = false;
    if (m_dragging) {
        m_dragging = false;
        m_velocity *= std::exp(-m_dragClock.elapsed() / 45.0);
        const qreal coast = m_reducedMotion ? 0.0 : qBound(-2.5, m_velocity * 0.115, 2.5);
        scrollTo(qRound(m_offset + coast));
        return;
    }

    const int index = cardAt(event->position().toPoint());
    if (index < 0 || index != m_pressedIndex) {
        scrollTo(qRound(m_offset));
        return;
    }

    
    const bool activate = isNearCenter(index);
    const auto onActivate = m_cards.at(index).onActivate;
    setCurrentIndex(index, true);
    if (activate)
        onActivate();
}

bool ServerWheelView::viewportEvent(QEvent *event)
{
    if (event->type() == QEvent::Leave)
        showActions(-1);
    return QGraphicsView::viewportEvent(event);
}

int ServerWheelView::cardAt(const QPoint &position) const
{
    auto *item = itemAt(position);
    return item ? item->data(0).toInt() : -1;
}

bool ServerWheelView::isNearCenter(int index) const
{
    const int diff = qAbs(index - m_currentIndex);
    return qMin(diff, count() - diff) <= 1;
}

bool ServerWheelView::isSettled() const
{
    return !m_dragging && !m_frameTimer.isActive() && !m_snapTimer.isActive() && m_spread == 1.0;
}

void ServerWheelView::showActions(int index)
{
    if (index >= 0 && (!isSettled() || !isNearCenter(index)))
        index = -1;
    if (index == m_hoverIndex)
        return;
    if (m_hoverIndex >= 0 && m_cards.at(m_hoverIndex).actions)
        m_cards.at(m_hoverIndex).actions->hide();
    m_hoverIndex = index;
    if (index >= 0 && m_cards.at(index).actions)
        m_cards.at(index).actions->show();
}

void ServerWheelView::updateLayout()
{
    const int n = count();
    if (!n)
        return;

    const int center = (qRound(m_offset) % n + n) % n;
    const bool changed = center != m_currentIndex;
    m_currentIndex = center;

    const qreal centerY = viewport()->height() / 2.0;
    if (centerY <= 0.0)
        return;
    const qreal centerCorrection = CardPitch - centerY * ArcStep;
    for (int i = 0; i < n; ++i) {
        auto *proxy = m_cards.at(i).proxy;
        const qreal delta = i - m_offset;
        const qreal position = delta - n * qRound(delta / n);
        const qreal distance = qAbs(position);
        if (distance >= 2.5 || (m_spread == 0.0 && i != center)) {
            if (proxy->isVisible())
                proxy->hide();
            continue;
        }

        
        const qreal t = distance / 2.5;
        const qreal depth = t * t * (3.0 - 2.0 * t);
        const qreal side = qMin(1.0, distance);
        const qreal reveal = 1.0 - (1.0 - m_spread) * side;

        
        
        const qreal focus = 1.0 - side * side * (3.0 - 2.0 * side);
        const qreal y = centerY * std::sin(position * ArcStep) + position * centerCorrection * focus;
        proxy->setPos(0.0, centerY - CardHeight / 2.0 + y * (0.88 + 0.12 * reveal));
        proxy->setScale(1.0 - 0.50 * depth);
        proxy->setOpacity((1.0 - depth) * (1.0 + 0.8 * depth * depth) * reveal);
        proxy->setZValue(-distance);
        if (!proxy->isVisible())
            proxy->show();
    }

    if (isSettled() && isVisible() && viewport()->underMouse())
        showActions(cardAt(viewport()->mapFromGlobal(QCursor::pos())));
    else
        showActions(-1);
    if (changed)
        Q_EMIT currentIndexChanged(center);
}
