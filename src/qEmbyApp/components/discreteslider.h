#pragma once

#include <QColor>
#include <QRectF>
#include <QSlider>
#include <QStringList>
#include <QVariantAnimation>

class DiscreteSlider final : public QSlider
{
    Q_OBJECT
    Q_PROPERTY(QColor trackColor MEMBER m_trackColor)
    Q_PROPERTY(QColor borderColor MEMBER m_borderColor)
    Q_PROPERTY(QColor focusColor MEMBER m_focusColor)
    Q_PROPERTY(QColor handleColor MEMBER m_handleColor)
    Q_PROPERTY(QColor labelColor MEMBER m_labelColor)
    Q_PROPERTY(QColor selectedLabelColor MEMBER m_selectedLabelColor)

public:
    explicit DiscreteSlider(const QStringList &labels, QWidget *parent = nullptr);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    bool event(QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;
    void sliderChange(SliderChange change) override;

private:
    QRectF segmentArea() const;
    void moveTo(qreal x, bool animated);
    void setHandlePosition(qreal position, bool animated);

    const QStringList m_labels;
    QColor m_trackColor;
    QColor m_borderColor;
    QColor m_focusColor;
    QColor m_handleColor;
    QColor m_labelColor;
    QColor m_selectedLabelColor;
    qreal m_pressX = 0;
    bool m_dragging = false;
    qreal m_handlePosition = 0;
    QVariantAnimation m_handleAnimation;
};
