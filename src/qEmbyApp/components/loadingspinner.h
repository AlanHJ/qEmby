#ifndef LOADINGSPINNER_H
#define LOADINGSPINNER_H

#include <QVariantAnimation>
#include <QWidget>


class LoadingSpinner : public QWidget
{
    Q_OBJECT

public:
    explicit LoadingSpinner(QWidget *parent = nullptr);

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    QVariantAnimation m_rotation;
};

#endif
