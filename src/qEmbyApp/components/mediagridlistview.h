#pragma once

#include <QColor>
#include <QElapsedTimer>
#include <QListView>

class MediaGridListView : public QListView
{
    Q_OBJECT
    Q_PROPERTY(QColor viewportBackground READ viewportBackground WRITE setViewportBackground)

public:
    using QListView::QListView;
    QColor viewportBackground() const { return m_viewportBackground; }
    void setViewportBackground(const QColor& color);
    void setLeftInset(int pixels);
    void setCoasting(bool coasting);

protected:
    void paintEvent(QPaintEvent* event) override;

private:
    QColor m_viewportBackground;
    QElapsedTimer m_coastClock;
    qint64 m_previousPaintMs = 0;
    qint64 m_longestPaintGapMs = 0;
    qint64 m_longestPaintMs = 0;
    int m_paints = 0;
    int m_fullPaints = 0;
};
