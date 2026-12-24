#ifndef MODERNSCROLLPANEL_H
#define MODERNSCROLLPANEL_H

#include <QFrame>
#include <QList>
#include <QVariant>

class QLabel;
class QPushButton;
class QScrollArea;
class QVBoxLayout;

class ModernScrollPanel : public QFrame {
    Q_OBJECT
public:
    explicit ModernScrollPanel(const QString &title, QWidget *parent);

    void addItem(const QString &text, const QVariant &data, bool selected);
    void addToggle(const QString &text, const QVariant &data, bool enabled);
    void addAction(const QString &text, const QVariant &data, const QString &icon);
    void addSeparator();
    void placeAbove(QWidget *anchor);

signals:
    void itemTriggered(const QVariant &data, const QString &text);
    void dismissRequested();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

private:
    enum class RowType { Choice, Toggle, Action };
    void addRow(const QString &text, const QVariant &data, RowType type, bool selected, const QString &icon);

    QScrollArea *m_scrollArea;
    QWidget *m_container;
    QVBoxLayout *m_rows;
    QLabel *m_title;
    QList<QPushButton *> m_buttons;
    QPushButton *m_selected = nullptr;
    int m_rowWidth = 0;
};

#endif
