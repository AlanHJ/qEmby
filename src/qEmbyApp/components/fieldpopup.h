#ifndef FIELDPOPUP_H
#define FIELDPOPUP_H

#include <QFrame>
#include <QPointer>


class FieldPopup : public QFrame
{
    Q_OBJECT
public:
    FieldPopup(QWidget *anchor, QWidget *surface,
               const QString &styleName = QStringLiteral("playerFieldPopup"));
    void open(int preferredHeight, QWidget *initialFocus);
    void dismiss();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void hideEvent(QHideEvent *event) override;

private:
    bool positionAtField();

    QPointer<QWidget> m_anchor;
    QPointer<QWidget> m_returnFocus;
    int m_preferredHeight = 0;
};

#endif 
