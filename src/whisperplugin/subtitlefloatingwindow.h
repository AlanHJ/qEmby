#pragma once

#include <QPoint>
#include <QPointer>
#include <QWidget>
#include "subtitleappearance.h"

namespace QEmbyPluginSettings { struct Ui; }
class QFont;
class QTextLayout;
class QPushButton;
class QSizeGrip;
class SubtitleColorPicker;

class SubtitleFloatingWindow : public QWidget
{
    Q_OBJECT
public:
    SubtitleFloatingWindow(QWidget *parent, const QEmbyPluginSettings::Ui &ui);
    ~SubtitleFloatingWindow() override;
    void apply(const SubtitleAppearance &appearance);
    void showSubtitle(const QString &text, const QString &source, bool keepAvailable);

signals:
    void appearanceSettingsRequested();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void showEvent(QShowEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void mouseReleaseEvent(QMouseEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    QFont subtitleFont() const;
    qreal layoutSubtitle(QTextLayout &layout, qreal width) const;
    void updateMinimumHeight();
    void refreshToolbarIcons();
    void updateControls();
    void observePlayerWindow();
    void raiseAboveFullscreenPlayer();

    const QEmbyPluginSettings::Ui &m_ui;
    SubtitleAppearance m_appearance;
    QString m_text;
    int m_sourceStart = -1;
    QWidget *m_toolbar;
    QPushButton *m_bold;
    QPushButton *m_italic;
    QPushButton *m_pin;
    SubtitleColorPicker *m_textColor;
    QSizeGrip *m_grip;
    QPointer<QWidget> m_playerWindow;
    QPoint m_dragOrigin;
    bool m_dragging = false;
    bool m_hovered = false;
    bool m_colorPickerOpen = false;
};
