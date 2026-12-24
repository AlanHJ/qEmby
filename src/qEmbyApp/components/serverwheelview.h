#ifndef SERVERWHEELVIEW_H
#define SERVERWHEELVIEW_H

#include <QElapsedTimer>
#include <QGraphicsView>
#include <QTimer>
#include <QVariantAnimation>
#include <functional>

class QGraphicsProxyWidget;

class ServerWheelView : public QGraphicsView
{
    Q_OBJECT
public:
    explicit ServerWheelView(QWidget *parent = nullptr);

    void addCard(QWidget *card, std::function<void()> onActivate, QWidget *actions = nullptr);
    void clear();
    int count() const;
    void setCurrentIndex(int index, bool animated = false);
    int currentIndex() const;

    void revealCards(bool reducedMotion);
    void collapseCards();

Q_SIGNALS:
    void currentIndexChanged(int index);

protected:
    void resizeEvent(QResizeEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    bool viewportEvent(QEvent *event) override;

private:
    struct Card {
        QGraphicsProxyWidget *proxy;
        QWidget *actions;
        std::function<void()> onActivate;
    };

    void stopMotion();
    void scrollTo(qreal target);
    void advanceMotion();
    void updateLayout();
    int cardAt(const QPoint &position) const;
    bool isNearCenter(int index) const;
    bool isSettled() const;
    void showActions(int index);

    QList<Card> m_cards;
    int m_currentIndex = 0;
    int m_hoverIndex = -1;
    bool m_reducedMotion = false;
    QVariantAnimation m_reveal;
    qreal m_spread = 1.0;

    QTimer m_frameTimer;
    QElapsedTimer m_frameClock;
    QTimer m_snapTimer;
    qreal m_offset = 0.0;
    qreal m_target = 0.0;
    qreal m_velocity = 0.0; 

    int m_pressedIndex = -1;
    bool m_pressed = false;
    bool m_dragging = false;
    QPointF m_lastPos;
    QElapsedTimer m_dragClock;
};

#endif 
