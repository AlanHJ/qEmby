#pragma once

#include <QLabel>
#include <QVariantAnimation>
#include <array>

class RecognitionStatusLabel final : public QLabel
{
public:
    explicit RecognitionStatusLabel(QWidget *parent);
    void setSpectrum(const QString &frame);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    std::array<qreal, 8> m_levels{}, m_from{}, m_target{};
    QVariantAnimation m_transition;
    bool m_hasSpectrum = false;
};
