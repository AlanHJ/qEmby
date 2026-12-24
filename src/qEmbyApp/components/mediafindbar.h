#ifndef MEDIAFINDBAR_H
#define MEDIAFINDBAR_H

#include <QFrame>
#include <QColor>
#include <QPixmap>
#include <QPointer>

class QLabel;
class QLineEdit;
class QTimer;
class QToolButton;
class MediaGridWidget;

class MediaFindBar : public QFrame
{
    Q_OBJECT
    Q_PROPERTY(QColor glassTint MEMBER m_glassTint)
    Q_PROPERTY(QColor glassBorder MEMBER m_glassBorder)

public:
    explicit MediaFindBar(QWidget* parent = nullptr);
    void setBackdropSource(MediaGridWidget* source);
    void focusQuery();
    void clearQuery();
    void setMatchPosition(int position, int total);

Q_SIGNALS:
    void queryChanged(const QString& text);
    void stepRequested(int direction);
    void closeRequested();

protected:
    void paintEvent(QPaintEvent* event) override;
    void moveEvent(QMoveEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    void step(int direction);
    void scheduleBackdrop();
    void refreshBackdrop();

    QLineEdit* m_input;
    QLabel* m_status;
    QToolButton* m_previous;
    QToolButton* m_next;
    QTimer* m_queryTimer;
    QTimer* m_backdropTimer;
    QPointer<MediaGridWidget> m_backdropSource;
    QPixmap m_backdrop;
    QRect m_backdropRect;
    QColor m_glassTint;
    QColor m_glassBorder;
};

#endif
