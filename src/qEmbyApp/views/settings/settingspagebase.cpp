#include "settingspagebase.h"
#include <QLabel>
#include <QScrollArea>
#include <QScrollBar>

SettingsPageBase::SettingsPageBase(QEmbyCore* core, const QString& pageTitle, QWidget* parent)
    : QWidget(parent), m_core(core)
{
    auto *pageLayout = new QVBoxLayout(this);
    pageLayout->setContentsMargins(16, 16, 0, 16);
    pageLayout->setSpacing(16);
    m_headerLayout = new QVBoxLayout;
    m_headerLayout->setContentsMargins(16, 30, 16, 0);
    m_headerLayout->setSpacing(26);
    pageLayout->addLayout(m_headerLayout);
    if (!pageTitle.isEmpty()) {
        auto* titleLabel = new QLabel(pageTitle, this);
        titleLabel->setObjectName("SettingsPageTitle");
        auto *titleRow = new QHBoxLayout;
        titleRow->setSpacing(16);
        titleRow->addWidget(titleLabel);
        m_currentSection = new QLabel(this);
        m_currentSection->setObjectName("SettingsSubTitle");
        m_currentSection->hide();
        titleRow->addWidget(m_currentSection);
        titleRow->addStretch();
        m_headerLayout->addLayout(titleRow);
    }

    m_scrollArea = new QScrollArea(this);
    m_scrollArea->setObjectName("SettingsScrollArea");
    m_scrollArea->setWidgetResizable(true);
    m_scrollArea->setFrameShape(QFrame::NoFrame);
    m_scrollArea->viewport()->setAutoFillBackground(false);
    auto *content = new QWidget;
    m_mainLayout = new QVBoxLayout(content);
    
    m_mainLayout->setSizeConstraint(QLayout::SetMinimumSize);
    m_mainLayout->setContentsMargins(16, 0, 16, 40);
    m_mainLayout->setSpacing(16);
    m_scrollArea->setWidget(content);
    pageLayout->addWidget(m_scrollArea, 1);
    auto *bar = m_scrollArea->verticalScrollBar();
    connect(bar, &QScrollBar::valueChanged, this, &SettingsPageBase::updateSectionTitle);
    connect(bar, &QScrollBar::rangeChanged, this, &SettingsPageBase::updateSectionTitle);
}

void SettingsPageBase::addSectionTitle(const QString &title)
{
    auto *label = new QLabel(title, m_scrollArea->widget());
    label->setObjectName("SettingsSubTitle");
    m_mainLayout->addWidget(label);
    if (m_currentSection && m_sections.isEmpty()) {
        
        m_currentSection->setText(title);
        auto policy = m_currentSection->sizePolicy();
        policy.setRetainSizeWhenHidden(true);
        m_currentSection->setSizePolicy(policy);
    }
    m_sections.append(label);
}

void SettingsPageBase::updateSectionTitle()
{
    if (!m_currentSection || m_sections.isEmpty()) return;
    const int top = m_scrollArea->verticalScrollBar()->value();
    QString title;
    for (const auto *label : m_sections) {
        if (label->geometry().bottom() >= top) break;
        title = label->text();
    }
    if (!title.isEmpty() && m_currentSection->text() != title)
        m_currentSection->setText(title);
    m_currentSection->setVisible(!title.isEmpty());
}
