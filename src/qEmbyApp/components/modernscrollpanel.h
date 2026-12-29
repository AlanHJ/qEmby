#ifndef MODERNSCROLLPANEL_H
#define MODERNSCROLLPANEL_H

#include <QFrame>
#include <QList>
#include <QString>
#include <QVariant>

class QLabel;
class QPushButton;
class QScrollArea;
class QVBoxLayout;

class ModernScrollPanel : public QFrame {
    Q_OBJECT
public:
    explicit ModernScrollPanel(const QString &title, QWidget *parent);

    struct Action {
        QString text;
        QVariant data;
        QString icon;
        QString toolTip;
    };

    void addItem(const QString &text, const QVariant &data, bool selected);
    void addToggle(const QString &text, const QVariant &data, bool enabled,
                   const Action &inlineAction = {});
    void addAction(const QString &text, const QVariant &data, const QString &icon,
                   const QString &toolTip = {});
    void addSeparator();
    void setMaxWidth(int maxWidth);
    void placeAbove(QWidget *anchor, int topInset = 0);

signals:
    void itemTriggered(const QVariant &data, const QString &text);
    void dismissRequested();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

private:
    enum class RowType { Choice, Toggle, Action };
    void addRow(const Action &row, RowType type, bool selected, const Action &inlineAction = {});
    void registerButton(QPushButton *button, const Action &action);

    QScrollArea *m_scrollArea;
    QWidget *m_container;
    QVBoxLayout *m_rows;
    QLabel *m_title;
    QList<QPushButton *> m_buttons;
    QPushButton *m_selected = nullptr;
    int m_rowWidth = 0;
    int m_maxWidth = 360;
};

#endif
