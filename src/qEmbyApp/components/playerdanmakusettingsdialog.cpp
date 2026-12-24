#include "playerdanmakusettingsdialog.h"

#include "danmakuoptionslider.h"
#include "moderntaginput.h"
#include "modernswitch.h"

#include <config/config_keys.h>
#include <config/configstore.h>

#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QSignalBlocker>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace
{
QLabel *createIconLabel(QWidget *parent, const QString &iconPath,
                        int boxSize = 28, int iconSize = 14)
{
    auto *iconLabel = new QLabel(parent);
    iconLabel->setObjectName("playerDanmakuTileIcon");
    iconLabel->setFixedSize(boxSize, boxSize);
    iconLabel->setAlignment(Qt::AlignCenter);
    iconLabel->setProperty("compactIcon", boxSize < 28);

    iconLabel->setPixmap(QIcon(iconPath).pixmap(QSize(iconSize, iconSize), iconLabel->devicePixelRatioF()));
    return iconLabel;
}
} 

PlayerDanmakuSettingsDialog::PlayerDanmakuSettingsDialog(QWidget *parent)
    : PlayerOverlayDialog(parent, true)
{
    setSurfaceObjectName("playerDanmakuSettingsDialog");
    setSurfacePreferredSize(QSize(620, 540));
    setTitle(tr("Danmaku Settings"));
    showAutoSaveHint();

    contentLayout()->setContentsMargins(16, 8, 16, 16);
    contentLayout()->setSpacing(10);

    m_liveReloadTimer = new QTimer(this);
    m_liveReloadTimer->setSingleShot(true);
    m_liveReloadTimer->setInterval(140);
    connect(m_liveReloadTimer, &QTimer::timeout, this, [this]() {
        emit liveReloadRequested();
        m_requiresReload = false;
    });

    auto bindSwitch =
        [this](ModernSwitch *control, const QString &configKey,
               const QVariant &defaultValue, bool affectsRender) {
            if (!control)
            {
                return;
            }

            auto *store = ConfigStore::instance();
            control->setChecked(store->get<bool>(configKey,
                                                 defaultValue.toBool()));

            connect(control, &ModernSwitch::toggled, this,
                    [this, store, configKey, affectsRender](bool checked) {
                        store->set(configKey, checked);
                        if (affectsRender)
                        {
                            m_requiresReload = true;
                            scheduleLiveReload();
                        }
                    });

            connect(store, &ConfigStore::valueChanged, control,
                    [control, configKey](const QString &key,
                                         const QVariant &newValue) {
                        if (key != configKey || !control)
                        {
                            return;
                        }

                        QSignalBlocker blocker(control);
                        control->setChecked(newValue.toBool());
                    });
        };

    auto bindTagInput =
        [this](ModernTagInput *control, const QString &configKey,
               bool affectsRender) {
            if (!control)
            {
                return;
            }

            auto *store = ConfigStore::instance();
            control->setPopupSurface(surfaceWidget());
            control->setPlaceholderText(tr("Add a keyword and press Enter"));
            control->setMaxPopupHeight(200);
            control->setValue(store->get<QString>(configKey));

            connect(control, &ModernTagInput::valueChanged, this,
                    [this, store, configKey, affectsRender](
                        const QString &value) {
                        store->set(configKey, value);
                        if (affectsRender)
                        {
                            m_requiresReload = true;
                            scheduleLiveReload();
                        }
                    });

            connect(store, &ConfigStore::valueChanged, control,
                    [control, configKey](const QString &key,
                                         const QVariant &newValue) {
                        if (key != configKey || !control)
                        {
                            return;
                        }

                        QSignalBlocker blocker(control);
                        control->setValue(newValue.toString());
                    });
        };

    auto createSwitchTile =
        [this, &bindSwitch](const QString &iconPath, const QString &title,
                            const QString &description, const QString &configKey,
                            const QVariant &defaultValue, bool affectsRender,
                            const QString &objectName) {
            const bool isCompactToggleTile =
                description.isEmpty() &&
                objectName == QLatin1String("playerDanmakuToggleTile");

            auto *tile = new QFrame(contentLayout()->parentWidget());
            tile->setObjectName(objectName);
            tile->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

            auto *layout = new QHBoxLayout(tile);
            layout->setContentsMargins(isCompactToggleTile ? 10 : 14,
                                       isCompactToggleTile ? 10 : 12,
                                       isCompactToggleTile ? 10 : 14,
                                       isCompactToggleTile ? 10 : 12);
            layout->setSpacing(isCompactToggleTile ? 8 : 12);

            layout->addWidget(createIconLabel(tile, iconPath,
                                                      isCompactToggleTile ? 22 : 28,
                                                      isCompactToggleTile ? 11 : 14),
                              0,
                              isCompactToggleTile ? Qt::AlignVCenter
                                                  : Qt::AlignTop);

            auto *textContainer = new QWidget(tile);
            textContainer->setSizePolicy(QSizePolicy::Expanding,
                                         QSizePolicy::Preferred);
            auto *textLayout = new QVBoxLayout(textContainer);
            textLayout->setContentsMargins(0, 0, 0, 0);
            textLayout->setSpacing(description.isEmpty() ? 0 : 3);

            auto *titleLabel = new QLabel(title, textContainer);
            titleLabel->setObjectName("playerDanmakuTileTitle");
            titleLabel->setWordWrap(!isCompactToggleTile);
            titleLabel->setAlignment(isCompactToggleTile ? Qt::AlignVCenter
                                                         : Qt::AlignLeft);
            textLayout->addWidget(titleLabel);

            if (!description.isEmpty())
            {
                auto *descLabel = new QLabel(description, textContainer);
                descLabel->setObjectName("playerDanmakuTileDesc");
                descLabel->setWordWrap(true);
                textLayout->addWidget(descLabel);
            }

            layout->addWidget(textContainer, 1);

            auto *control = new ModernSwitch(tile);
            bindSwitch(control, configKey, defaultValue, affectsRender);
            layout->addWidget(control, 0, Qt::AlignVCenter);

            return tile;
        };

    auto createSliderTile =
        [this](const QString &iconPath, const QString &title,
               DanmakuOptionUtils::SliderKind kind, const QString &configKey) {
            auto *tile = new QFrame(contentLayout()->parentWidget());
            tile->setObjectName("playerDanmakuSliderTile");
            tile->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

            auto *layout = new QVBoxLayout(tile);
            layout->setContentsMargins(14, 12, 14, 12);
            layout->setSpacing(8);

            auto *headerRow = new QHBoxLayout();
            headerRow->setContentsMargins(0, 0, 0, 0);
            headerRow->setSpacing(10);

            headerRow->addWidget(createIconLabel(tile, iconPath), 0,
                                 Qt::AlignTop);

            auto *titleLabel = new QLabel(title, tile);
            titleLabel->setObjectName("playerDanmakuTileTitle");
            titleLabel->setWordWrap(true);
            headerRow->addWidget(titleLabel, 1, Qt::AlignVCenter);

            auto *resetButton = createSettingResetButton(title, tile);
            headerRow->addWidget(resetButton, 0, Qt::AlignVCenter);
            layout->addLayout(headerRow);

            auto *control = new DanmakuOptionSlider(kind, configKey, tile);
            connect(resetButton, &QToolButton::clicked, control, &DanmakuOptionSlider::resetToDefault);
            control->setMinimumWidth(0);
            control->setMaximumWidth(QWIDGETSIZE_MAX);
            control->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            control->setCompactMode(true);
            control->setAdaptiveRangeLabelPlacementEnabled(true);
            connect(control, &DanmakuOptionSlider::valueChanged, this,
                    [this](int) {
                        m_requiresReload = true;
                        scheduleLiveReload();
                    });
            layout->addWidget(control);

            return tile;
        };

    auto createTagInputTile =
        [this, &bindTagInput](const QString &iconPath, const QString &title,
                              const QString &configKey) {
            auto *tile = new QFrame(contentLayout()->parentWidget());
            tile->setObjectName("playerDanmakuInputTile");
            tile->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

            auto *layout = new QHBoxLayout(tile);
            layout->setContentsMargins(10, 10, 10, 10);
            layout->setSpacing(8);

            layout->addWidget(createIconLabel(tile, iconPath, 22, 11), 0,
                              Qt::AlignVCenter);

            auto *titleLabel = new QLabel(title, tile);
            titleLabel->setObjectName("playerDanmakuTileTitle");
            titleLabel->setWordWrap(false);
            layout->addWidget(titleLabel, 0, Qt::AlignVCenter);

            auto *input = new ModernTagInput(tile);
            input->setMinimumWidth(100);
            input->setMaximumWidth(QWIDGETSIZE_MAX);
            input->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
            bindTagInput(input, configKey, true);
            layout->addWidget(input, 1, Qt::AlignVCenter);

            return tile;
        };

    m_sliderGrid = new QGridLayout();
    m_sliderGrid->setContentsMargins(0, 0, 0, 0);
    m_sliderGrid->setHorizontalSpacing(10);
    m_sliderGrid->setVerticalSpacing(10);
    m_sliderGrid->setColumnStretch(0, 1);
    m_sliderGrid->setColumnStretch(1, 1);
    m_sliderGrid->setColumnStretch(2, 1);

    m_sliderGrid->addWidget(
        createSliderTile(":/svg/dark/danmaku-opacity.svg",
                         tr("Danmaku Opacity"),
                         DanmakuOptionUtils::SliderKind::Opacity,
                         ConfigKeys::PlayerDanmakuOpacity),
        0, 0);
    m_sliderGrid->addWidget(
        createSliderTile(":/svg/dark/danmaku-size.svg", tr("Danmaku Size"),
                         DanmakuOptionUtils::SliderKind::FontScale,
                         ConfigKeys::PlayerDanmakuFontScale),
        0, 1);
    m_sliderGrid->addWidget(
        createSliderTile(":/svg/dark/danmaku-area.svg", tr("Display Area"),
                         DanmakuOptionUtils::SliderKind::Area,
                         ConfigKeys::PlayerDanmakuAreaPercent),
        0, 2);
    m_sliderGrid->addWidget(
        createSliderTile(":/svg/dark/danmaku-density.svg",
                         tr("Danmaku Density"),
                         DanmakuOptionUtils::SliderKind::Density,
                         ConfigKeys::PlayerDanmakuDensity),
        1, 0);
    m_sliderGrid->addWidget(
        createSliderTile(":/svg/dark/danmaku-speed.svg", tr("Danmaku Speed"),
                         DanmakuOptionUtils::SliderKind::SpeedScale,
                         ConfigKeys::PlayerDanmakuSpeedScale),
        1, 1);
    m_sliderGrid->addWidget(
        createSliderTile(":/svg/dark/danmaku-offset.svg", tr("Danmaku Offset"),
                         DanmakuOptionUtils::SliderKind::OffsetMs,
                         ConfigKeys::PlayerDanmakuOffsetMs),
        1, 2);
    m_sliderGrid->addWidget(
        createSliderTile(":/svg/dark/appearance-font-size.svg",
                         tr("Danmaku Font Weight"),
                         DanmakuOptionUtils::SliderKind::FontWeight,
                         ConfigKeys::PlayerDanmakuFontWeight),
        2, 0);
    m_sliderGrid->addWidget(
        createSliderTile(":/svg/dark/window-player.svg", tr("Danmaku Outline"),
                         DanmakuOptionUtils::SliderKind::OutlineSize,
                         ConfigKeys::PlayerDanmakuOutlineSize),
        2, 1);
    m_sliderGrid->addWidget(
        createSliderTile(":/svg/dark/direct-stream.svg", tr("Danmaku Shadow"),
                         DanmakuOptionUtils::SliderKind::ShadowOffset,
                         ConfigKeys::PlayerDanmakuShadowOffset),
        2, 2);
    contentLayout()->addLayout(m_sliderGrid);

    m_filterGrid = new QGridLayout();
    m_filterGrid->setContentsMargins(0, 0, 0, 0);
    m_filterGrid->setHorizontalSpacing(10);
    m_filterGrid->setVerticalSpacing(8);
    m_filterGrid->setColumnStretch(0, 1);
    m_filterGrid->setColumnStretch(1, 1);
    m_filterGrid->setColumnStretch(2, 1);

    m_filterGrid->addWidget(
        createSwitchTile(":/svg/dark/danmaku-hide-scroll.svg",
                         tr("Hide Scrolling Danmaku"), QString(),
                         ConfigKeys::PlayerDanmakuHideScroll, QVariant(false),
                         true, QStringLiteral("playerDanmakuToggleTile")),
        0, 0);
    m_filterGrid->addWidget(
        createSwitchTile(":/svg/dark/danmaku-hide-top.svg",
                         tr("Hide Top Danmaku"), QString(),
                         ConfigKeys::PlayerDanmakuHideTop, QVariant(false),
                         true, QStringLiteral("playerDanmakuToggleTile")),
        0, 1);
    m_filterGrid->addWidget(
        createSwitchTile(":/svg/dark/danmaku-hide-bottom.svg",
                         tr("Hide Bottom Danmaku"), QString(),
                         ConfigKeys::PlayerDanmakuHideBottom, QVariant(false),
                         true, QStringLiteral("playerDanmakuToggleTile")),
        0, 2);
    contentLayout()->addLayout(m_filterGrid);

    contentLayout()->addWidget(
        createTagInputTile(":/svg/dark/danmaku-blocked.svg",
                           tr("Blocked Keywords"),
                           ConfigKeys::PlayerDanmakuBlockedKeywords));

    contentLayout()->addStretch();
}

void PlayerDanmakuSettingsDialog::resizeEvent(QResizeEvent *event)
{
    PlayerOverlayDialog::resizeEvent(event);
    if (!m_sliderGrid || !m_filterGrid) return;

    const auto margins = contentLayout()->contentsMargins();
    const int available = surfaceWidget()->contentsRect().width() - margins.left() - margins.right()
                          - style()->pixelMetric(QStyle::PM_ScrollBarExtent);
    const int spacing = m_sliderGrid->horizontalSpacing();
    int tileWidth = 160;
    for (const auto *grid : {m_sliderGrid, m_filterGrid}) {
        for (int i = 0; i < grid->count(); ++i)
            tileWidth = qMax(tileWidth, grid->itemAt(i)->minimumSize().width());
    }
    const int columns = qBound(1, (available + spacing) / (tileWidth + spacing), 3);
    if (columns == m_columns) return;
    m_columns = columns;

    for (auto *grid : {m_sliderGrid, m_filterGrid}) {
        QList<QLayoutItem *> items;
        while (auto *item = grid->takeAt(0)) items.append(item);
        for (int column = 0; column < 3; ++column)
            grid->setColumnStretch(column, column < columns ? 1 : 0);
        for (int i = 0; i < items.size(); ++i)
            grid->addItem(items.at(i), i / columns, i % columns);
    }
}

bool PlayerDanmakuSettingsDialog::requiresReload() const
{
    return m_requiresReload;
}

void PlayerDanmakuSettingsDialog::scheduleLiveReload()
{
    if (m_liveReloadTimer)
    {
        m_liveReloadTimer->start();
    }
}
