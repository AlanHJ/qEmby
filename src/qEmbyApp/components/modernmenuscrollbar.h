#ifndef MODERNMENUSCROLLBAR_H
#define MODERNMENUSCROLLBAR_H

#include <QColor>
#include <QScrollBar>
#include <QPaintEvent>

















class ModernMenuScrollBar : public QScrollBar {
    Q_OBJECT
    Q_PROPERTY(QColor handleColor MEMBER m_handleColor)
    Q_PROPERTY(QColor activeHandleColor MEMBER m_activeHandleColor)

public:
    explicit ModernMenuScrollBar(Qt::Orientation orientation, QWidget *parent = nullptr);
    explicit ModernMenuScrollBar(QWidget *parent = nullptr);
    ~ModernMenuScrollBar() override = default;

protected:
    void paintEvent(QPaintEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;

private:
    
    
    QRect computeHandleRect() const;

    QColor m_handleColor;
    QColor m_activeHandleColor;
    bool m_hovered = false;
};

#endif 
