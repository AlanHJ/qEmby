#include "settingssubpanel.h"
#include "../managers/thememanager.h"
#include <config/configstore.h>
#include <config/config_keys.h>
#include <QEasingCurve>
#include <QEvent>
#include <QResizeEvent>
#include <QTimer>

SettingsSubPanel::SettingsSubPanel(const QString &iconPath, QWidget *parent)
    : SettingsSubPanel(iconPath, parent, true) {}

SettingsSubPanel::SettingsSubPanel(QWidget *parent)
    : SettingsSubPanel(QString(), parent, false) {}

SettingsSubPanel::SettingsSubPanel(const QString &iconPath, QWidget *parent, bool styled)
    : QFrame(parent), m_styled(styled), m_iconPath(iconPath) {
    if (m_styled) setObjectName("SettingsSubPanel");

    
    setMaximumHeight(0);
    setMinimumHeight(0);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);

    
    
    m_revealContent = new QWidget(this);
    auto *revealLayout = new QHBoxLayout(this);
    revealLayout->setContentsMargins(0, 0, 0, 0);
    revealLayout->setSizeConstraint(QLayout::SetNoConstraint);
    revealLayout->addWidget(m_revealContent, 1, Qt::AlignTop);
    m_outerLayout = new QHBoxLayout(m_revealContent);
    m_outerLayout->setSpacing(12);
    if (m_styled) {
        m_outerLayout->setContentsMargins(16, 8, 16, 8);
        m_iconLabel = new QLabel(m_revealContent);
        m_iconLabel->setFixedSize(16, 16);
        m_iconLabel->setAlignment(Qt::AlignCenter);
        m_iconLabel->setObjectName("SettingsCardIcon");
        updateIcon();
        m_outerLayout->addWidget(m_iconLabel, 0, Qt::AlignVCenter);
    } else {
        m_iconLabel = nullptr;
        m_outerLayout->setContentsMargins(0, 0, 0, 0);
    }

    
    m_contentLayout = new QHBoxLayout();
    m_contentLayout->setContentsMargins(0, 0, 0, 0);
    m_contentLayout->setSpacing(12);
    m_contentLayout->setAlignment(Qt::AlignVCenter);
    m_outerLayout->addLayout(m_contentLayout, 1);

    
    m_animation = new QPropertyAnimation(this, "panelHeight", this);
    m_animation->setEasingCurve(QEasingCurve::InOutCubic);

    
    connect(m_animation, &QPropertyAnimation::finished, this, [this]() {
        if (!m_expanded) {
            hide();
        } else {
            setPanelHeight(contentHeight());
        }
    });

    
    if (m_styled) {
        connect(ThemeManager::instance(), &ThemeManager::themeChanged, this, [this] {
            updateStyleSheet();
            updateIcon();
        });
        updateStyleSheet();
    }
    m_revealContent->installEventFilter(this);

    hide(); 
}

void SettingsSubPanel::resizeEvent(QResizeEvent *event) {
    QFrame::resizeEvent(event);
    if (m_expanded && panelHeight() > 0
        && event->size().width() != event->oldSize().width()
        && m_animation->state() != QAbstractAnimation::Running) {
        setPanelHeight(contentHeight());
    }
}

bool SettingsSubPanel::eventFilter(QObject *watched, QEvent *event) {
    if (watched == m_revealContent && event->type() == QEvent::LayoutRequest
        && m_expanded && m_animation->state() != QAbstractAnimation::Running && !m_heightUpdatePending) {
        m_heightUpdatePending = true;
        QTimer::singleShot(0, this, [this] {
            m_heightUpdatePending = false;
            if (m_expanded && m_animation->state() != QAbstractAnimation::Running)
                setPanelHeight(contentHeight());
        });
    }
    return QFrame::eventFilter(watched, event);
}

void SettingsSubPanel::setIconPath(const QString &iconPath) {
    if (m_iconPath == iconPath) return;
    m_iconPath = iconPath;
    updateIcon();
}

void SettingsSubPanel::updateIcon() {
    if (!m_iconLabel) return;
    if (m_iconPath.isEmpty()) {
        m_iconLabel->clear();
        return;
    }
    QIcon icon = ThemeManager::getAdaptiveIcon(m_iconPath);
    m_iconLabel->setPixmap(icon.pixmap(16, 16));
}

void SettingsSubPanel::updateStyleSheet() {
    bool isDark = ThemeManager::instance()->isDarkMode();

    
    QString accent = isDark ? "#3B82F6" : "#4A90D9";

    
    if (isDark) {
        setStyleSheet(QString(
            
            "#SettingsSubPanel {"
            "  background: rgba(255,255,255,0.025);"
            "  border: 1px solid rgba(255,255,255,0.06);"
            "  border-left: 3px solid %1;"
            "  border-radius: 12px;"
            "  margin-left: 20px;"
            "}"
            
            "#SettingsSubPanel #SettingsCardDesc {"
            "  color: #64748B;"
            "  font-size: 12px;"
            "  font-family: 'Segoe UI','Microsoft YaHei',sans-serif;"
            "}"
            
            "#SettingsSubPanel QLineEdit {"
            "  background-color: rgba(255,255,255,0.07);"
            "  border: 1px solid rgba(255,255,255,0.10);"
            "  border-radius: 8px;"
            "  color: #E2E8F0;"
            "  font-size: 13px; font-weight: 500;"
            "  font-family: 'Segoe UI','Microsoft YaHei',sans-serif;"
            "  padding: 5px 12px;"
            "  max-width: 280px;"
            "}"
            "#SettingsSubPanel QLineEdit:hover {"
            "  border-color: rgba(255,255,255,0.18);"
            "}"
            "#SettingsSubPanel QLineEdit:focus {"
            "  border-color: #3B82F6;"
            "  background-color: rgba(59,130,246,0.08);"
            "}"
            "#SettingsSubPanel QLineEdit#DanmakuOptionSliderValue,"
            "#SettingsSubPanel QLineEdit#DanmakuOptionSliderValue:hover,"
            "#SettingsSubPanel QLineEdit#DanmakuOptionSliderValue:focus,"
            "#SettingsSubPanel QLineEdit#SubtitleOptionSliderValue,"
            "#SettingsSubPanel QLineEdit#SubtitleOptionSliderValue:hover,"
            "#SettingsSubPanel QLineEdit#SubtitleOptionSliderValue:focus {"
            "  background: transparent;"
            "  border: none;"
            "  border-radius: 0px;"
            "  color: #BFDBFE;"
            "  font-size: 13px;"
            "  font-weight: 700;"
            "  font-family: 'Segoe UI','Microsoft YaHei',sans-serif;"
            "  padding: 0px;"
            "  min-width: 0px;"
            "  max-width: 16777215px;"
            "  selection-background-color: rgba(96,165,250,0.22);"
            "  selection-color: #F8FAFC;"
            "}"
            "#SettingsSubPanel QFrame#TagInputContainer {"
            "  background-color: rgba(255,255,255,0.07);"
            "  border: 1px solid rgba(255,255,255,0.10);"
            "  border-radius: 8px;"
            "}"
            "#SettingsSubPanel QFrame#TagInputContainer:hover {"
            "  border-color: rgba(255,255,255,0.18);"
            "}"
            "#SettingsSubPanel QFrame#TagInputContainer:focus-within {"
            "  border-color: #3B82F6;"
            "  background-color: rgba(255,255,255,0.07);"
            "}"
            "#SettingsSubPanel QLineEdit#TagInputInlineEdit,"
            "#SettingsSubPanel QLineEdit#TagInputInlineEdit:hover,"
            "#SettingsSubPanel QLineEdit#TagInputInlineEdit:focus {"
            "  background: transparent;"
            "  border: none;"
            "  border-radius: 0px;"
            "  color: #E2E8F0;"
            "  font-size: 13px;"
            "  font-weight: 500;"
            "  font-family: 'Segoe UI','Microsoft YaHei',sans-serif;"
            "  padding: 0px 4px;"
            "  min-width: 0px;"
            "  max-width: 16777215px;"
            "  selection-background-color: rgba(59,130,246,0.25);"
            "  selection-color: #FFFFFF;"
            "}"
        ).arg(accent));
    } else {
        setStyleSheet(QString(
            
            "#SettingsSubPanel {"
            "  background: rgba(0,0,0,0.018);"
            "  border: 1px solid rgba(0,0,0,0.06);"
            "  border-left: 3px solid %1;"
            "  border-radius: 12px;"
            "  margin-left: 20px;"
            "}"
            
            "#SettingsSubPanel #SettingsCardDesc {"
            "  color: #94A3B8;"
            "  font-size: 12px;"
            "  font-family: 'Segoe UI','Microsoft YaHei',sans-serif;"
            "}"
            
            "#SettingsSubPanel QLineEdit {"
            "  background-color: #FFFFFF;"
            "  border: 1px solid #CBD5E1;"
            "  border-radius: 8px;"
            "  color: #1E293B;"
            "  font-size: 13px; font-weight: 500;"
            "  font-family: 'Segoe UI','Microsoft YaHei',sans-serif;"
            "  padding: 5px 12px;"
            "  max-width: 280px;"
            "}"
            "#SettingsSubPanel QLineEdit:hover {"
            "  border-color: #94A3B8;"
            "}"
            "#SettingsSubPanel QLineEdit:focus {"
            "  border-color: #3B82F6; background-color: #EFF6FF;"
            "}"
            "#SettingsSubPanel QLineEdit#DanmakuOptionSliderValue,"
            "#SettingsSubPanel QLineEdit#DanmakuOptionSliderValue:hover,"
            "#SettingsSubPanel QLineEdit#DanmakuOptionSliderValue:focus,"
            "#SettingsSubPanel QLineEdit#SubtitleOptionSliderValue,"
            "#SettingsSubPanel QLineEdit#SubtitleOptionSliderValue:hover,"
            "#SettingsSubPanel QLineEdit#SubtitleOptionSliderValue:focus {"
            "  background: transparent;"
            "  border: none;"
            "  border-radius: 0px;"
            "  color: #2563EB;"
            "  font-size: 13px;"
            "  font-weight: 700;"
            "  font-family: 'Segoe UI','Microsoft YaHei',sans-serif;"
            "  padding: 0px;"
            "  min-width: 0px;"
            "  max-width: 16777215px;"
            "  selection-background-color: rgba(59,130,246,0.16);"
            "  selection-color: #0F172A;"
            "}"
            "#SettingsSubPanel QFrame#TagInputContainer {"
            "  background-color: #FFFFFF;"
            "  border: 1px solid #CBD5E1;"
            "  border-radius: 8px;"
            "}"
            "#SettingsSubPanel QFrame#TagInputContainer:hover {"
            "  border-color: #94A3B8;"
            "}"
            "#SettingsSubPanel QFrame#TagInputContainer:focus-within {"
            "  border-color: #3B82F6;"
            "  background-color: #FFFFFF;"
            "}"
            "#SettingsSubPanel QLineEdit#TagInputInlineEdit,"
            "#SettingsSubPanel QLineEdit#TagInputInlineEdit:hover,"
            "#SettingsSubPanel QLineEdit#TagInputInlineEdit:focus {"
            "  background: transparent;"
            "  border: none;"
            "  border-radius: 0px;"
            "  color: #1E293B;"
            "  font-size: 13px;"
            "  font-weight: 500;"
            "  font-family: 'Segoe UI','Microsoft YaHei',sans-serif;"
            "  padding: 0px 4px;"
            "  min-width: 0px;"
            "  max-width: 16777215px;"
            "  selection-background-color: rgba(59,130,246,0.25);"
            "  selection-color: #1E293B;"
            "}"
        ).arg(accent));
    }
}

void SettingsSubPanel::expand() {
    setExpanded(true);
}

void SettingsSubPanel::collapse() {
    setExpanded(false);
}

void SettingsSubPanel::setExpanded(bool expanded) {
    if (m_expanded == expanded) return;
    if (ConfigStore::instance()->get<bool>(ConfigKeys::UiAnimations, false)) {
        setExpandedImmediately(expanded);
        return;
    }

    emit expansionAboutToChange();
    m_animation->stop();
    m_expanded = expanded;
    const int start = panelHeight();
    if (expanded) {
        show();
        if (parentWidget() && parentWidget()->layout())
            parentWidget()->layout()->activate();
    }
    const int fullHeight = contentHeight();
    const int target = expanded ? fullHeight : 0;
    if (start == target) {
        if (!expanded) hide();
    } else {
        const int duration = expanded ? qBound(265, 265 + fullHeight / 14, 345) : 215;
        const qreal fraction = qMin(qreal(1), qreal(qAbs(target - start)) / qMax(1, fullHeight));
        m_animation->setDuration(qMax(80, qRound(duration * fraction)));
        m_animation->setStartValue(start);
        m_animation->setEndValue(target);
        m_animation->start();
    }
    emit expandedChanged(expanded);
}

void SettingsSubPanel::setExpandedImmediately(bool expanded) {
    if (m_expanded != expanded) emit expansionAboutToChange();
    m_animation->stop();
    m_expanded = expanded;
    if (expanded) {
        setPanelHeight(contentHeight());
        show();
    } else {
        setPanelHeight(0);
        hide();
    }
    emit expandedChanged(expanded);
}

void SettingsSubPanel::initExpanded() {
    
    
    setExpandedImmediately(true);
}

int SettingsSubPanel::panelHeight() const {
    return maximumHeight();
}

void SettingsSubPanel::setPanelHeight(int h) {
    setFixedHeight(h);
}

int SettingsSubPanel::contentHeight() {
    const auto margins = contentsMargins();
    const int framePadding = margins.top() + margins.bottom();
    const int width = qMax(0, contentsRect().width());
    if (m_revealContent->width() != width) {
        m_revealContent->resize(width, m_revealContent->height());
        m_outerLayout->activate();
    }
    const int wrappedHeight = m_outerLayout->totalHeightForWidth(width);
    const int naturalHeight = wrappedHeight >= 0 ? wrappedHeight : m_outerLayout->sizeHint().height();
    const int height = qMax(m_styled ? 48 : 0, naturalHeight + framePadding);
    if (m_revealContent->minimumHeight() != height - framePadding)
        m_revealContent->setFixedHeight(height - framePadding);
    return height;
}
