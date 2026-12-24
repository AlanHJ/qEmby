#include "speechproviderdialog.h"

#include "aisubtitleconfig.h"
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

using SpeechProviderUtils::Backend;

SpeechProviderDialog::SpeechProviderDialog(QWidget *parent, const QEmbyPluginSettings::Ui &ui) : m_ui(ui)
{
    QVBoxLayout *content = nullptr;
    m_dialog = ui.createDialog(parent, tr("Online speech recognition"), &content);
    m_dialog->setMinimumWidth(620);
    content->setSpacing(12);

    m_backend = ui.createComboBox(m_dialog.data());
    m_keySource = ui.createComboBox(m_dialog.data());
    ui.setComboMaxTextWidth(m_keySource, 280);
    for (auto *combo : {m_backend, m_keySource}) {
        combo->setObjectName(QStringLiteral("ManageLibComboBox"));
        combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        ui.setComboPopupSurface(combo, m_dialog.data());
    }
    for (const auto backend : {Backend::DeepSeek, Backend::OpenAi, Backend::Custom}) {
        m_backend->addItem(SpeechProviderUtils::backendName(backend), static_cast<int>(backend));
        ui.setComboItemIcon(m_backend, m_backend->count() - 1, SpeechProviderUtils::iconPath(backend));
    }

    m_endpoint = new QLineEdit(m_dialog.data());
    m_endpoint->setPlaceholderText(tr("For example, %1").arg(
        QStringLiteral("https://example.com/v1/audio/transcriptions")));
    m_model = new QLineEdit(m_dialog.data());
    m_key = new QLineEdit(m_dialog.data());
    m_key->setEchoMode(QLineEdit::Password);
    for (auto *edit : {m_endpoint, m_model, m_key}) {
        edit->setObjectName(QStringLiteral("ManageLibInput"));
    }

    auto *form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    form->setHorizontalSpacing(16);
    form->setVerticalSpacing(10);
    form->addRow(tr("Speech service"), m_backend);
    form->addRow(tr("Transcription API URL"), m_endpoint);
    form->addRow(tr("Transcription model"), m_model);
    form->addRow(tr("API key source"), m_keySource);
    form->addRow(tr("API key"), m_key);
    for (QWidget *field : {static_cast<QWidget *>(m_backend), static_cast<QWidget *>(m_keySource),
                           static_cast<QWidget *>(m_endpoint), static_cast<QWidget *>(m_model),
                           static_cast<QWidget *>(m_key)}) {
        form->labelForField(field)->setObjectName(QStringLiteral("ManageInfoKey"));
    }
    content->addLayout(form);

    auto *keyHint = new QLabel(tr("Keys can be inherited from a saved provider with the same API origin."), m_dialog.data());
    keyHint->setObjectName(QStringLiteral("ManageInfoKey"));
    keyHint->setWordWrap(true);
    content->addWidget(keyHint);

    m_status = new QLabel(m_dialog.data());
    m_status->setObjectName(QStringLiteral("ManageInfoKey"));
    m_status->setTextFormat(Qt::PlainText);
    m_status->setWordWrap(true);
    content->addWidget(m_status);

    auto *buttons = new QHBoxLayout;
    buttons->setSpacing(10);
    buttons->addStretch();
    auto *cancel = new QPushButton(tr("Cancel"), m_dialog.data());
    cancel->setObjectName(QStringLiteral("dialog-btn-cancel"));
    auto *save = new QPushButton(tr("Save"), m_dialog.data());
    save->setObjectName(QStringLiteral("dialog-btn-primary"));
    for (auto *button : {cancel, save}) {
        button->setAutoDefault(false);
        button->setCursor(Qt::PointingHandCursor);
        buttons->addWidget(button);
    }
    content->addLayout(buttons);

    const auto settings = SpeechProviderUtils::load();
    m_backend->setCurrentIndex(m_backend->findData(static_cast<int>(settings.backend)));
    m_endpoint->setText(settings.customEndpoint);
    m_model->setText(settings.model);
    m_key->setText(QString::fromUtf8(settings.key));
    m_keyOrigin = settings.endpoint();

    const auto refreshFields = [this, form] {
        const auto backend = draft().backend;
        const bool custom = backend == Backend::Custom;
        m_endpoint->setVisible(custom);
        form->labelForField(m_endpoint)->setVisible(custom);
        m_model->setVisible(backend != Backend::DeepSeek);
        form->labelForField(m_model)->setVisible(backend != Backend::DeepSeek);
        m_key->setPlaceholderText(custom ? tr("Optional for custom services") : QString());
    };
    const auto endpointChanged = [this] {
        if (!SpeechProviderUtils::sameOrigin(draft().endpoint(), m_keyOrigin)) m_key->clear();
        refreshKeySources(m_keySource->currentData().toString());
        m_status->clear();
    };
    refreshFields();
    refreshKeySources(settings.inheritedProviderId);

    connect(m_backend, &QComboBox::currentIndexChanged, this, [this, refreshFields, endpointChanged] {
        if (draft().backend == Backend::OpenAi) m_model->setText(QStringLiteral("gpt-transcribe"));
        else m_model->clear();
        refreshFields();
        endpointChanged();
    });
    connect(m_endpoint, &QLineEdit::textEdited, this, endpointChanged);
    connect(m_key, &QLineEdit::textEdited, this, [this] { m_keyOrigin = draft().endpoint(); });
    connect(m_keySource, &QComboBox::currentIndexChanged, this, [this] {
        m_key->setEnabled(m_keySource->currentData().toString().isEmpty());
    });
    AiSubtitleConfig::storage().observe(m_dialog.data(), [this](const QString &key) {
        if (key == AiSubtitleConfig::AiProfiles) refreshKeySources(m_keySource->currentData().toString());
    });
    connect(cancel, &QPushButton::clicked, m_dialog.data(), &QDialog::reject);
    connect(save, &QPushButton::clicked, this, [this] {
        const auto settings = draft();
        const auto connection = SpeechProviderUtils::resolve(settings);
        if (!connection.error.isEmpty()) {
            m_status->setText(connection.error);
        } else if (!SpeechProviderUtils::save(settings)) {
            m_status->setText(tr("Could not encrypt and save the API key."));
        } else {
            m_dialog->accept();
        }
    });
}

SpeechProviderDialog::~SpeechProviderDialog()
{
    delete m_dialog.data();
}

SpeechProviderUtils::Settings SpeechProviderDialog::draft() const
{
    return {static_cast<Backend>(m_backend->currentData().toInt()), m_endpoint->text().trimmed(),
            m_model->text().trimmed(), m_keySource->currentData().toString(), m_key->text().trimmed().toUtf8()};
}

void SpeechProviderDialog::refreshKeySources(const QString &selected)
{
    const auto endpoint = draft().endpoint();
    const QSignalBlocker blocker(m_keySource);
    m_keySource->clear();
    m_keySource->addItem(tr("Separate API key"), QString());
    for (const auto &profile : AiProviderUtils::profiles()) {
        if (SpeechProviderUtils::canInherit(endpoint, profile)) {
            m_keySource->addItem(tr("Inherit from %1").arg(profile.name), profile.id);
            m_ui.setComboItemIcon(m_keySource, m_keySource->count() - 1, AiProviderUtils::iconPath(profile.type));
        }
    }
    if (!selected.isEmpty() && m_keySource->findData(selected) < 0) {
        m_keySource->addItem(tr("Inherited key unavailable"), selected);
    }
    m_keySource->setCurrentIndex(qMax(0, m_keySource->findData(selected)));
    m_key->setEnabled(m_keySource->currentData().toString().isEmpty());
}
