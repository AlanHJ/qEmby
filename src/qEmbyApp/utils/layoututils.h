#ifndef LAYOUTUTILS_H
#define LAYOUTUTILS_H

#include <QList>

class QAbstractItemView;
class QFrame;
class QHBoxLayout;
class QLayout;
class QLabel;
class QString;
class QSize;
class QSizeF;
class QRectF;
class QWidget;
class ModernComboBox;

namespace LayoutUtils {

QList<int> visibleItemRows(const QAbstractItemView *view, const QSize &cellSize);

QRectF fitCentered(QSizeF contentSize, const QRectF &bounds);


struct DetailSectionMetrics {
    static constexpr int HorizontalMargin = 40;
    static constexpr int SectionSpacing = 24;
    static constexpr int ContentSpacing = 12;
    static constexpr int TagSpacing = 8;
    static constexpr int InlineSpacing = 6;
    static constexpr int TextMaxWidth = 1200;

    static constexpr int sectionTopSpacing(int previousBottomInset) {
        return previousBottomInset >= SectionSpacing ? 0 : SectionSpacing - previousBottomInset;
    }
};




QHBoxLayout *createInfoRow(const QString &label, QLabel *&valueLabel);


ModernComboBox *createStyledCombo(QWidget *parent);


QFrame *createSeparator(QWidget *parent);


QLabel *createSectionLabel(const QString &text, QWidget *parent);


void clearLayout(QLayout *layout);



void fixWindowToContents(QWidget *window, const QSize &preferredSize);

} 

#endif 
