#include "subtitleplaybacksettings.h"
#include "aisubtitleconfig.h"
#include "subtitlecolorpicker.h"
#include "../qEmbyApp/utils/playerfiledialogutils.h"

#include <QAbstractButton>
#include <QButtonGroup>
#include <QComboBox>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QIcon>
#include <QLabel>
#include <QPointer>
#include <QFont>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSlider>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>
#include <optional>
#include <utility>
#include <vector>

SubtitlePlaybackSettings::SubtitlePlaybackSettings(QWidget *parent, const QEmbyPluginSettings::Ui &ui, Actions actions,
                                                   Pages mode)
    : QWidget(parent), m_ui(ui), m_surface(parent), m_actions(std::move(actions)), m_appearance(SubtitleAppearance::load())
{
    auto *layout = new QVBoxLayout(this);
    setObjectName(QStringLiteral("playerPluginSettings"));
    layout->setContentsMargins(0, 0, 0, 0);
    if (mode != Pages::Playback) {
        layout->addWidget(mode == Pages::Appearance ? createDisplayPage() : createHistoryPage());
        return;
    }
    auto *pages = new QStackedWidget(this);
    pages->setObjectName(QStringLiteral("playerPluginPages"));
    pages->addWidget(createDisplayPage());
    pages->addWidget(createHistoryPage());
    m_titleActions = new QWidget(this);
    m_titleActions->setObjectName(QStringLiteral("playerPluginTabs"));
    auto *tabs = new QHBoxLayout(m_titleActions);
    tabs->setContentsMargins(0, 0, 0, 0);
    tabs->setSpacing(6);
    auto *group = new QButtonGroup(this);
    const QStringList labels{tr("Display"), tr("History")};
    const int savedTab = AiSubtitleConfig::get<int>(AiSubtitleConfig::PlaybackSettingsTab);
    const int initialTab = savedTab >= 0 && savedTab < pages->count() ? savedTab : 0;
    for (int i = 0; i < labels.size(); ++i) {
        auto *tab = m_ui.createButton(m_titleActions, labels.at(i));
        tab->setObjectName(QStringLiteral("playerPluginTab"));
        tab->setCheckable(true);
        tab->setChecked(i == initialTab);
        group->addButton(tab, i);
        tabs->addWidget(tab);
    }
    connect(group, &QButtonGroup::idClicked, pages, [this, pages](int index) {
        resetConfirmDelete();
        pages->setCurrentIndex(index);
        AiSubtitleConfig::set(AiSubtitleConfig::PlaybackSettingsTab, index);
    });
    pages->setCurrentIndex(initialTab);
    layout->addWidget(pages, 1);
}

void SubtitlePlaybackSettings::hideEvent(QHideEvent *event)
{
    resetConfirmDelete();
    QWidget::hideEvent(event);
    emit dismissed();
}

QWidget *SubtitlePlaybackSettings::createDisplayPage()
{
    auto *page = new QWidget(this);
    auto *form = new QGridLayout(page);
    form->setContentsMargins(0, 0, 0, 0);
    form->setHorizontalSpacing(7);
    form->setVerticalSpacing(5);
    form->setColumnStretch(1, 1);
    std::vector<std::function<void()>> readAppearance;

    struct Field {
        QWidget *control;
        QAbstractButton *reset;
    };
    const auto resettable = [this, page, &readAppearance](const QString &name, QWidget *control,
                                                          auto restore, auto modified) {
        auto *reset = m_ui.createPlayerSettingReset(name, page);
        connect(reset, &QAbstractButton::clicked, this, restore);
        const auto updateReset = [reset, modified] { reset->setEnabled(modified()); };
        updateReset();
        readAppearance.emplace_back(updateReset);
        return Field{control, reset};
    };
    const auto field = [this, resettable](const QString &name, QWidget *control, auto member) {
        return resettable(name, control, [this, member] {
            m_appearance.*member = SubtitleAppearance{}.*member;
            m_appearance.save();
        }, [this, member] {
            return m_appearance.*member != SubtitleAppearance{}.*member;
        });
    };
    const auto labelFor = [](const QString &text, QWidget *control, QWidget *parent) {
        auto *label = new QLabel(text, parent);
        label->setObjectName(QStringLiteral("playerInspectorLabel"));
        label->setBuddy(control);
        if (control->accessibleName().isEmpty()) control->setAccessibleName(text);
        return label;
    };
    const auto addSection = [page, form](const QString &name) {
        auto *title = new QLabel(name, page);
        title->setObjectName(QStringLiteral("playerInspectorHeading"));
        auto *rule = new QFrame(page);
        rule->setObjectName(QStringLiteral("playerInspectorRule"));
        rule->setFixedHeight(1);
        auto *line = new QHBoxLayout;
        line->setSpacing(10);
        line->addWidget(title);
        line->addWidget(rule, 1);
        form->addLayout(line, form->rowCount(), 0, 1, 3);
    };
    const auto fieldWithReset = [page, labelFor](Field field, const QString &caption = {}) {
        auto *group = new QWidget(page);
        auto *line = new QHBoxLayout(group);
        line->setContentsMargins(0, 0, 0, 0);
        line->setSpacing(4);
        if (!caption.isEmpty()) line->addWidget(labelFor(caption, field.control, group));
        const bool fixed = field.control->sizePolicy().horizontalPolicy() == QSizePolicy::Fixed;
        line->addWidget(field.control, fixed ? 0 : 1, Qt::AlignVCenter);
        line->addWidget(field.reset, 0, Qt::AlignVCenter);
        if (fixed) line->addStretch();
        return group;
    };
    const auto addRow = [page, form, labelFor, fieldWithReset](const QString &name, Field first,
                                              std::optional<Field> second = {}, const QString &secondLabel = {}) {
        const int row = form->rowCount();
        auto *label = labelFor(name, first.control, page);
        auto *primary = fieldWithReset(first);
        form->addWidget(label, row, 0, Qt::AlignVCenter);
        form->addWidget(primary, row, 1, 1, second ? 1 : 2);
        if (!second) return QList<QWidget *>{label, primary};
        auto *side = fieldWithReset(*second, secondLabel);
        form->addWidget(side, row, 2, Qt::AlignLeft | Qt::AlignVCenter);
        return QList<QWidget *>{label, primary, side};
    };
    const auto sliderField = [this, page, &readAppearance](const QString &name, int SubtitleAppearance::*member,
                                                           int minimum, int maximum, const QString &suffix = {}) {
        auto *row = new QWidget(page);
        row->setObjectName(QStringLiteral("SubtitleOptionSlider"));
        auto *slider = m_ui.createSlider(row);
        auto *value = new QLabel(row);
        value->setObjectName(QStringLiteral("SubtitleOptionSliderValue"));
        value->setAlignment(Qt::AlignCenter);
        value->setMinimumWidth(44);
        slider->setRange(minimum, maximum);
        slider->setValue(m_appearance.*member);
        slider->setAccessibleName(name);
        value->setText(QString::number(slider->value()) + suffix);
        row->setFocusProxy(slider);
        auto *line = new QHBoxLayout(row);
        line->setContentsMargins(0, 0, 0, 0);
        line->addWidget(slider, 1);
        line->addWidget(value);
        readAppearance.emplace_back([this, slider, value, member, suffix] {
            const QSignalBlocker blocker(slider);
            slider->setValue(m_appearance.*member);
            value->setText(QString::number(slider->value()) + suffix);
        });
        connect(slider, &QSlider::valueChanged, this, [this, value, member, suffix](int amount) {
            value->setText(QString::number(amount) + suffix);
            m_appearance.*member = amount;
            m_appearance.save();
        });
        return row;
    };
    const auto colorField = [this, page, &readAppearance](const QString &name, QColor SubtitleAppearance::*member) {
        auto *picker = new SubtitleColorPicker(m_ui, m_appearance.*member, page);
        picker->setAccessibleName(name);
        picker->focusProxy()->setAccessibleName(name);
        picker->focusProxy()->setToolTip(name);
        readAppearance.emplace_back([this, picker, member] {
            if (picker->color() != m_appearance.*member) picker->setColor(m_appearance.*member);
        });
        connect(picker, &SubtitleColorPicker::colorChanged, this, [this, member](const QColor &color) {
            m_appearance.*member = color;
            m_appearance.save();
        });
        return picker;
    };
    const auto bindToggle = [this, &readAppearance](QAbstractButton *toggle, const QString &name,
                                                    bool SubtitleAppearance::*member) {
        toggle->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        toggle->setAccessibleName(name);
        toggle->setChecked(m_appearance.*member);
        readAppearance.emplace_back([this, toggle, member] {
            const QSignalBlocker blocker(toggle);
            toggle->setChecked(m_appearance.*member);
        });
        connect(toggle, &QAbstractButton::toggled, this, [this, member](bool enabled) {
            m_appearance.*member = enabled;
            m_appearance.save();
        });
        return toggle;
    };
    const auto switchField = [this, page, bindToggle](const QString &name, bool SubtitleAppearance::*member) {
        return bindToggle(m_ui.createSwitch(page), name, member);
    };
    const auto fontStyleButton = [this, page, bindToggle](const QString &text, const QString &name,
                                                        bool SubtitleAppearance::*member) {
        auto *button = m_ui.createButton(page, text);
        button->setObjectName(QStringLiteral("playerPluginStyleToggle"));
        button->setCheckable(true);
        button->setToolTip(name);
        auto font = button->font();
        font.setBold(member == &SubtitleAppearance::bold);
        font.setItalic(member == &SubtitleAppearance::italic);
        button->setFont(font);
        return bindToggle(button, name, member);
    };
    const auto comboField = [this, page](const QString &name) {
        auto *combo = m_ui.createComboBox(page);
        combo->setObjectName(QStringLiteral("playerSubtitleFontCombo"));
        combo->setAccessibleName(name);
        m_ui.setComboPopupSurface(combo, m_surface);
        return combo;
    };
    auto *mode = comboField(tr("Display mode"));
    mode->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    mode->addItem(tr("Inside the video"), false);
    mode->addItem(tr("Floating window"), true);
    mode->setCurrentIndex(m_appearance.floating ? 1 : 0);
    auto *font = m_ui.createPlayerFontCombo(m_surface, tr("Auto"), tr("ABC · 中文字符"));
    if (font->findData(m_appearance.fontFamily) < 0) font->addItem(m_appearance.fontFamily, m_appearance.fontFamily);
    font->setCurrentIndex(font->findData(m_appearance.fontFamily));
    font->setAccessibleName(tr("Font"));
    readAppearance.emplace_back([this, font] {
        const QSignalBlocker blocker(font);
        if (font->findData(m_appearance.fontFamily) < 0) font->addItem(m_appearance.fontFamily, m_appearance.fontFamily);
        font->setCurrentIndex(font->findData(m_appearance.fontFamily));
    });
    connect(font, &QComboBox::currentIndexChanged, this, [this, font] {
        m_appearance.fontFamily = font->currentData().toString();
        m_appearance.save();
    });

    auto *alignment = comboField(tr("Horizontal alignment"));
    alignment->addItems({tr("Left"), tr("Center"), tr("Right")});
    alignment->setCurrentIndex(m_appearance.alignment);
    readAppearance.emplace_back([this, alignment] {
        const QSignalBlocker blocker(alignment);
        alignment->setCurrentIndex(m_appearance.alignment);
    });
    connect(alignment, &QComboBox::currentIndexChanged, this, [this](int index) {
        m_appearance.alignment = index;
        m_appearance.save();
    });

    addSection(tr("Appearance"));
    addRow(tr("Display mode"), resettable(tr("Display mode"), mode,
           [] { SubtitleAppearance::setFloatingMode(false); }, [this] { return m_appearance.floating; }),
           field(tr("Horizontal alignment"), alignment, &SubtitleAppearance::alignment), tr("Alignment"));
    const auto boldName = tr("Bold");
    const auto italicName = tr("Italic");
    auto *styles = new QHBoxLayout;
    styles->setSpacing(7);
    styles->addWidget(fontStyleButton(tr("B"), boldName, &SubtitleAppearance::bold), 0, Qt::AlignVCenter);
    styles->addWidget(fontStyleButton(tr("I"), italicName, &SubtitleAppearance::italic), 0, Qt::AlignVCenter);
    styles->addStretch();
    const int fontRow = form->rowCount();
    form->addWidget(labelFor(tr("Font"), font, page), fontRow, 0, Qt::AlignVCenter);
    form->addWidget(fieldWithReset(field(tr("Font"), font, &SubtitleAppearance::fontFamily)), fontRow, 1);
    form->addLayout(styles, fontRow, 2);
    const auto addColorSlider = [&](const QString &name, const QString &sliderName, int SubtitleAppearance::*number,
                                    int minimum, int maximum, const QString &colorName, QColor SubtitleAppearance::*color,
                                    const QString &suffix = {}) {
        return addRow(name, field(sliderName, sliderField(sliderName, number, minimum, maximum, suffix), number),
                      field(colorName, colorField(colorName, color), color));
    };
    addColorSlider(tr("Font size"), tr("Font size"), &SubtitleAppearance::size, 12, 96,
                   tr("Text color"), &SubtitleAppearance::textColor);
    addColorSlider(tr("Outline"), tr("Outline width"), &SubtitleAppearance::outline, 0, 8,
                   tr("Outline color"), &SubtitleAppearance::outlineColor);
    addColorSlider(tr("Shadow"), tr("Shadow offset"), &SubtitleAppearance::shadow, 0, 8,
                   tr("Shadow color"), &SubtitleAppearance::shadowColor);

    addSection(tr("Placement and window"));
    const auto positionName = tr("Video position from top");
    auto *position = sliderField(positionName, &SubtitleAppearance::vertical, 5, 95, QStringLiteral("%"));
    const auto videoRow = addRow(positionName, field(positionName, position, &SubtitleAppearance::vertical));
    auto floatingRows = addColorSlider(tr("Floating background"), tr("Floating background opacity"),
        &SubtitleAppearance::backgroundOpacity, 0, 100, tr("Floating background color"),
        &SubtitleAppearance::backgroundColor, QStringLiteral("%"));
    const auto pinnedName = tr("Keep the floating window on top");
    const auto lockedName = tr("Lock the floating window and pass clicks through");
    auto *pinned = switchField(pinnedName, &SubtitleAppearance::pinned);
    auto *locked = switchField(lockedName, &SubtitleAppearance::locked);
    auto *pinnedLabel = labelFor(pinnedName, pinned, page);
    auto *windowSwitches = new QWidget(page);
    auto *switches = new QHBoxLayout(windowSwitches);
    switches->setContentsMargins(0, 0, 0, 0);
    switches->setSpacing(6);
    switches->addWidget(pinned);
    switches->addSpacing(12);
    switches->addWidget(labelFor(tr("Lock and pass clicks through"), locked, windowSwitches));
    switches->addWidget(locked);
    switches->addStretch();
    const int switchesRow = form->rowCount();
    form->addWidget(pinnedLabel, switchesRow, 0, Qt::AlignVCenter);
    form->addWidget(windowSwitches, switchesRow, 1, 1, 2);
    floatingRows.append(pinnedLabel);
    floatingRows.append(windowSwitches);

    auto *preview = m_ui.createButton(page, tr("Preview subtitle appearance"));
    auto *reset = m_ui.createButton(page, tr("Restore default appearance"));
    auto *actions = new QHBoxLayout;
    actions->setSpacing(8);
    actions->addStretch();
    actions->addWidget(reset);
    actions->addWidget(preview);
    form->addLayout(actions, form->rowCount(), 0, 1, 3);
    connect(preview, &QPushButton::clicked, this, m_actions.preview);
    connect(reset, &QPushButton::clicked, this, [this] {
        SubtitleAppearance defaults;
        defaults.floating = m_appearance.floating;
        defaults.save();
    });

    const auto refreshModeControls = [=, this] {
        for (auto *widget : videoRow) widget->setEnabled(!m_appearance.floating);
        for (auto *widget : floatingRows) widget->setEnabled(m_appearance.floating);
    };
    connect(mode, &QComboBox::currentIndexChanged, this, [mode](int index) {
        if (index >= 0) SubtitleAppearance::setFloatingMode(mode->itemData(index).toBool());
    });
    AiSubtitleConfig::storage().observe(page,
            [this, mode, refreshModeControls, readAppearance = std::move(readAppearance)](const QString &key) {
        if (key != AiSubtitleConfig::SubtitleAppearance) return;
        m_appearance = SubtitleAppearance::load();
        const QSignalBlocker blocker(mode);
        mode->setCurrentIndex(m_appearance.floating ? 1 : 0);
        for (const auto &read : readAppearance) read();
        refreshModeControls();
    });
    refreshModeControls();
    return page;
}

QWidget *SubtitlePlaybackSettings::createHistoryPage()
{
    auto *page = new QWidget(this);
    auto *layout = new QVBoxLayout(page);
    layout->setContentsMargins(0, 0, 0, 0);
    auto *header = new QHBoxLayout;
    header->setSpacing(10);
    m_title = m_ui.createLabel(page, true);
    m_title->setObjectName(QStringLiteral("playerInspectorLabel"));
    auto *policyLabel = new QLabel(tr("Regenerate on each new playback"), page);
    policyLabel->setObjectName(QStringLiteral("playerInspectorLabel"));
    auto *regenerate = m_ui.createSwitch(page);
    regenerate->setAccessibleName(policyLabel->text());
    policyLabel->setBuddy(regenerate);
    regenerate->setChecked(AiSubtitleConfig::get<bool>(AiSubtitleConfig::RegenerateOnPlayback));
    regenerate->setToolTip(tr("Applies to the next playback. Seeking still reuses subtitles generated during that playback."));
    AiSubtitleConfig::storage().observe(page, [regenerate](const QString &key) {
        if (key != AiSubtitleConfig::RegenerateOnPlayback) return;
        const bool enabled = AiSubtitleConfig::get<bool>(key);
        const QSignalBlocker blocker(regenerate);
        regenerate->setChecked(enabled);
    });
    connect(regenerate, &QAbstractButton::toggled, this, [](bool enabled) {
        AiSubtitleConfig::set(AiSubtitleConfig::RegenerateOnPlayback, enabled);
    });
    header->addWidget(m_title, 1, Qt::AlignVCenter);
    header->addWidget(policyLabel, 0, Qt::AlignVCenter);
    header->addWidget(regenerate, 0, Qt::AlignVCenter);
    layout->addLayout(header);
    m_ranges = new QTreeWidget(page);
    m_ranges->setObjectName(QStringLiteral("playerPluginHistory"));
    m_ranges->setColumnCount(3);
    m_ranges->setHeaderLabels({tr("Time range"), tr("Subtitle configuration"), QString()});
    m_ranges->setRootIsDecorated(false);
    m_ranges->setIndentation(0);
    m_ranges->setUniformRowHeights(true);
    m_ranges->viewport()->setAutoFillBackground(false);
    m_ranges->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_ranges->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_ranges->header()->setHighlightSections(false);
    m_ranges->header()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    m_ranges->header()->setStretchLastSection(false);
    m_ranges->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_ranges->header()->setSectionResizeMode(1, QHeaderView::Stretch);
    m_ranges->header()->setSectionResizeMode(2, QHeaderView::Fixed);
    m_ranges->header()->resizeSection(2, 38);
    layout->addWidget(m_ranges, 1);

    m_confirmDeleteTimer = new QTimer(this);
    m_confirmDeleteTimer->setSingleShot(true);
    connect(m_confirmDeleteTimer, &QTimer::timeout, this, &SubtitlePlaybackSettings::resetConfirmDelete);

    auto *actions = new QHBoxLayout;
    if (m_actions.regenerate) {
        m_regenerate = m_ui.createButton(page, tr("Regenerate current interval"));
        actions->addWidget(m_regenerate);
        connect(m_regenerate, &QPushButton::clicked, this, [this] {
            if (!m_actions.regenerate()) reportFailure();
        });
    }
    m_remove = m_ui.createButton(page, tr("Delete selected"));
    actions->addWidget(m_remove);
    if (m_actions.exportSrt) {
        m_export = m_ui.createButton(page, tr("Export subtitles"));
        actions->addWidget(m_export);
        connect(m_export, &QPushButton::clicked, this, &SubtitlePlaybackSettings::exportSelected);
    }
    m_clear = m_ui.createButton(page, tr("Clear history"));
    actions->addWidget(m_clear);
    layout->addLayout(actions);
    connect(m_ranges, &QTreeWidget::itemSelectionChanged, this, &SubtitlePlaybackSettings::updateHistoryActions);
    connect(m_remove, &QPushButton::clicked, this, &SubtitlePlaybackSettings::removeSelected);
    connect(m_clear, &QPushButton::clicked, this, &SubtitlePlaybackSettings::clearHistory);
    return page;
}

void SubtitlePlaybackSettings::refreshHistory(const QString &title, const QList<SubtitleHistory::Range> &ranges,
                                               bool canRegenerate)
{
    m_mediaTitle = title;
    m_ui.setLabelText(m_title, title);
    const auto timestamp = [](double seconds) {
        const auto value = qRound64(seconds * 1000.0);
        return QStringLiteral("%1:%2:%3.%4").arg(value / 3600000, 2, 10, QLatin1Char('0'))
            .arg(value / 60000 % 60, 2, 10, QLatin1Char('0')).arg(value / 1000 % 60, 2, 10, QLatin1Char('0'))
            .arg(value % 1000, 3, 10, QLatin1Char('0'));
    };
    QList<QVariantList> selectedKeys;
    for (const auto *item : m_ranges->selectedItems()) {
        const auto data = item->data(0, Qt::UserRole).toList();
        if (data.size() == 3) selectedKeys.append(data);
    }
    resetConfirmDelete();
    m_ranges->clear();
    for (const auto &range : ranges) {
        auto *item = new QTreeWidgetItem(m_ranges, {
            tr("%1 – %2").arg(timestamp(range.start), timestamp(range.end)), range.label, QString()});
        const QVariant data = QVariantList{range.track, range.start, range.end};
        item->setData(0, Qt::UserRole, data);
        for (const auto &key : std::as_const(selectedKeys)) {
            if (key.at(0).toString() == range.track && qAbs(key.at(1).toDouble() - range.start) < 0.001) {
                item->setSelected(true);
                break;
            }
        }
        auto *cell = new QWidget(m_ranges);
        cell->setAttribute(Qt::WA_TranslucentBackground);
        auto *cellLayout = new QHBoxLayout(cell);
        cellLayout->setContentsMargins(0, 0, 4, 0);
        cellLayout->setAlignment(Qt::AlignCenter);
        auto *deleteButton = new QToolButton(cell);
        deleteButton->setObjectName(QStringLiteral("playerPluginHistoryDelete"));
        deleteButton->setIcon(QIcon(QStringLiteral(":/svg/dark/delete.svg")));
        deleteButton->setIconSize(QSize(14, 14));
        deleteButton->setFixedSize(24, 24);
        deleteButton->setCursor(Qt::PointingHandCursor);
        deleteButton->setToolTip(tr("Delete"));
        deleteButton->setAccessibleName(tr("Delete"));
        connect(deleteButton, &QToolButton::clicked, this, [this, deleteButton, range] {
            if (m_confirmDeleteButton == deleteButton) {
                resetConfirmDelete();
                if (!m_actions.remove({range})) reportFailure();
                return;
            }
            resetConfirmDelete();
            m_confirmDeleteButton = deleteButton;
            deleteButton->setProperty("confirming", true);
            deleteButton->style()->unpolish(deleteButton);
            deleteButton->style()->polish(deleteButton);
            deleteButton->setIcon(QIcon(QStringLiteral(":/svg/dark/check.svg")));
            deleteButton->setToolTip(tr("Click again to confirm deletion"));
            deleteButton->setAccessibleName(tr("Confirm delete"));
            if (m_confirmDeleteTimer) m_confirmDeleteTimer->start(3000);
        });
        cellLayout->addWidget(deleteButton);
        m_ranges->setItemWidget(item, 2, cell);
    }
    if (m_regenerate) m_regenerate->setEnabled(canRegenerate);
    m_clear->setEnabled(!ranges.isEmpty());
    updateHistoryActions();
}

QList<SubtitleHistory::Range> SubtitlePlaybackSettings::selectedRanges() const
{
    QList<SubtitleHistory::Range> result;
    if (!m_ranges) return result;
    for (const auto *item : m_ranges->selectedItems()) {
        const auto data = item->data(0, Qt::UserRole).toList();
        if (data.size() != 3) continue;
        result.append({data.at(0).toString(), item->text(1), data.at(1).toDouble(), data.at(2).toDouble()});
    }
    return result;
}

void SubtitlePlaybackSettings::removeSelected()
{
    const auto ranges = selectedRanges();
    if (ranges.isEmpty()) return;
    resetConfirmDelete();
    const QString message = ranges.size() == 1
        ? tr("Delete the saved subtitles for the selected interval?")
        : tr("Delete the saved subtitles for the %1 selected intervals?").arg(ranges.size());
    const QPointer<SubtitlePlaybackSettings> guard(this);
    if (m_ui.confirmDeletion(this, tr("Delete generated subtitles"), message, tr("Delete"), tr("Cancel")) &&
        guard && isVisible() && !m_actions.remove(ranges)) {
        reportFailure();
    }
}

void SubtitlePlaybackSettings::exportSelected()
{
    if (!m_actions.exportSrt) return;
    const auto ranges = selectedRanges();
    if (ranges.isEmpty()) return;
    const QString srt = m_actions.exportSrt(ranges);
    if (srt.isEmpty()) {
        m_ui.showMessage(tr("No subtitle cues found in the selected intervals."), 3500);
        return;
    }
    QString baseName = m_mediaTitle.trimmed();
    baseName.replace(QRegularExpression(QStringLiteral(R"([\\/:*?"<>|]+)")), QStringLiteral("_"));
    if (baseName.isEmpty()) baseName = QStringLiteral("ai-subtitles");
    const QPointer<SubtitlePlaybackSettings> guard(this);
    const QString path = PlayerFileDialogUtils::selectFiles(
        this, PlayerFileDialogUtils::Action::Save, tr("Export Offline Subtitles"),
        baseName + QStringLiteral(".srt"), tr("SubRip Subtitle (*.srt);;All Files (*)")).value(0);
    if (!guard || path.isEmpty()) return;
    QSaveFile file(path);
    const QByteArray bytes = srt.toUtf8();
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        m_ui.showMessage(tr("Could not export the subtitle file."), 3500);
        return;
    }
    m_ui.showMessage(tr("Subtitles exported."), 3000);
}

void SubtitlePlaybackSettings::clearHistory()
{
    resetConfirmDelete();
    const QPointer<SubtitlePlaybackSettings> guard(this);
    if (m_ui.confirmDeletion(this, tr("Delete generated subtitles"), tr("Delete all saved generated subtitles for this media?"),
                             tr("Delete"), tr("Cancel")) && guard && isVisible() && !m_actions.clear()) reportFailure();
}

void SubtitlePlaybackSettings::resetConfirmDelete()
{
    if (m_confirmDeleteTimer) m_confirmDeleteTimer->stop();
    if (!m_confirmDeleteButton) return;
    auto *button = m_confirmDeleteButton.data();
    m_confirmDeleteButton.clear();
    button->setProperty("confirming", false);
    button->style()->unpolish(button);
    button->style()->polish(button);
    button->setIcon(QIcon(QStringLiteral(":/svg/dark/delete.svg")));
    button->setToolTip(tr("Delete"));
    button->setAccessibleName(tr("Delete"));
}

void SubtitlePlaybackSettings::updateHistoryActions()
{
    const bool hasSelection = m_ranges && !m_ranges->selectedItems().isEmpty();
    if (m_remove) m_remove->setEnabled(hasSelection);
    if (m_export) m_export->setEnabled(hasSelection);
}

void SubtitlePlaybackSettings::reportFailure()
{
    m_ui.showMessage(tr("Could not complete the subtitle history action."), 3500);
}
