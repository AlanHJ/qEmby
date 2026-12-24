#include "aisubtitlesettings.h"
#include "aiproviderdialog.h"
#include "speechproviderdialog.h"
#include "localtranslationsettings.h"
#include "localtranslationservice.h"
#include "subtitlehistorylibrary.h"
#include "whispermodelsettings.h"
#include "speechrecognitionutils.h"
#ifdef QEMBY_OFFICIAL_WHISPER
#include "whisperruntimesettings.h"
#include "officialruntime.h"
#include <QDir>
#include <QFutureWatcher>
#include <QtConcurrentRun>
#endif
#include "aisubtitleconfig.h"
#include <QAbstractButton>
#include <QComboBox>
#include <QDialog>
#include <QHBoxLayout>
#include <QLabel>
#include <QPointer>
#include <QPushButton>
#include <QVBoxLayout>

AiSubtitleSettings::AiSubtitleSettings(QWidget *parent, const QEmbyPluginSettings::Ui &ui,
                                       const QString &configDirectory)
    : QWidget(parent), m_ui(ui), m_mainLayout(new QVBoxLayout(this))
{
    m_mainLayout->setContentsMargins(0, 0, 0, 0);
    m_mainLayout->setSpacing(10);
    addCard(tr("Enable subtitles"), tr("Send subtitle or transcribed dialogue to the selected provider for translation."),
            m_ui.createSwitch(this), AiSubtitleConfig::AiSubtitles, false);
    auto *language = m_ui.createComboBox(this);
    language->addItem(tr("System language"), QString());
    language->addItem(tr("Simplified Chinese"), "zh-Hans");
    language->addItem(tr("Traditional Chinese"), "zh-Hant");
    language->addItem(tr("English"), "en");
    language->addItem(tr("Japanese"), "ja");
    language->addItem(tr("Korean"), "ko");
    language->addItem(tr("French"), "fr");
    language->addItem(tr("German"), "de");
    language->addItem(tr("Spanish"), "es");
    addCard(tr("Translate into"), {}, language, AiSubtitleConfig::AiLanguage);

    auto *history = m_ui.createButton(this, tr("Manage…"));
    addCard(tr("Subtitle management"), tr("Browse and delete saved subtitle intervals by media."), history);
    connect(history, &QPushButton::clicked, this, [this] {
        QVBoxLayout *content = nullptr;
        QPointer<QDialog> dialog(m_ui.createDialog(this, tr("Subtitle management"), &content));
        dialog->setObjectName(QStringLiteral("playerSubtitleSettingsDialog"));
        dialog->setProperty("playerDialogSurface", true);
        dialog->resize(680, 450);
        content->addWidget(new SubtitleHistoryLibrary(dialog.data(), m_ui));
        dialog->exec();
        if (dialog) dialog->deleteLater();
    });

    auto *add = new QPushButton(tr("Add provider"), this);
    addCard(tr("Online translation providers"), tr("Enable one provider to use it for AI subtitles."), add);
    m_rows = new QVBoxLayout;
    m_rows->setSpacing(6);
    m_mainLayout->addLayout(m_rows);
    connect(add, &QPushButton::clicked, this, [this] {
        AiProviderDialog dialog({}, this, m_ui);
        dialog.exec();
    });

    m_mainLayout->addWidget(new LocalTranslationSettings(this, m_ui));
    m_localRows = new QVBoxLayout;
    m_localRows->setSpacing(6);
    m_mainLayout->addLayout(m_localRows);
    reloadProviders();
    addSpeechSettings(configDirectory);
    AiSubtitleConfig::storage().observe(this, [this](const QString &key) {
        if (key == AiSubtitleConfig::AiProfiles) reloadProviders();
        else if (key == AiSubtitleConfig::AiProvider) updateSwitches();
    });
}

void AiSubtitleSettings::addSpeechSettings(const QString &configDirectory)
{
    auto *mode = m_ui.createComboBox(this);
    const auto titleText = tr("Speech recognition model");
    mode->setAccessibleName(titleText);
    mode->addItem(tr("Local"), false);
    mode->addItem(tr("Online"), true);
    addCard(titleText, tr("Choose how to recognize speech when the video has no text subtitles."), mode);

    QHBoxLayout *controls = nullptr;
    auto *onlineSettings = m_ui.createRow(this, QStringLiteral(":/svg/dark/server.svg"), &controls);
    auto *labels = new QVBoxLayout;
    labels->setSpacing(3);
    auto *title = new QLabel(tr("Online speech recognition"), onlineSettings);
    title->setObjectName(QStringLiteral("SettingsCardTitle"));
    labels->addWidget(title);
    auto *hint = m_ui.createLabel(onlineSettings, false);
    labels->addWidget(hint);
    controls->addLayout(labels, 1);
    auto *configure = m_ui.createButton(onlineSettings, tr("Configure…"));
    configure->setCursor(Qt::PointingHandCursor);
    controls->addWidget(configure);
    m_mainLayout->addWidget(onlineSettings);
    m_ui.expandRow(onlineSettings);
#ifdef QEMBY_OFFICIAL_WHISPER
    using Backend = OfficialWhisper::Backend;
    using State = WhisperRuntimeSettings::InitialState;
    const auto root = QDir(configDirectory).filePath(QString::fromLatin1(AiSubtitleConfig::RuntimeDirectory)).toUtf8();
    auto *watcher = new QFutureWatcher<State>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher, root] {
        const auto state = watcher->result();
        watcher->deleteLater();
        auto *runtimeSettings = new WhisperRuntimeSettings(this, m_ui, root, state);
        if (state.cpu.installed || (state.cudaRecommended && state.cuda.installed)) {
            m_mainLayout->addWidget(new WhisperModelSettings(this, m_ui, runtimeSettings));
        } else {
            m_mainLayout->addWidget(runtimeSettings);
            addCard(tr("Local speech recognition"),
                    tr("Install the Whisper runtime above, then restart qEmby to manage local models."), nullptr);
        }
    });
    watcher->setFuture(QtConcurrent::run([root] {
        const auto inspect = [&root](Backend backend) -> WhisperRuntimeSettings::Installation {
            return {OfficialWhisper::installed(backend, root.constData()), OfficialWhisper::installedSize(backend, root.constData())};
        };
        return State{OfficialWhisper::recommended() == Backend::Cuda, inspect(Backend::Cpu), inspect(Backend::Cuda)};
    }));
#else
    Q_UNUSED(configDirectory)
    if (SpeechRecognitionUtils::isAvailable()) {
        m_mainLayout->addWidget(new WhisperModelSettings(this, m_ui, nullptr));
    } else {
        addCard(tr("Local speech recognition"), tr("This plugin build does not provide local speech recognition."), nullptr);
    }
#endif

    const auto refreshMode = [mode] {
        mode->setCurrentIndex(mode->findData(AiSubtitleConfig::get<bool>(AiSubtitleConfig::AiSpeechOnline, false)));
    };
    const auto refreshOnline = [this, hint, onlineSettings] {
        const auto settings = SpeechProviderUtils::load();
        const auto connection = SpeechProviderUtils::resolve(settings);
        const auto name = SpeechProviderUtils::backendName(settings.backend);
        m_ui.setRowIcon(onlineSettings, SpeechProviderUtils::iconPath(settings.backend));
        m_ui.setLabelText(hint, connection.error.isEmpty()
            ? tr("%1 · Audio clips are sent to this service in online mode.").arg(name)
            : tr("%1 · Setup required").arg(name));
    };
    refreshOnline();
    refreshMode();
    connect(mode, &QComboBox::activated, this, [mode](int index) {
        AiSubtitleConfig::set(AiSubtitleConfig::AiSpeechOnline, mode->itemData(index).toBool());
    });
    connect(configure, &QPushButton::clicked, this, [this] {
        SpeechProviderDialog dialog(this, m_ui);
        dialog.exec();
    });
    AiSubtitleConfig::storage().observe(this, [refreshMode, refreshOnline](const QString &key) {
        if (key == AiSubtitleConfig::AiSpeechOnline) refreshMode();
        if (key == AiSubtitleConfig::AiProfiles || key == AiSubtitleConfig::AiSpeechProvider ||
            key == AiSubtitleConfig::AiSpeechSettings) refreshOnline();
    });
}

void AiSubtitleSettings::addCard(const QString &title, const QString &description, QWidget *control,
                     const QString &key, const QVariant &fallback)
{
    m_mainLayout->addWidget(m_ui.createCard(this, QStringLiteral(":/svg/dark/subtitle-lang.svg"),
                                           title, description, control, key, fallback));
}

void AiSubtitleSettings::reloadProviders()
{
    m_switches.clear();
    for (auto *rows : {m_rows, m_localRows}) {
        while (auto *item = rows->takeAt(0)) {
            item->widget()->hide();
            item->widget()->deleteLater();
            delete item;
        }
    }
    for (const auto &profile : AiProviderUtils::profiles()) {
        QHBoxLayout *controls = nullptr;
        auto *row = m_ui.createRow(this, AiProviderUtils::iconPath(profile.type), &controls);
        auto *labels = new QVBoxLayout;
        auto *title = m_ui.createLabel(row, true);
        m_ui.setLabelText(title, profile.name);
        title->setToolTip(profile.name.toHtmlEscaped());
        auto *model = m_ui.createLabel(row, false);
        m_ui.setLabelText(model, profile.model);
        model->setToolTip(profile.model.toHtmlEscaped());
        labels->addWidget(title);
        labels->addWidget(model);
        controls->addLayout(labels, 1);
        auto *edit = m_ui.createButton(row, tr("Edit"));
        auto *remove = m_ui.createButton(row, tr("Remove"));
        if (profile.id == LocalTranslationService::ProfileId) edit->hide();
        controls->addWidget(edit);
        controls->addWidget(remove);
        auto *enabled = m_ui.createSwitch(row);
        enabled->setAccessibleName(tr("Enable %1").arg(profile.name));
        controls->addWidget(enabled);
        m_switches.insert(profile.id, enabled);
        connect(enabled, &QAbstractButton::clicked, this, [this, profile](bool on) {
            if (on && !profile.validationError().isEmpty()) {
                updateSwitches();
                m_ui.showMessage(profile.validationError(), 2500);
                return;
            }
            AiProviderUtils::setActive(on ? profile.id : QString());
        });
        connect(edit, &QPushButton::clicked, this, [this, profile] {
            AiProviderDialog dialog(profile, this, m_ui);
            dialog.exec();
        });
        connect(remove, &QPushButton::clicked, this, [this, id = profile.id, name = profile.name] {
            if (m_ui.confirmDeletion(this, tr("Remove provider"), tr("Remove %1 and its saved API key?").arg(name),
                                     tr("Remove"), tr("Cancel")))
                AiProviderUtils::remove(id);
        });
        (profile.isLocalTranslation() ? m_localRows : m_rows)->addWidget(row);
        m_ui.expandRow(row);
    }
    updateSwitches();
}

void AiSubtitleSettings::updateSwitches()
{
    const auto active = AiProviderUtils::activeId();
    for (auto it = m_switches.cbegin(); it != m_switches.cend(); ++it)
        it.value()->setChecked(it.key() == active);
}
