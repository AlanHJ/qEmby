#include "anime4ksettings.h"

#include "../plugins/pluginsettingsapi.h"
#include "../qEmbyApp/components/discreteslider.h"
#include "../qEmbyApp/components/shaderlistwidget.h"
#include "../qEmbyApp/utils/playerfiledialogutils.h"
#include "../qEmbyApp/utils/windowutils.h"

#include <QAbstractButton>
#include <QAction>
#include <QDebug>
#include <QEvent>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QPointer>
#include <QScopedValueRollback>
#include <QSet>
#include <QShortcut>
#include <QShowEvent>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStyle>
#include <QToolButton>
#include <QVBoxLayout>

using Preset = Anime4KShaderManager::Preset;

Anime4KSettings::Anime4KSettings(QWidget *parent, const QEmbyPluginSettings::Ui &ui)
    : QWidget(parent), m_ui(ui), m_shaders(ui.storage),
      m_preset(new DiscreteSlider({presetName(Preset::Automatic), presetName(Preset::Fast),
                                   presetName(Preset::Balanced), presetName(Preset::Quality),
                                   presetName(Preset::Custom)}, this)),
      m_animationOnly(ui.createSwitch(this)), m_search(new QLineEdit(this)),
      m_catalog(new ShaderListWidget(ShaderListWidget::Mode::Library, this)),
      m_chain(new ShaderListWidget(ShaderListWidget::Mode::Chain, this)), m_import(new QToolButton(this)),
      m_chainTitle(new QLabel(this)), m_chainHint(new QLabel(tr("Drop to add. Drag to reorder."), this)),
      m_chainAction(ui.createPlayerSettingReset(tr("Shader Chain"), this)),
      m_pages(new QStackedWidget(this)), m_adaptiveTitle(new QLabel(tr("Adaptive Quality"), this))
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(8);

    layout->addWidget(ui.createCard(this, QStringLiteral(":/svg/dark/anime4k-animation.svg"),
                                   tr("Only Apply to Animation"), {}, m_animationOnly, {}, {}));
    const auto presetTitle = tr("Anime4K Preset");
    m_preset->setAccessibleName(presetTitle);
    layout->addWidget(ui.createCard(this, QStringLiteral(":/svg/dark/anime4k-preset.svg"),
                                   presetTitle, {}, m_preset, {}, {}));

    auto *editor = new QFrame(this);
    editor->setObjectName(QStringLiteral("settingsEditorPanel"));
    auto *editorLayout = new QGridLayout(editor);
    editorLayout->setContentsMargins(14, 12, 14, 12);
    editorLayout->setHorizontalSpacing(14);
    editorLayout->setVerticalSpacing(8);
    editorLayout->setColumnStretch(0, 1);
    editorLayout->setColumnStretch(1, 1);

    auto *libraryTitle = new QLabel(tr("Shader Library"), editor);
    libraryTitle->setObjectName(QStringLiteral("SettingsCardTitle"));
    m_chainTitle->setObjectName(QStringLiteral("SettingsCardTitle"));
    editorLayout->addWidget(libraryTitle, 0, 0);
    editorLayout->addWidget(m_chainTitle, 0, 1);

    m_search->setObjectName(QStringLiteral("shaderLibrarySearch"));
    m_search->setPlaceholderText(tr("Search shaders"));
    m_search->setAccessibleName(m_search->placeholderText());
    m_search->setClearButtonEnabled(true);
    m_searchIcon = m_search->addAction(QIcon(), QLineEdit::LeadingPosition);

    m_import->setObjectName(QStringLiteral("shaderImportButton"));
    m_import->setIconSize(QSize(18, 18));
    m_import->setCursor(Qt::PointingHandCursor);
    m_import->setFocusPolicy(Qt::StrongFocus);
    m_import->setAccessibleName(tr("Import Shader"));
    m_import->setToolTip(tr("Import Shader"));
    auto *libraryTools = new QHBoxLayout;
    libraryTools->setSpacing(6);
    libraryTools->addWidget(m_search, 1);
    libraryTools->addWidget(m_import);
    editorLayout->addLayout(libraryTools, 1, 0);

    m_chainHint->setObjectName(QStringLiteral("settingsEditorHint"));
    m_chainHint->setWordWrap(true);
    m_clearConfirmationTimer.setSingleShot(true);
    m_clearConfirmationTimer.setInterval(5000);
    m_clearConfirmationTimer.setTimerType(Qt::PreciseTimer);
    connect(&m_clearConfirmationTimer, &QTimer::timeout, this, &Anime4KSettings::updateChainAction);
    m_chainAction->installEventFilter(this);
    auto *chainTools = new QHBoxLayout;
    chainTools->setSpacing(6);
    chainTools->addWidget(m_chainHint, 1);
    chainTools->addWidget(m_chainAction, 0, Qt::AlignVCenter);
    editorLayout->addLayout(chainTools, 1, 1);

    m_catalog->setAccessibleName(libraryTitle->text());
    m_catalog->setAccessibleDescription(tr("Select shaders and drag them into the chain."));
    m_catalog->setPlaceholderText(tr("No shaders found"));
    m_catalog->setActionDescriptions(tr("Delete Imported Shader"), tr("Confirm deletion"), tr("Confirm deletion of %1 shaders"));
    m_chain->setAccessibleDescription(m_chainHint->text());
    m_chain->setPlaceholderText(tr("Drop shaders here"));
    m_chain->setActionDescriptions(tr("Remove from Chain"), tr("Confirm removal"), tr("Confirm removal of %1 shaders"));
    m_chain->setDropSource(m_catalog);
    editorLayout->addWidget(m_catalog, 2, 0);
    editorLayout->addWidget(m_chain, 2, 1);
    layout->addWidget(m_pages);
    m_pages->addWidget(editor);

    auto *adaptive = new QFrame(m_pages);
    adaptive->setObjectName(QStringLiteral("settingsEditorPanel"));
    auto *tiers = new QGridLayout(adaptive);
    tiers->setContentsMargins(14, 12, 14, 12);
    tiers->setHorizontalSpacing(14);
    tiers->setVerticalSpacing(8);
    tiers->setColumnStretch(1, 1);
    m_adaptiveTitle->setObjectName(QStringLiteral("SettingsCardTitle"));
    tiers->addWidget(m_adaptiveTitle, 0, 0, 1, 2);
    auto *hint = new QLabel(tr("Playback starts with the lightweight filter. Anime4K adjusts quality based on rendering time, frame rate and dropped frames."), adaptive);
    hint->setObjectName(QStringLiteral("settingsEditorHint"));
    hint->setWordWrap(true);
    tiers->addWidget(hint, 1, 0, 1, 2);
    reloadCatalog({});
    for (const auto tier : {Preset::Automatic, Preset::Fast, Preset::Balanced, Preset::Quality}) {
        const auto name = tier == Preset::Automatic ? tr("Lightweight") : presetName(tier);
        m_tierNames.append(name);
        auto *title = new QLabel(name, adaptive);
        title->setObjectName(QStringLiteral("SettingsCardTitle"));
        QStringList shaders;
        const auto chain = m_shaders.defaultChain(tier);
        for (const auto &id : chain.ids) shaders.append(shaderLabel(m_catalogEntries.value(id)));
        auto *description = new QLabel(shaders.join(tr(" → ")), adaptive);
        description->setObjectName(QStringLiteral("settingsEditorHint"));
        description->setWordWrap(true);
        tiers->addWidget(title, 2 + tier, 0);
        tiers->addWidget(description, 2 + tier, 1);
    }
    m_pages->addWidget(adaptive);

    connect(m_preset, &QSlider::valueChanged, this, [this](int value) {
        auto settings = m_shaders.settings();
        settings.preset = static_cast<Preset>(value);
        m_shaders.save(settings);
    });
    connect(m_animationOnly, &QAbstractButton::toggled, this, [this](bool enabled) {
        auto settings = m_shaders.settings();
        settings.animationOnly = enabled;
        m_shaders.save(settings);
    });
    connect(m_chain, &QListWidget::itemChanged, this, &Anime4KSettings::saveChain);
    connect(m_chain, &ShaderListWidget::orderChanged, this, &Anime4KSettings::saveChain);
    connect(m_chain, &ShaderListWidget::shadersDropped, this, &Anime4KSettings::insertShaders);
    connect(m_chain, &ShaderListWidget::removeRequested, this, &Anime4KSettings::removeChainShaders);
    connect(m_catalog, &ShaderListWidget::removeRequested, this, &Anime4KSettings::deleteImportedShaders);
    connect(m_search, &QLineEdit::textChanged, this, &Anime4KSettings::filterCatalog);
    connect(m_import, &QToolButton::clicked, this, &Anime4KSettings::importShaders);
    connect(m_chainAction, &QAbstractButton::clicked, this, &Anime4KSettings::applyChainAction);

    auto *addSelected = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Right), m_catalog);
    addSelected->setContext(Qt::WidgetShortcut);
    connect(addSelected, &QShortcut::activated, this, [this] {
        insertShaders(m_catalog->selectedShaderIds(), m_chain->count());
    });

    ui.onThemeChanged(this, [](void *settings) {
        static_cast<Anime4KSettings *>(settings)->updateEditorIcons();
    }, this);
    updateEditorIcons();
    ui.storage.observe(this, [this](const QString &key) {
        if (!m_saving && key == Anime4KShaderManager::settingsKey()) reload();
    });
    reload();
}

void Anime4KSettings::setAdaptiveTier(int tier)
{
    const auto name = m_tierNames.value(tier);
    m_adaptiveTitle->setText(name.isEmpty() ? tr("Adaptive Quality") : tr("Adaptive Quality · Current tier: %1").arg(name));
}

QString Anime4KSettings::presetName(Preset preset)
{
    switch (preset) {
    case Preset::Automatic: return tr("Automatic");
    case Preset::Fast: return tr("Fast");
    case Preset::Balanced: return tr("Balanced");
    case Preset::Quality: return tr("Quality");
    case Preset::Custom: return tr("Custom");
    }
    return {};
}

bool Anime4KSettings::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_chainAction && m_clearConfirmationTimer.isActive()) {
        if (event->type() == QEvent::MouseButtonDblClick) return true;
        if (event->type() == QEvent::FocusOut || event->type() == QEvent::Hide) {
            m_clearConfirmationTimer.stop();
            updateChainAction();
        }
    }
    return QWidget::eventFilter(watched, event);
}

void Anime4KSettings::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    reloadCatalog(m_catalog->selectedShaderIds());
    reload();
}

QIcon Anime4KSettings::editorIcon(const QString &path) const
{
    return WindowUtils::usesDarkPlayerContext(this) ? QIcon(path) : m_ui.icon(path);
}

void Anime4KSettings::updateEditorIcons()
{
    m_searchIcon->setIcon(editorIcon(QStringLiteral(":/svg/dark/search.svg")));
    m_import->setIcon(editorIcon(QStringLiteral(":/svg/dark/file-import.svg")));
    updateChainAction();
    const auto check = editorIcon(QStringLiteral(":/svg/dark/check.svg"));
    m_catalog->setActionIcons(editorIcon(QStringLiteral(":/svg/dark/delete.svg")), check);
    m_chain->setActionIcons(editorIcon(QStringLiteral(":/svg/dark/minus.svg")), check);
}

void Anime4KSettings::reloadCatalog(const QStringList &selectedIds)
{
    m_catalogEntries.clear();
    m_catalog->clear();
    for (const auto &shader : m_shaders.catalog()) {
        m_catalogEntries.insert(shader.id, shader);
        m_catalog->addItem(createShaderItem(shader.id, false));
    }
    filterCatalog();

    QListWidgetItem *firstSelected = nullptr;
    for (int row = 0; row < m_catalog->count(); ++row) {
        auto *item = m_catalog->item(row);
        if (!item->isHidden() && selectedIds.contains(item->data(ShaderListWidget::ShaderIdRole).toString())) {
            item->setSelected(true);
            if (!firstSelected) firstSelected = item;
        }
    }
    if (firstSelected) {
        m_catalog->setCurrentItem(firstSelected, QItemSelectionModel::NoUpdate);
        m_catalog->scrollToItem(firstSelected);
    }
}

void Anime4KSettings::filterCatalog()
{
    const auto query = m_search->text().trimmed();
    for (int row = 0; row < m_catalog->count(); ++row) {
        auto *item = m_catalog->item(row);
        const auto id = item->data(ShaderListWidget::ShaderIdRole).toString();
        const bool matches = m_catalogEntries.value(id).name.contains(query, Qt::CaseInsensitive) ||
            id.section(QLatin1Char('/'), -1).contains(query, Qt::CaseInsensitive);
        if (!matches) item->setSelected(false);
        item->setHidden(!matches);
    }
    m_catalog->viewport()->update();
}

void Anime4KSettings::insertShaders(const QStringList &ids, int position)
{
    QSet<QString> chainIds;
    for (int row = 0; row < m_chain->count(); ++row)
        chainIds.insert(m_chain->item(row)->data(ShaderListWidget::ShaderIdRole).toString());

    position = qBound(0, position, m_chain->count());
    const int first = position;
    int skipped = 0;
    {
        const QSignalBlocker chainSignals(m_chain);
        for (const auto &id : ids) {
            if (chainIds.contains(id)) {
                ++skipped;
                continue;
            }
            const auto shader = m_catalogEntries.constFind(id);
            if (shader == m_catalogEntries.cend() || (shader->imported && m_shaders.resolve(id).isEmpty())) continue;
            auto *item = createShaderItem(id, true);
            item->setCheckState(Qt::Checked);
            m_chain->insertItem(position++, item);
            chainIds.insert(id);
        }
        if (position != first) {
            m_chain->clearSelection();
            m_chain->setCurrentRow(first, QItemSelectionModel::NoUpdate);
            for (int row = first; row < position; ++row) m_chain->item(row)->setSelected(true);
            m_chain->scrollToItem(m_chain->item(first));
        }
    }
    if (position != first) {
        m_chain->setFocus();
        saveChain();
    }
    if (skipped) {
        m_ui.showMessage(tr("%n duplicate shader(s) skipped", nullptr, skipped), 2000);
        qDebug() << "[Anime4K] Duplicate shaders skipped" << skipped;
    }
}

void Anime4KSettings::importShaders()
{
    const QPointer<Anime4KSettings> guard(this);
    const auto paths = PlayerFileDialogUtils::selectFiles(
        this, PlayerFileDialogUtils::Action::OpenMultiple, tr("Import Shader"), {}, tr("GLSL Shaders (*.glsl)"));
    if (!guard || paths.isEmpty()) return;

    QStringList imported;
    for (const auto &path : paths) {
        const auto id = m_shaders.importShader(path);
        if (!id.isEmpty()) imported.append(id);
    }
    qDebug() << "[Anime4K] Shader import" << "| selected" << paths.size() << "| imported" << imported.size();
    if (!imported.isEmpty()) {
        const QSignalBlocker searchSignals(m_search);
        m_search->clear();
        reloadCatalog(imported);
        m_catalog->setFocus();
    }
    if (imported.size() != paths.size()) m_ui.showMessage(tr("Some shaders could not be imported"), 3000);
}

void Anime4KSettings::removeChainShaders(const QList<int> &rows)
{
    if (rows.isEmpty()) return;
    {
        const QSignalBlocker chainSignals(m_chain);
        for (auto it = rows.crbegin(); it != rows.crend(); ++it) delete m_chain->takeItem(*it);
    }
    saveChain();
}

void Anime4KSettings::deleteImportedShaders(const QList<int> &rows)
{
    QStringList ids;
    for (const int row : rows) {
        const auto *item = m_catalog->item(row);
        if (item && item->data(ShaderListWidget::ImportedRole).toBool())
            ids.append(item->data(ShaderListWidget::ShaderIdRole).toString());
    }
    if (ids.isEmpty()) return;

    const QScopedValueRollback saving(m_saving, true);
    const auto removed = m_shaders.removeImportedShaders(ids);
    qDebug() << "[Anime4K] Library shaders removed" << removed << "| requested" << ids.size();
    reloadCatalog(m_catalog->selectedShaderIds());
    reload();
    if (removed != ids.size()) m_ui.showMessage(tr("Some shaders could not be deleted"), 3000);
}

QString Anime4KSettings::shaderLabel(const Anime4KShaderManager::Shader &shader) const
{
    const auto prefix = QLatin1String("Anime4K ");
    return !shader.imported && shader.name.startsWith(prefix) ? shader.name.mid(prefix.size()) : shader.name;
}

QListWidgetItem *Anime4KSettings::createShaderItem(const QString &id, bool inChain) const
{
    const auto shader = m_catalogEntries.constFind(id);
    const bool available = shader != m_catalogEntries.cend();
    const bool imported = available && shader->imported;
    const auto source = available ? (imported ? tr("Imported") : tr("Built-in")) : tr("Unavailable");
    auto *item = new QListWidgetItem(available ? shaderLabel(*shader) : id);
    auto flags = Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled;
    flags.setFlag(Qt::ItemIsUserCheckable, inChain);
    item->setFlags(flags);
    item->setData(ShaderListWidget::ShaderIdRole, id);
    item->setData(ShaderListWidget::SourceRole, source);
    item->setData(ShaderListWidget::ImportedRole, imported);
    item->setData(ShaderListWidget::RemovableRole, inChain || imported);
    item->setData(Qt::AccessibleDescriptionRole, source);
    item->setToolTip(QStringLiteral("<qt>%1<br>%2</qt>")
        .arg((available ? shader->name : id).toHtmlEscaped(), source.toHtmlEscaped()));
    return item;
}

void Anime4KSettings::reload()
{
    const QSignalBlocker presetSignals(m_preset), scopeSignals(m_animationOnly), chainSignals(m_chain);
    const auto settings = m_shaders.settings();
    m_preset->setValue(settings.preset);
    m_animationOnly->setChecked(settings.animationOnly);
    m_chain->clear();
    m_pages->setCurrentIndex(settings.usesAdaptiveQuality() ? 1 : 0);
    if (settings.usesAdaptiveQuality()) return;
    updateChainHeader(settings);
    const auto chain = m_shaders.presetChain(settings, settings.preset);
    for (qsizetype row = 0; row < chain.ids.size(); ++row) {
        const bool disabled = chain.disabledRows.contains(QVariant::fromValue(row));
        auto *item = createShaderItem(chain.ids.at(row), true);
        item->setCheckState(disabled ? Qt::Unchecked : Qt::Checked);
        m_chain->addItem(item);
    }
}

void Anime4KSettings::updateChainHeader(const Anime4KShaderManager::Settings &settings)
{
    const bool custom = settings.preset == Preset::Custom;
    const bool customized = settings.presetOverrides.contains(settings.preset);
    m_chainTitle->setText(custom ? tr("Custom Shader Chain") : tr("Shader Chain"));
    m_chain->setAccessibleName(m_chainTitle->text());
    m_chainHint->setText(customized && settings.preset == Preset::Automatic
        ? tr("This chain is applied as configured. Restore defaults to resume adaptive quality.")
        : tr("Drop to add. Drag to reorder."));
    m_chain->setAccessibleDescription(m_chainHint->text());
    m_clearConfirmationTimer.stop();
    updateChainAction();
    m_chainAction->setVisible(custom ? !settings.customChain.ids.isEmpty() : customized);
}

void Anime4KSettings::updateChainAction()
{
    const bool custom = m_preset->value() == Preset::Custom;
    const bool confirming = custom && m_clearConfirmationTimer.isActive();
    const auto icon = custom ? QStringLiteral(":/svg/dark/delete.svg") : QStringLiteral(":/svg/dark/danmaku-reset.svg");
    auto label = custom ? tr("Clear Shader Chain") : tr("Restore Preset Defaults");
    if (confirming) label = tr("Confirm Clearing Shader Chain");
    if (m_chainAction->property("confirmingClear").toBool() != confirming) {
        m_chainAction->setProperty("confirmingClear", confirming);
        m_chainAction->style()->unpolish(m_chainAction);
        m_chainAction->style()->polish(m_chainAction);
        m_chainAction->update();
    }
    m_chainAction->setIcon(confirming ? QIcon(QStringLiteral(":/svg/dark/check.svg")) : editorIcon(icon));
    m_chainAction->setToolTip(label);
    m_chainAction->setAccessibleName(label);
}

void Anime4KSettings::applyChainAction()
{
    auto settings = m_shaders.settings();
    if (settings.preset == Preset::Custom) {
        if (settings.customChain.ids.isEmpty()) return;
        if (m_clearConfirmationTimer.remainingTime() <= 0) {
            m_clearConfirmationTimer.start();
            updateChainAction();
            return;
        }
        m_clearConfirmationTimer.stop();
        qDebug() << "[Anime4K] Cleared custom shader chain" << "| shaders" << settings.customChain.ids.size();
        settings.customChain = {};
    } else {
        if (!settings.presetOverrides.remove(settings.preset)) return;
        qDebug() << "[Anime4K] Restored preset defaults" << "| preset" << settings.preset;
    }
    m_shaders.save(settings);
}

void Anime4KSettings::saveChain()
{
    auto settings = m_shaders.settings();
    if (settings.usesAdaptiveQuality()) return;
    Anime4KShaderManager::ShaderChain chain;
    for (int row = 0; row < m_chain->count(); ++row) {
        const auto *item = m_chain->item(row);
        chain.ids.append(item->data(ShaderListWidget::ShaderIdRole).toString());
        if (item->checkState() != Qt::Checked) chain.disabledRows.append(QVariant::fromValue(qsizetype(row)));
    }
    m_shaders.setPresetChain(settings, chain);
    const QScopedValueRollback saving(m_saving, true);
    m_shaders.save(settings);
    if (settings.usesAdaptiveQuality()) {
        reload();
        return;
    }
    updateChainHeader(settings);
    qDebug() << "[Anime4K] Saved shader chain" << "| preset" << settings.preset
             << "| shaders" << chain.ids.size() << "| disabled" << chain.disabledRows.size()
             << "| override" << settings.presetOverrides.contains(settings.preset);
}
