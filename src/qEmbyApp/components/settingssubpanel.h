#ifndef SETTINGSSUBPANEL_H
#define SETTINGSSUBPANEL_H

#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPropertyAnimation>


class SettingsSubPanel : public QFrame {
    Q_OBJECT
    Q_PROPERTY(int panelHeight READ panelHeight WRITE setPanelHeight)

public:
    
    explicit SettingsSubPanel(const QString &iconPath, QWidget *parent = nullptr);
    explicit SettingsSubPanel(QWidget *parent);

    
    QHBoxLayout *contentLayout() const { return m_contentLayout; }
    void setIconPath(const QString &iconPath);

    
    bool isExpanded() const { return m_expanded; }

public slots:
    void expand();
    void collapse();
    void setExpanded(bool expanded);
    void setExpandedImmediately(bool expanded);
    
    void initExpanded();

signals:
    void expansionAboutToChange();
    void expandedChanged(bool expanded);

protected:
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    SettingsSubPanel(const QString &iconPath, QWidget *parent, bool styled);
    int panelHeight() const;
    void setPanelHeight(int h);
    int contentHeight();
    void updateStyleSheet();
    void updateIcon();

    bool m_expanded = false;
    bool m_heightUpdatePending = false;
    bool m_styled;
    QString m_iconPath;
    QLabel *m_iconLabel;
    QHBoxLayout *m_outerLayout;   
    QHBoxLayout *m_contentLayout; 
    QWidget *m_revealContent = nullptr;
    QPropertyAnimation *m_animation;
};

#endif 
