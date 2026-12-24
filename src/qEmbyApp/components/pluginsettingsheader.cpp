#include "pluginsettingsheader.h"

#include "elidedlabel.h"
#include "../managers/thememanager.h"
#include <QHBoxLayout>
#include <QPixmap>
#include <QTransform>
#include <QVBoxLayout>

PluginSettingsHeader::PluginSettingsHeader(const QString &title, const QString &description, const QString &status,
                                           const QString &iconPath, QWidget *control, QWidget *parent)
    : QToolButton(parent), m_iconPath(iconPath), m_icon(new QLabel(this)), m_arrow(new QLabel(this))
{
    setObjectName(QStringLiteral("PluginSettingsHeader"));
    setCheckable(true);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::PointingHandCursor);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setAccessibleName(title);
    setAccessibleDescription(description + QStringLiteral("\n") + status);
    setToolTip(description);

    auto *titleLabel = new ElidedLabel(this);
    titleLabel->setTextFormat(Qt::PlainText);
    titleLabel->setObjectName(QStringLiteral("SettingsCardTitle"));
    titleLabel->setFullText(title);
    auto *descriptionLabel = new ElidedLabel(this);
    descriptionLabel->setObjectName(QStringLiteral("SettingsCardDesc"));
    descriptionLabel->setFullText(description);
    descriptionLabel->setVisible(!description.isEmpty());
    auto *statusLabel = new QLabel(status, this);
    statusLabel->setObjectName(QStringLiteral("SettingsCardDesc"));

    auto *text = new QVBoxLayout;
    text->setSpacing(3);
    text->addWidget(titleLabel);
    text->addWidget(descriptionLabel);
    auto *row = new QHBoxLayout(this);
    row->setContentsMargins(14, 8, 14, 8);
    row->setSpacing(12);
    row->addWidget(m_icon);
    row->addLayout(text, 1);
    row->addWidget(statusLabel);
    if (control) row->addWidget(control);
    auto arrowPolicy = m_arrow->sizePolicy();
    arrowPolicy.setRetainSizeWhenHidden(true);
    m_arrow->setSizePolicy(arrowPolicy);
    row->addWidget(m_arrow);

    for (auto *label : findChildren<QLabel *>(QString(), Qt::FindDirectChildrenOnly))
        label->setAttribute(Qt::WA_TransparentForMouseEvents);

    connect(this, &QToolButton::toggled, this, &PluginSettingsHeader::updateIcons);
    connect(ThemeManager::instance(), &ThemeManager::themeChanged, this, &PluginSettingsHeader::updateIcons);
    updateIcons();
}

void PluginSettingsHeader::setExpandable(bool expandable)
{
    if (!expandable) setChecked(false);
    setCheckable(expandable);
    m_arrow->setVisible(expandable);
    setCursor(expandable ? Qt::PointingHandCursor : Qt::ArrowCursor);
    setFocusPolicy(expandable ? Qt::StrongFocus : Qt::NoFocus);
}

void PluginSettingsHeader::updateIcons()
{
    m_icon->setPixmap(ThemeManager::getAdaptiveIcon(m_iconPath).pixmap(18, 18));
    auto arrow = ThemeManager::getAdaptiveIcon(QStringLiteral(":/svg/dark/chevron-down.svg")).pixmap(14, 14);
    if (!isChecked()) {
        QTransform turn;
        turn.rotate(layoutDirection() == Qt::RightToLeft ? 90 : -90);
        arrow = arrow.transformed(turn);
    }
    m_arrow->setPixmap(arrow);
}
