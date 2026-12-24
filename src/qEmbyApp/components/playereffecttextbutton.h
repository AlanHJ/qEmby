#pragma once

#include <QColor>
#include <QPushButton>

class PlayerEffectTextButton final : public QPushButton
{
    Q_OBJECT
    Q_PROPERTY(QColor highlightColor MEMBER m_highlightColor)
    Q_PROPERTY(QColor engravingShadow MEMBER m_engravingShadow)
    Q_PROPERTY(QColor engravingHighlight MEMBER m_engravingHighlight)
    Q_PROPERTY(QColor unavailableColor MEMBER m_unavailableColor)

public:
    explicit PlayerEffectTextButton(const QString &label, QWidget *parent);
    QRectF letteringRect() const;
    qreal lightProgress() const { return m_lightProgress; }
    void setLightProgress(qreal progress);
    void setUnavailableReason(const QString &reason);
    QString unavailableReason() const { return m_unavailableReason; }

protected:
    void paintEvent(QPaintEvent *event) override;
    void nextCheckState() override;

private:
    QColor m_highlightColor;
    QColor m_engravingShadow;
    QColor m_engravingHighlight;
    QColor m_unavailableColor;
    QString m_unavailableReason;
    qreal m_lightProgress = 0;
};
