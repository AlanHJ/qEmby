#include "hwdecprioritydialog.h"

#include <config/config_keys.h>
#include <config/configstore.h>

#include "modernswitch.h"
#include "../utils/playerpreferenceutils.h"
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

HwdecPriorityDialog::HwdecPriorityDialog(QWidget *parent)
    : ModernDialogBase(parent)
{
    setObjectName(QStringLiteral("decoderPriorityDialog"));
    setTitle(tr("Decoder Priority"));
    setMinimumWidth(436);

    m_enableCheck = new ModernSwitch(this);
    m_enableCheck->setAccessibleName(tr("Enable hardware decoding"));
    m_enableCheck->setChecked(
        ConfigStore::instance()->get<bool>(ConfigKeys::PlayerHwDecEnabled, true));

    m_list = new QListWidget(this);
    m_list->setObjectName(QStringLiteral("settingsEditorList"));
    m_list->setMinimumHeight(314);
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setDragDropMode(QAbstractItemView::InternalMove);
    m_list->setDragDropOverwriteMode(false);
    m_list->setDropIndicatorShown(true);
    m_list->setDefaultDropAction(Qt::MoveAction);

    const QString saved = ConfigStore::instance()->get<QString>(
        ConfigKeys::PlayerHwDecPriority, QString());
    const auto legacy = ConfigStore::instance()->get<QString>(ConfigKeys::PlayerHwDec);
    const auto initial = saved.isEmpty() ? legacy : saved;
    const bool legacySoftwareOnly = saved.isEmpty() && legacy == QLatin1String("no");
    if (legacySoftwareOnly) m_enableCheck->setChecked(false);
    populateDecoders(initial.isEmpty() || legacySoftwareOnly
        ? PlayerPreferenceUtils::defaultHardwareDecoders()
        : initial.split(QLatin1Char(','), Qt::SkipEmptyParts));

    auto *summary = new QLabel(
        tr("Check the decoders to try, then drag to set their priority. If none are checked or all fail, software decoding is used."), this);
    summary->setObjectName(QStringLiteral("settingsEditorHint"));
    summary->setWordWrap(true);

    auto *mainLayout = contentLayout();
    mainLayout->setSpacing(12);
    auto *enableRow = new QHBoxLayout;
    auto *enableLabel = new QLabel(tr("Enable hardware decoding"), this);
    enableLabel->setObjectName(QStringLiteral("SettingsCardTitle"));
    enableRow->addWidget(enableLabel);
    enableRow->addStretch();
    enableRow->addWidget(m_enableCheck);
    mainLayout->addLayout(enableRow);
    auto *listPanel = new QFrame(this);
    listPanel->setObjectName(QStringLiteral("decoderPriorityListPanel"));
    auto *listLayout = new QVBoxLayout(listPanel);
    listLayout->setContentsMargins(7, 6, 7, 6);
    listLayout->addWidget(m_list);
    mainLayout->addWidget(listPanel);
    mainLayout->addWidget(summary);

    auto *footer = new QFrame(this);
    footer->setObjectName(QStringLiteral("decoderPriorityFooter"));
    auto *footerLayout = new QHBoxLayout(footer);
    footerLayout->setContentsMargins(0, 12, 0, 0);
    footerLayout->setSpacing(8);
    auto *defaultsButton = new QPushButton(tr("Restore Defaults"), footer);
    auto *cancelButton = new QPushButton(tr("Cancel"), footer);
    auto *applyButton = new QPushButton(tr("OK"), footer);
    defaultsButton->setObjectName(QStringLiteral("decoderPriorityReset"));
    cancelButton->setObjectName(QStringLiteral("decoderPriorityCancel"));
    applyButton->setObjectName(QStringLiteral("decoderPriorityApply"));
    defaultsButton->setAutoDefault(false);
    cancelButton->setAutoDefault(false);
    applyButton->setDefault(true);
    for (auto *button : {defaultsButton, cancelButton, applyButton})
        button->setFocusPolicy(Qt::TabFocus);
    footerLayout->addWidget(defaultsButton);
    footerLayout->addStretch();
    footerLayout->addWidget(cancelButton);
    footerLayout->addWidget(applyButton);
    mainLayout->addWidget(footer);

    connect(defaultsButton, &QPushButton::clicked, this, &HwdecPriorityDialog::restoreDefaults);
    connect(cancelButton, &QPushButton::clicked, this, &QDialog::reject);
    connect(applyButton, &QPushButton::clicked, this, &QDialog::accept);

    setTabOrder(m_enableCheck, m_list);
    setTabOrder(m_list, defaultsButton);
    setTabOrder(defaultsButton, cancelButton);
    setTabOrder(cancelButton, applyButton);
    m_list->setFocus(Qt::OtherFocusReason);
}

QString HwdecPriorityDialog::priorityChain() const
{
    QStringList ids;
    for (int i = 0; i < m_list->count(); ++i) {
        const auto *item = m_list->item(i);
        if (item->checkState() == Qt::Checked) ids.append(item->text());
    }
    return ids.join(QLatin1Char(','));
}

bool HwdecPriorityDialog::hwdecEnabled() const
{
    return m_enableCheck->isChecked();
}

void HwdecPriorityDialog::populateDecoders(QStringList priority)
{
    for (auto &id : priority) id = id.trimmed();
    priority.removeAll(QString());
    priority.removeAll(QStringLiteral("no"));
    priority.removeDuplicates();

    
    auto decoders = priority + availableDecoders();
    decoders.removeDuplicates();
    m_list->clear();
    for (const auto &id : decoders) {
        auto *item = new QListWidgetItem(id, m_list);
        auto flags = item->flags() | Qt::ItemIsUserCheckable | Qt::ItemIsDragEnabled;
        flags.setFlag(Qt::ItemIsDropEnabled, false);
        item->setFlags(flags);
        item->setCheckState(priority.contains(id) ? Qt::Checked : Qt::Unchecked);
    }
}

void HwdecPriorityDialog::restoreDefaults()
{
    populateDecoders(PlayerPreferenceUtils::defaultHardwareDecoders());
    m_enableCheck->setChecked(true);
}

QStringList HwdecPriorityDialog::availableDecoders()
{
#ifdef Q_OS_WIN
    return {QStringLiteral("d3d11va"), QStringLiteral("dxva2"),
            QStringLiteral("cuda"),   QStringLiteral("nvdec"),
            QStringLiteral("d3d11va-copy"), QStringLiteral("dxva2-copy"),
            QStringLiteral("cuda-copy"), QStringLiteral("nvdec-copy"), QStringLiteral("auto"),
            QStringLiteral("auto-safe"), QStringLiteral("auto-copy")};
#elif defined(Q_OS_LINUX)
    return {QStringLiteral("vaapi"),  QStringLiteral("nvdec"),
            QStringLiteral("vdpau"),  QStringLiteral("cuda"),
            QStringLiteral("vaapi-copy"), QStringLiteral("nvdec-copy"),
            QStringLiteral("auto"),   QStringLiteral("auto-safe"), QStringLiteral("auto-copy")};
#else
    return {QStringLiteral("videotoolbox"), QStringLiteral("videotoolbox-copy"),
            QStringLiteral("auto"),         QStringLiteral("auto-safe"), QStringLiteral("auto-copy")};
#endif
}
