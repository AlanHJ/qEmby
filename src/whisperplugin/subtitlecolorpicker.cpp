#include "subtitlecolorpicker.h"
#include "../plugins/pluginsettingsapi.h"

#include <QGridLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QVBoxLayout>
#include <QWidgetAction>

SubtitleColorPicker::SubtitleColorPicker(const QEmbyPluginSettings::Ui &ui, const QColor &color, QWidget *parent,
                                         bool compact)
    : QWidget(parent), m_compact(compact), m_button(ui.createButton(this, {})), m_menu(new QMenu(this))
{
    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_button->setObjectName(QStringLiteral("playerPluginColorControl"));
    m_button->setIconSize(QSize(16, 16));
    if (!m_compact) m_button->setMinimumWidth(120);
    m_button->setToolTip(tr("Choose a color"));
    m_button->setAccessibleDescription(m_button->toolTip());
    setFocusProxy(m_button);
    layout->addWidget(m_button);

    m_menu->setObjectName(QStringLiteral("playerPluginColorMenu"));
    connect(m_menu, &QMenu::aboutToShow, this, [this] { emit popupVisibilityChanged(true); });
    connect(m_menu, &QMenu::aboutToHide, this, [this] { emit popupVisibilityChanged(false); });
    auto *panel = new QWidget(m_menu);
    auto *body = new QVBoxLayout(panel);
    body->setContentsMargins(10, 10, 10, 10);
    body->setSpacing(8);
    auto *grid = new QGridLayout;
    grid->setSpacing(4);
    const QStringList colors{QStringLiteral("#FFFFFF"), QStringLiteral("#E2E8F0"), QStringLiteral("#94A3B8"),
        QStringLiteral("#475569"), QStringLiteral("#1E293B"), QStringLiteral("#000000"),
        QStringLiteral("#F87171"), QStringLiteral("#FB923C"), QStringLiteral("#FACC15"),
        QStringLiteral("#4ADE80"), QStringLiteral("#2DD4BF"), QStringLiteral("#60A5FA"),
        QStringLiteral("#FCA5A5"), QStringLiteral("#FDBA74"), QStringLiteral("#FDE68A"),
        QStringLiteral("#A7F3D0"), QStringLiteral("#C4B5FD"), QStringLiteral("#F9A8D4")};
    for (int i = 0; i < colors.size(); ++i) {
        const QColor preset(colors.at(i));
        auto *button = ui.createButton(panel, {});
        button->setObjectName(QStringLiteral("playerPluginPaletteSwatch"));
        button->setFixedSize(28, 28);
        button->setIconSize(QSize(18, 18));
        button->setCheckable(true);
        button->setProperty("presetColor", QVariant::fromValue(preset));
        button->setIcon(swatch(preset));
        button->setToolTip(preset.name().toUpper());
        button->setAccessibleName(button->toolTip());
        connect(button, &QPushButton::clicked, this, [this, preset] { commit(preset); });
        m_presets.append(button);
        grid->addWidget(button, i / 6, i % 6);
    }
    body->addLayout(grid);

    auto *fields = new QHBoxLayout;
    auto *label = new QLabel(tr("Hex"), panel);
    m_hex = new QLineEdit(panel);
    m_hex->setMaxLength(7);
    m_hex->setValidator(new QRegularExpressionValidator(QRegularExpression(QStringLiteral("#[0-9A-Fa-f]{6}")), m_hex));
    label->setBuddy(m_hex);
    auto *apply = ui.createButton(panel, tr("Apply"));
    fields->addWidget(label);
    fields->addWidget(m_hex, 1);
    fields->addWidget(apply);
    body->addLayout(fields);

    auto *action = new QWidgetAction(m_menu);
    action->setDefaultWidget(panel);
    m_menu->addAction(action);
    connect(m_hex, &QLineEdit::textChanged, apply, [this, apply] { apply->setEnabled(m_hex->hasAcceptableInput()); });
    const auto applyHex = [this] {
        if (m_hex->hasAcceptableInput()) commit(QColor(m_hex->text()));
    };
    connect(apply, &QPushButton::clicked, this, applyHex);
    connect(m_hex, &QLineEdit::returnPressed, this, applyHex);
    connect(m_button, &QPushButton::clicked, this, [this] {
        m_hex->setText(m_color.name().toUpper());
        m_menu->popup(m_button->mapToGlobal(QPoint(0, m_button->height() + 4)));
    });
    setColor(color);
}

QIcon SubtitleColorPicker::swatch(const QColor &color)
{
    QPixmap pixmap(20, 20);
    pixmap.fill(Qt::transparent);
    QPainter painter(&pixmap);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor(186, 207, 234, 110), 1.0));
    painter.setBrush(color);
    painter.drawRoundedRect(QRectF(1.5, 1.5, 17, 17), 5, 5);
    return QIcon(pixmap);
}

void SubtitleColorPicker::setColor(const QColor &color)
{
    m_color = color;
    if (!m_compact) m_button->setText(color.name().toUpper());
    m_button->setIcon(swatch(color));
    m_hex->setText(color.name().toUpper());
    for (auto *preset : m_presets) preset->setChecked(preset->property("presetColor").value<QColor>() == color);
}

void SubtitleColorPicker::commit(const QColor &color)
{
    if (!color.isValid()) return;
    const bool changed = color != m_color;
    setColor(color);
    m_menu->hide();
    if (changed) emit colorChanged(color);
}

void SubtitleColorPicker::closePopup()
{
    m_menu->hide();
}
