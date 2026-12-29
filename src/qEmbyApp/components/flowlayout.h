#ifndef FLOWLAYOUT_H
#define FLOWLAYOUT_H

#include <QLayout>
#include <QRect>
#include <QStyle>
#include <QList>

class FlowLayout : public QLayout
{
public:
    explicit FlowLayout(QWidget *parent, int margin = -1, int hSpacing = -1, int vSpacing = -1);
    explicit FlowLayout(int margin = -1, int hSpacing = -1, int vSpacing = -1);
    ~FlowLayout();

    void addItem(QLayoutItem *item) override;
    int horizontalSpacing() const;
    int verticalSpacing() const;
    Qt::Orientations expandingDirections() const override;
    bool hasHeightForWidth() const override;
    int heightForWidth(int) const override;
    void invalidate() override;
    int count() const override;
    QLayoutItem *itemAt(int index) const override;
    QSize minimumSize() const override;
    void setGeometry(const QRect &rect) override;
    void setFirstLineTrailingSpacing(int spacing);
    int firstLineTrailingSpacing() const;
    void setHorizontalAlignment(Qt::Alignment alignment);
    Qt::Alignment horizontalAlignment() const;
    QSize sizeHint() const override;
    QLayoutItem *takeAt(int index) override;

private:
    int doLayout(const QRect &rect, bool testOnly) const;
    int smartSpacing(QStyle::PixelMetric pm) const;
    void updateParentGeometry() const;

    QList<QLayoutItem *> itemList;
    int m_hSpace;
    int m_vSpace;
    int m_firstLineTrailingSpacing = 0;
    Qt::Alignment m_hAlignment = Qt::AlignLeft;
};

#endif 
