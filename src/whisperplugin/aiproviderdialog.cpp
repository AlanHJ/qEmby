#include "aiproviderdialog.h"
#include <QAction>
#include <QComboBox>
#include <QDebug>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QUuid>
#include <QVBoxLayout>

AiProviderDialog::AiProviderDialog(const AiProviderUtils::Profile &profile, QWidget *parent,
                                   const QEmbyPluginSettings::Ui &ui)
    : m_ui(ui), m_presets(AiProviderUtils::presets()),
      m_id(profile.id.isEmpty() ? QUuid::createUuid().toString(QUuid::WithoutBraces) : profile.id)
{
    QVBoxLayout *content = nullptr;
    m_dialog = ui.createDialog(parent, profile.id.isEmpty() ? tr("Add provider") : tr("Edit provider"), &content);
    m_dialog->setObjectName(QStringLiteral("AiProviderDialog"));
    m_dialog->setMinimumWidth(620);
    content->setContentsMargins(24, 20, 24, 22);
    content->setSpacing(12);

    auto *fields = new QWidget(m_dialog.data());
    fields->setObjectName(QStringLiteral("ai-provider-form"));
    m_type = ui.createComboBox(fields);
    m_name = new QLineEdit(fields);
    m_url = new QLineEdit(fields);
    m_key = new QLineEdit(fields);
    m_toggleKey = new QAction(m_key);
    m_toggleKey->setCheckable(true);
    updateKeyVisibility();
    m_key->addAction(m_toggleKey, QLineEdit::TrailingPosition);
    connect(m_toggleKey, &QAction::toggled, this, &AiProviderDialog::updateKeyVisibility);
    ui.onThemeChanged(m_dialog.data(), [](void *context) { static_cast<AiProviderDialog *>(context)->updateKeyVisibility(); }, this);

    m_model = ui.createComboBox(fields);
    for (auto *combo : {m_type, m_model}) {
        combo->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        ui.setComboPopupSurface(combo, m_dialog.data());
        combo->setMaxVisibleItems(7);
    }
    m_model->setEditable(true);
    m_model->setInsertPolicy(QComboBox::NoInsert);
    m_model->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_model->setMinimumContentsLength(22);
    m_model->lineEdit()->setPlaceholderText(tr("Select or enter a model ID"));
    for (const auto &preset : m_presets) {
        m_type->addItem(preset.name, preset.type);
        ui.setComboItemIcon(m_type, m_type->count() - 1, AiProviderUtils::iconPath(preset.type));
    }

    auto *refresh = new QPushButton(tr("Fetch models"), fields);
    refresh->setObjectName("SettingsCardButton");
    auto *modelRow = new QHBoxLayout;
    modelRow->setSpacing(10);
    modelRow->addWidget(m_model, 1);
    modelRow->addWidget(refresh);
    auto *modelLabel = new QLabel(tr("Model"), fields);
    modelLabel->setBuddy(m_model);

    auto *form = new QFormLayout(fields);
    form->setContentsMargins(0, 0, 0, 0);
    form->setFormAlignment(Qt::AlignLeft | Qt::AlignTop);
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    form->setHorizontalSpacing(18);
    form->setVerticalSpacing(12);
    form->addRow(tr("Provider type"), m_type);
    form->addRow(tr("Provider name"), m_name);
    form->addRow(tr("API base URL"), m_url);
    form->addRow(tr("API key"), m_key);
    form->addRow(modelLabel, modelRow);
    content->addWidget(fields);

    m_status = new QLabel(m_dialog.data());
    m_status->setTextFormat(Qt::PlainText);
    m_status->setWordWrap(true);
    m_status->setObjectName(QStringLiteral("ai-provider-status"));
    m_status->setMinimumHeight(18);
    content->addWidget(m_status);

    auto *actions = new QHBoxLayout;
    actions->setSpacing(10);
    m_test = new QPushButton(tr("Test connection"), m_dialog.data());
    auto *cancel = new QPushButton(tr("Cancel"), m_dialog.data());
    auto *save = new QPushButton(tr("Save"), m_dialog.data());
    m_test->setObjectName("SettingsCardButton");
    cancel->setObjectName("dialog-btn-cancel");
    save->setObjectName("dialog-btn-primary");
    
    for (auto *button : {refresh, m_test, cancel, save}) {
        button->setAutoDefault(false);
        button->setCursor(Qt::PointingHandCursor);
    }
    actions->addWidget(m_test);
    actions->addStretch();
    actions->addWidget(cancel);
    actions->addWidget(save);
    content->addLayout(actions);

    m_debounce.setSingleShot(true);
    m_debounce.setInterval(700);
    connect(&m_debounce, &QTimer::timeout, this, &AiProviderDialog::fetchModels);
    connect(m_type, &QComboBox::currentIndexChanged, this, [this](int index) {
        m_toggleKey->setChecked(false);
        applyProfile(m_presets.at(index));
    });
    connect(m_url, &QLineEdit::textEdited, this, [this] {
        if (QUrl(m_url->text().trimmed()).adjusted(QUrl::RemovePath | QUrl::RemoveQuery | QUrl::RemoveFragment) != m_keyOrigin)
            m_key->clear();
        connectionChanged();
    });
    connect(m_key, &QLineEdit::textEdited, this, [this] {
        m_keyOrigin = QUrl(m_url->text().trimmed()).adjusted(QUrl::RemovePath | QUrl::RemoveQuery | QUrl::RemoveFragment);
        connectionChanged();
    });
    connect(m_model->lineEdit(), &QLineEdit::textEdited, this, [this] { m_keepModel = true; });
    connect(m_model, &QComboBox::activated, this, [this] { m_keepModel = true; });
    connect(refresh, &QPushButton::clicked, this, &AiProviderDialog::fetchModels);
    connect(&m_api, &AiSubtitleTranslator::modelsReceived, m_dialog.data(),
            [this](QNetworkReply *reply, const QStringList &ids, const QString &next, const QString &error) {
        if (reply != m_discovery) return;
        m_discovery.clear();
        auto profile = draft();
        QUrl base(profile.baseUrl);
        const bool customRoot = profile.type == QStringLiteral("custom") &&
                                (base.path().isEmpty() || base.path() == QStringLiteral("/"));
        if (customRoot && reply->request().url().path() == QStringLiteral("/models") &&
            reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 404) {
            base.setPath(QStringLiteral("/v1"));
            profile.baseUrl = base.toString();
            qInfo() << "[AI settings] Custom root returned 404, retrying model discovery under /v1";
            m_discovery = m_api.listModels(profile);
            return;
        }
        if (!error.isEmpty()) {
            m_status->setText(error);
            return;
        }
        if (customRoot && reply->request().url().path() == QStringLiteral("/v1/models")) {
            base.setPath(QStringLiteral("/v1"));
            m_url->setText(base.toString());
        }
        m_ids.append(ids);
        if (!next.isEmpty() && !m_cursors.contains(next)) {
            m_cursors.insert(next);
            m_discovery = m_api.listModels(draft(), next);
            return;
        }
        m_ids.removeDuplicates();
        m_ids.sort(Qt::CaseInsensitive);
        const QString previous = m_model->currentText();
        m_model->clear();
        m_model->addItems(m_ids);
        if (!previous.isEmpty() && (m_keepModel || m_ids.isEmpty() || m_ids.contains(previous)))
            m_model->setCurrentText(previous);
        m_status->setText(m_ids.isEmpty() ? tr("No models were returned. Enter a model ID manually.")
                                          : tr("Available models: %1").arg(m_ids.size()));
    });
    connect(m_test, &QPushButton::clicked, this, [this] {
        const auto p = draft();
        const auto error = p.validationError();
        if (!error.isEmpty()) { m_status->setText(error); return; }
        cancelRequests();
        m_test->setEnabled(false);
        m_status->setText(tr("Testing connection…"));
        m_testReply = m_api.translate(p, AiProviderUtils::targetLanguage(), tr("Hello, welcome back."));
    });
    connect(&m_api, &AiSubtitleTranslator::completed, m_dialog.data(),
            [this](QNetworkReply *reply, const QString &text, const QString &error) {
        if (reply != m_testReply) return;
        m_testReply.clear();
        m_test->setEnabled(true);
        m_status->setText(error.isEmpty() ? tr("Test translation: %1").arg(text) : error);
    });
    connect(m_dialog.data(), &QDialog::finished, this, &AiProviderDialog::cancelRequests);
    connect(cancel, &QPushButton::clicked, m_dialog.data(), &QDialog::reject);
    connect(save, &QPushButton::clicked, this, [this] {
        const auto p = draft();
        const auto error = p.validationError();
        if (!error.isEmpty()) { m_status->setText(error); return; }
        if (!AiProviderUtils::save(p)) {
            m_status->setText(tr("Could not encrypt and save the API key."));
            return;
        }
        m_dialog->accept();
    });
    applyProfile(profile.id.isEmpty() ? m_presets.first() : profile);
}

AiProviderDialog::~AiProviderDialog()
{
    delete m_dialog.data();
}

AiProviderUtils::Profile AiProviderDialog::draft() const
{
    return {m_id, m_type->currentData().toString(), m_name->text().trimmed(), m_url->text().trimmed(),
            m_model->currentText().trimmed(), m_key->text().trimmed().toUtf8()};
}

void AiProviderDialog::applyProfile(const AiProviderUtils::Profile &p)
{
    const QSignalBlocker block(m_type);
    m_type->setCurrentIndex(m_type->findData(p.type));
    m_name->setText(p.type == "custom" && p.id.isEmpty() ? QString() : p.name);
    m_url->setText(p.baseUrl);
    m_key->setText(QString::fromUtf8(p.key));
    m_keyOrigin = QUrl(p.baseUrl).adjusted(QUrl::RemovePath | QUrl::RemoveQuery | QUrl::RemoveFragment);
    m_model->setCurrentText(p.model);
    m_keepModel = !p.id.isEmpty();
    connectionChanged();
}

void AiProviderDialog::connectionChanged()
{
    cancelRequests();
    const QString model = m_model->currentText();
    m_model->clear();
    m_model->setEditText(model);
    m_status->clear();
    if (draft().connectionError().isEmpty()) m_debounce.start();
}

void AiProviderDialog::fetchModels()
{
    if (!m_dialog) return;
    cancelRequests();
    const auto p = draft();
    const QString error = p.connectionError();
    if (!error.isEmpty()) { m_status->setText(error); return; }
    m_cursors.clear();
    m_ids.clear();
    m_status->setText(tr("Fetching models…"));
    m_discovery = m_api.listModels(p);
}

void AiProviderDialog::cancelRequests()
{
    m_debounce.stop();
    for (auto *pending : {&m_discovery, &m_testReply}) {
        auto reply = *pending;
        pending->clear();
        if (reply) reply->abort();
    }
    m_test->setEnabled(true);
}

void AiProviderDialog::updateKeyVisibility()
{
    const bool visible = m_toggleKey->isChecked();
    m_key->setEchoMode(visible ? QLineEdit::Normal : QLineEdit::Password);
    const auto label = visible ? tr("Hide API key") : tr("Show API key");
    m_toggleKey->setText(label);
    m_toggleKey->setToolTip(label);
    m_toggleKey->setIcon(m_ui.icon(visible ? QStringLiteral(":/svg/dark/eye-off.svg")
                                         : QStringLiteral(":/svg/dark/eye.svg")));
}
