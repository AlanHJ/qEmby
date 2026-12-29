#include "modernmessagebox.h"
#include "modernswitch.h"
#include "../managers/thememanager.h"
#include "../utils/windowutils.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QFontMetrics>
#include <QPushButton>
#include <QPixmap>
#include <QShowEvent>
#include <QSizePolicy>
#include <QTimer>

namespace {

constexpr int kMessageTextMinWidth = 360;
constexpr int kMessageTextMaxWidth = 520;
constexpr int kMessageTextVerticalSlack = 18;

} 

ModernMessageBox::ModernMessageBox(QWidget *parent) : ModernDialogBase(parent) {
    if (WindowUtils::playerContext(parent) == WindowUtils::PlayerContext::Playback)
        setProperty("playerDialogSurface", true);
}

bool ModernMessageBox::question(QWidget *parent, const QString &title, const QString &text, const QString &yesText, const QString &noText, ButtonType yesType, IconType iconType) {
    ModernMessageBox box(parent);
    box.setupUi(title, text, yesText, noText, yesType, iconType);
    box.exec();
    return box.m_result;
}

bool ModernMessageBox::questionWithToggle(QWidget *parent,
                                          const QString &title,
                                          const QString &text,
                                          const QString &toggleText,
                                          bool *toggleChecked,
                                          const QString &yesText,
                                          const QString &noText,
                                          ButtonType yesType,
                                          IconType iconType) {
    ModernMessageBox box(parent);
    box.setupUi(title, text, yesText, noText, yesType, iconType, toggleText,
                toggleChecked ? *toggleChecked : false);
    box.exec();
    if (toggleChecked) {
        *toggleChecked = box.m_toggleChecked;
    }
    return box.m_result;
}

void ModernMessageBox::information(QWidget *parent, const QString &title, const QString &text, const QString &okText) {
    ModernMessageBox box(parent);
    
    box.setupUi(title, text, okText, "", Primary, Info);
    box.exec();
}

void ModernMessageBox::warning(QWidget *parent, const QString &title, const QString &text, const QString &okText) {
    ModernMessageBox box(parent);
    box.setupUi(title, text, okText, "", Primary, Warning);
    box.exec();
}

void ModernMessageBox::critical(QWidget *parent, const QString &title, const QString &text, const QString &okText) {
    ModernMessageBox box(parent);
    
    box.setupUi(title, text, okText, "", Danger, Error);
    box.exec();
}

void ModernMessageBox::setupUi(const QString &title,
                               const QString &text,
                               const QString &yesText,
                               const QString &noText,
                               ButtonType yesType,
                               IconType iconType,
                               const QString &toggleText,
                               bool toggleChecked) {
    setTitle(title);
    m_toggleChecked = toggleChecked;

    auto *bodyLayout = new QHBoxLayout();
    bodyLayout->setSpacing(16);

    if (iconType != NoIcon) {
        auto *iconLabel = new QLabel(this);
        iconLabel->setFixedSize(40, 40);

        QString iconPath;
        
        if (iconType == Question || iconType == Info) {
            iconPath = QStringLiteral(":/svg/light/question.svg");
            iconLabel->setObjectName(QStringLiteral("dialog-question-icon"));
        } else if (iconType == Warning) {
            iconPath = QStringLiteral(":/svg/light/warning.svg");
            iconLabel->setObjectName(QStringLiteral("dialog-warning-icon"));
        } else if (iconType == Error) {
            iconPath = QStringLiteral(":/svg/light/error.svg");
            iconLabel->setObjectName(QStringLiteral("dialog-error-icon"));
        }

        const auto refreshIcon = [iconLabel, iconPath] {
            iconLabel->ensurePolished();
            const auto color = iconLabel->palette().color(iconLabel->foregroundRole());
            iconLabel->setPixmap(ThemeManager::getAdaptiveIcon(iconPath, color).pixmap(
                iconLabel->size(), iconLabel->devicePixelRatioF()));
        };
        connect(ThemeManager::instance(), &ThemeManager::themeChanged, iconLabel, refreshIcon);
        refreshIcon();

        auto *iconVLayout = new QVBoxLayout();
        iconVLayout->addWidget(iconLabel);
        iconVLayout->addStretch();
        bodyLayout->addLayout(iconVLayout);
    }

    auto *contentVLayout = new QVBoxLayout();
    contentVLayout->setContentsMargins(0, 0, 0, 0);
    contentVLayout->setSpacing(14);

    m_textLabel = new QLabel(text, this);
    m_textLabel->setObjectName("dialog-text");
    m_textLabel->setTextFormat(Qt::PlainText);
    m_textLabel->setWordWrap(true);
    m_textLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_textLabel->setMinimumWidth(kMessageTextMinWidth);
    m_textLabel->setMaximumWidth(kMessageTextMaxWidth);
    m_textLabel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
    contentVLayout->addWidget(m_textLabel);

    if (!toggleText.trimmed().isEmpty()) {
        auto *toggleRow = new QWidget(this);
        toggleRow->setObjectName("dialog-option-row");
        auto *toggleLayout = new QHBoxLayout(toggleRow);
        toggleLayout->setContentsMargins(0, 0, 0, 0);
        toggleLayout->setSpacing(10);

        auto *toggleLabel = new QLabel(toggleText, toggleRow);
        toggleLabel->setObjectName("dialog-option-label");
        toggleLayout->addWidget(toggleLabel);

        auto *toggleSwitch = new ModernSwitch(toggleRow);
        toggleSwitch->setChecked(toggleChecked);
        connect(toggleSwitch, &ModernSwitch::toggled, this,
                [this](bool checked) { m_toggleChecked = checked; });
        toggleLayout->addWidget(toggleSwitch);
        toggleLayout->addStretch();

        contentVLayout->addWidget(toggleRow);
    }

    bodyLayout->addLayout(contentVLayout, 1);

    contentLayout()->addLayout(bodyLayout);
    contentLayout()->addSpacing(24); 

    auto *btnLayout = new QHBoxLayout();
    btnLayout->addStretch();
    btnLayout->setSpacing(12);

    
    if (!noText.isEmpty()) {
        auto *noBtn = new QPushButton(noText, this);
        noBtn->setObjectName("dialog-btn-cancel");
        noBtn->setCursor(Qt::PointingHandCursor);
        connect(noBtn, &QPushButton::clicked, this, [this]() {
            m_result = false;
            reject();
        });
        btnLayout->addWidget(noBtn);
    }

    auto *yesBtn = new QPushButton(yesText, this);
    yesBtn->setCursor(Qt::PointingHandCursor);
    yesBtn->setObjectName(yesType == Danger ? "dialog-btn-danger" : "dialog-btn-primary");
    connect(yesBtn, &QPushButton::clicked, this, [this]() {
        m_result = true;
        accept();
    });

    btnLayout->addWidget(yesBtn);

    contentLayout()->addLayout(btnLayout);

    updateTextLabelHeight();
    QTimer::singleShot(0, this, [this]() { updateTextLabelHeight(); });
}

void ModernMessageBox::showEvent(QShowEvent *event) {
    ModernDialogBase::showEvent(event);
    updateTextLabelHeight();
}

void ModernMessageBox::updateTextLabelHeight() {
    if (!m_textLabel) {
        return;
    }

    m_textLabel->ensurePolished();

    int targetWidth = m_textLabel->width();
    if (targetWidth <= 0) {
        targetWidth = m_textLabel->minimumWidth();
    }
    targetWidth = qBound(kMessageTextMinWidth, targetWidth, kMessageTextMaxWidth);

    
    
    const QMargins margins = m_textLabel->contentsMargins();
    const int padding = 2 * m_textLabel->margin();
    const int textWidth = qMax(1, targetWidth - margins.left() - margins.right() - padding);
    const int textHeight = m_textLabel->fontMetrics().boundingRect(
        QRect(0, 0, textWidth, 0), Qt::TextWordWrap | Qt::AlignLeft | Qt::AlignTop,
        m_textLabel->text()).height();
    const int targetHeight = textHeight + margins.top() + margins.bottom()
                             + padding + kMessageTextVerticalSlack;

    if (m_textLabel->minimumHeight() != targetHeight) {
        m_textLabel->setMinimumHeight(targetHeight);
    }
    m_textLabel->updateGeometry();
    if (!isVisible()) {
        adjustSize();
    }
}
