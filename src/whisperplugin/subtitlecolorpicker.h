#pragma once

#include <QColor>
#include <QList>
#include <QWidget>

class QLineEdit;
class QIcon;
class QMenu;
class QPushButton;
namespace QEmbyPluginSettings { struct Ui; }

class SubtitleColorPicker : public QWidget
{
    Q_OBJECT
public:
    SubtitleColorPicker(const QEmbyPluginSettings::Ui &ui, const QColor &color, QWidget *parent, bool compact = false);
    QColor color() const { return m_color; }
    void setColor(const QColor &color);
    void closePopup();

signals:
    void colorChanged(const QColor &color);
    void popupVisibilityChanged(bool visible);

private:
    void commit(const QColor &color);
    static QIcon swatch(const QColor &color);

    QColor m_color;
    bool m_compact;
    QPushButton *m_button;
    QMenu *m_menu;
    QLineEdit *m_hex;
    QList<QPushButton *> m_presets;
};
