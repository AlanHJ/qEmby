#include "pageabout.h"
#include "../../components/flowlayout.h"
#include "../../components/licensesdialog.h"
#include "../../components/modernmessagebox.h"
#include "../../components/moderntoast.h"
#include "../../components/updatedialog.h"
#include "../../components/updateprogressdialog.h"
#include "../../managers/updatemanager.h"
#include <QCoreApplication>
#include <QDebug>
#include <QDesktopServices>
#include <QEvent>
#include <QFrame>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSizePolicy>
#include <QUrl>
#include <QVBoxLayout>
#include <QVector>
#include <QtMath>

namespace
{

constexpr int kThanksAvatarSize = 26;
constexpr int kThanksPanelMaxWidth = 560;

struct ThanksEntry
{
    QString name;
    QString contribution;
    QString initials;
    QString profileUrl;
    QString avatarPath;
};

QPixmap createCircularAvatarPixmap(const QString &resourcePath, int logicalSize, qreal dpr)
{
    if (resourcePath.isEmpty() || logicalSize <= 0)
    {
        return {};
    }

    const QPixmap source(resourcePath);
    if (source.isNull())
    {
        return {};
    }

    const qreal effectiveDpr = qMax<qreal>(dpr, 2.0);
    const int pixelSize = qCeil(logicalSize * effectiveDpr);
    const QSize targetPixelSize(pixelSize, pixelSize);
    const QPixmap scaled =
        source.scaled(targetPixelSize, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    const QRect sourceRect((scaled.width() - pixelSize) / 2,
                           (scaled.height() - pixelSize) / 2,
                           pixelSize,
                           pixelSize);

    QPixmap result(targetPixelSize);
    result.fill(Qt::transparent);

    QPainter painter(&result);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, true);

    QPainterPath clipPath;
    clipPath.addEllipse(QRectF(0.0, 0.0, pixelSize, pixelSize));
    painter.setClipPath(clipPath);
    painter.drawPixmap(QRect(0, 0, pixelSize, pixelSize), scaled, sourceRect);
    painter.setClipping(false);
    const qreal ringWidth = qMax<qreal>(1.0, effectiveDpr * 0.6);
    painter.setPen(QPen(QColor(148, 163, 184, 76), ringWidth));
    painter.setBrush(Qt::NoBrush);
    const qreal inset = ringWidth * 0.5;
    painter.drawEllipse(QRectF(inset, inset, pixelSize - ringWidth, pixelSize - ringWidth));
    painter.end();

    result.setDevicePixelRatio(effectiveDpr);
    return result;
}

class ThanksCardsWidget : public QWidget
{
public:
    explicit ThanksCardsWidget(QWidget *parent = nullptr) : QWidget(parent)
    {
        QSizePolicy policy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        policy.setHeightForWidth(true);
        setSizePolicy(policy);
    }

    bool hasHeightForWidth() const override
    {
        return layout() && layout()->hasHeightForWidth();
    }

    int heightForWidth(int width) const override
    {
        if (const QLayout *l = layout(); l && l->hasHeightForWidth())
        {
            return l->heightForWidth(width);
        }
        return QWidget::heightForWidth(width);
    }

    QSize sizeHint() const override
    {
        const auto *flow = dynamic_cast<const FlowLayout *>(layout());
        if (!flow || flow->count() == 0)
        {
            return QWidget::sizeHint();
        }

        const int hSpace = qMax(0, flow->horizontalSpacing());
        const QMargins margins = flow->contentsMargins();
        int singleLineWidth = margins.left() + margins.right();
        int visibleCount = 0;
        for (int i = 0; i < flow->count(); ++i)
        {
            const QLayoutItem *item = flow->itemAt(i);
            if (!item)
            {
                continue;
            }
            if (const QWidget *w = item->widget(); w && w->isHidden())
            {
                continue;
            }
            if (visibleCount > 0)
            {
                singleLineWidth += hSpace;
            }
            singleLineWidth += item->sizeHint().width();
            ++visibleCount;
        }

        const int preferredWidth =
            qMax(flow->minimumSize().width(), qMin(singleLineWidth, kThanksPanelMaxWidth));
        const int effectiveWidth =
            (width() > 0) ? qMin(width(), kThanksPanelMaxWidth) : preferredWidth;
        return QSize(preferredWidth, flow->heightForWidth(effectiveWidth));
    }

protected:
    void resizeEvent(QResizeEvent *event) override
    {
        QWidget::resizeEvent(event);
        if (const QLayout *l = layout(); l && l->hasHeightForWidth() && width() > 0)
        {
            const int neededHeight = l->heightForWidth(width());
            if (minimumHeight() != neededHeight)
            {
                setMinimumHeight(neededHeight);
                updateGeometry();
            }
        }
    }
};

} 

PageAbout::PageAbout(QEmbyCore *core, QWidget *parent) : SettingsPageBase(core, tr("About"), parent)
{
    m_mainLayout->addStretch(1);

    m_logoLabel = new QLabel(this);
    QPixmap logoPixmap(":/svg/qemby_logo.svg");
    if (!logoPixmap.isNull())
    {
        m_logoLabel->setPixmap(logoPixmap.scaled(80, 80, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    }
    m_logoLabel->setAlignment(Qt::AlignCenter);
    m_logoLabel->setObjectName("AboutLogoLabel");
    m_logoLabel->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_logoLabel->setCursor(Qt::PointingHandCursor);
    m_logoLabel->setToolTip(tr("Check for Updates"));
    m_logoLabel->installEventFilter(this);
    m_mainLayout->addWidget(m_logoLabel, 0, Qt::AlignHCenter);

    m_appNameLabel = new QLabel(tr("qEmby"), this);
    m_appNameLabel->setAlignment(Qt::AlignCenter);
    m_appNameLabel->setObjectName("AboutAppNameLabel");
    m_appNameLabel->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
    m_appNameLabel->setCursor(Qt::PointingHandCursor);
    m_appNameLabel->setToolTip(tr("Check for Updates"));
    m_appNameLabel->installEventFilter(this);
    m_mainLayout->addWidget(m_appNameLabel, 0, Qt::AlignHCenter);

    QString versionStr = QCoreApplication::applicationVersion();
    if (versionStr.isEmpty())
    {
        versionStr = "0.0.6";
    }
    m_versionLabel = new QLabel(tr("Version %1").arg(versionStr), this);
    m_versionLabel->setAlignment(Qt::AlignCenter);
    m_versionLabel->setObjectName("AboutVersionLabel");
    m_versionLabel->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
    m_versionLabel->setCursor(Qt::PointingHandCursor);
    m_versionLabel->setToolTip(tr("Check for Updates"));
    m_versionLabel->installEventFilter(this);
    m_mainLayout->addWidget(m_versionLabel, 0, Qt::AlignHCenter);

    auto *updateManager = UpdateManager::instance();
    connect(updateManager, &UpdateManager::noUpdateAvailable, this,
            [](UpdateManager::CheckMode mode)
            {
                if (mode == UpdateManager::CheckMode::Manual)
                {
                    ModernToast::showMessage(PageAbout::tr("You are using the latest version"), 2200);
                }
            });
    connect(updateManager, &UpdateManager::checkFailed, this,
            [this](const QString &error, UpdateManager::CheckMode mode)
            {
                if (mode == UpdateManager::CheckMode::Manual)
                {
                    ModernMessageBox::warning(window(), tr("Update Check Failed"), error);
                }
            });
    connect(updateManager, &UpdateManager::updateAvailable, this,
            [this](const UpdateInfo &info, UpdateManager::CheckMode mode)
            {
                if (mode != UpdateManager::CheckMode::Manual)
                {
                    return;
                }

                UpdateDialog dialog(info, UpdateDialog::Mode::Manual, window());
                dialog.exec();
                if (dialog.decision() != UpdateDialog::Decision::Update)
                {
                    return;
                }
                UpdateProgressDialog::startUpdate(info, window());
            });

    m_authorLabel = new QLabel(tr("© 2026 AlanHJ. All rights reserved."), this);
    m_authorLabel->setAlignment(Qt::AlignCenter);
    m_authorLabel->setObjectName("AboutAuthorLabel");
    m_mainLayout->addWidget(m_authorLabel);

    m_linkLabel = new QLabel(this);
    m_linkLabel->setText(QString("<a href=\"https://github.com/AlanHJ/qEmby\">%1</a> &nbsp;|&nbsp; "
                                 "<a href=\"https://github.com/AlanHJ/qEmby/issues\">%2</a>")
                             .arg(tr("GitHub Repository"))
                             .arg(tr("Report an Issue")));
    m_linkLabel->setOpenExternalLinks(true);
    m_linkLabel->setAlignment(Qt::AlignCenter);
    m_linkLabel->setObjectName("AboutLinkLabel");
    m_mainLayout->addWidget(m_linkLabel);

    QFrame *line = new QFrame(this);
    line->setFrameShape(QFrame::HLine);
    line->setFrameShadow(QFrame::Plain);
    line->setObjectName("AboutSeparatorLine");
    m_mainLayout->addWidget(line);

    m_licenseLabel = new QLabel(tr("This project is open-source software built with Qt 6 and modern C++.\n"
                                   "Special thanks to the Emby and Jellyfin communities for their fantastic APIs."),
                                this);
    m_licenseLabel->setAlignment(Qt::AlignCenter);
    m_licenseLabel->setWordWrap(true);
    m_licenseLabel->setObjectName("AboutIntroLabel");
    m_mainLayout->addWidget(m_licenseLabel);

    m_mainLayout->addWidget(createAcknowledgementsPanel(), 0, Qt::AlignHCenter);

    m_mainLayout->addSpacing(25);

    m_licenseBtn = new QPushButton(tr("Open Source Licenses"), this);
    m_licenseBtn->setObjectName("AboutLicenseBtn");
    m_licenseBtn->setCursor(Qt::PointingHandCursor);
    connect(m_licenseBtn, &QPushButton::clicked, this, &PageAbout::showLicensesDialog);

    m_mainLayout->addWidget(m_licenseBtn, 0, Qt::AlignHCenter);

    m_mainLayout->addStretch(2);
}

bool PageAbout::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::MouseButtonRelease &&
        (watched == m_logoLabel || watched == m_appNameLabel ||
         watched == m_versionLabel)) {
        const auto *mouseEvent = static_cast<QMouseEvent *>(event);
        const auto *label = qobject_cast<QLabel *>(watched);
        if (mouseEvent->button() == Qt::LeftButton && label &&
            label->rect().contains(mouseEvent->position().toPoint())) {
            checkForUpdates();
            return true;
        }
    }

    if (auto *widget = qobject_cast<QWidget *>(watched))
    {
        const QString profileUrl = widget->property("profileUrl").toString();
        if (!profileUrl.isEmpty())
        {
            if (event->type() == QEvent::MouseButtonPress)
            {
                const auto *mouseEvent = static_cast<QMouseEvent *>(event);
                if (mouseEvent->button() == Qt::LeftButton)
                {
                    widget->setProperty("thanksPressed", true);
                    return true;
                }
            }
            else if (event->type() == QEvent::MouseButtonRelease)
            {
                const auto *mouseEvent = static_cast<QMouseEvent *>(event);
                const bool wasPressed = widget->property("thanksPressed").toBool();
                widget->setProperty("thanksPressed", false);
                if (wasPressed && mouseEvent->button() == Qt::LeftButton &&
                    widget->rect().contains(mouseEvent->position().toPoint()))
                {
                    QDesktopServices::openUrl(QUrl(profileUrl));
                    return true;
                }
            }
        }
    }

    return SettingsPageBase::eventFilter(watched, event);
}

void PageAbout::checkForUpdates()
{
    UpdateManager *manager = UpdateManager::instance();
    if (manager->isChecking(UpdateManager::CheckMode::Manual))
    {
        ModernToast::showMessage(tr("Checking for updates…"), 1500);
        return;
    }
    ModernToast::showMessage(tr("Checking for updates…"), 1200);
    manager->checkForUpdates(UpdateManager::CheckMode::Manual);
}

QWidget *PageAbout::createAcknowledgementsPanel()
{
    auto *thanksPanel = new QFrame(this);
    thanksPanel->setObjectName("AboutThanksPanel");

    auto *thanksLayout = new QVBoxLayout(thanksPanel);
    thanksLayout->setContentsMargins(0, 0, 0, 0);
    thanksLayout->setSpacing(10);

    auto *thanksTitle = new QLabel(tr("Acknowledgements"), thanksPanel);
    thanksTitle->setAlignment(Qt::AlignCenter);
    thanksTitle->setObjectName("AboutThanksTitle");
    thanksLayout->addWidget(thanksTitle);

    auto *thanksSubtitle = new QLabel(tr("People who help qEmby reach more users."), thanksPanel);
    thanksSubtitle->setAlignment(Qt::AlignCenter);
    thanksSubtitle->setObjectName("AboutThanksSubtitle");
    thanksLayout->addWidget(thanksSubtitle);

    auto *cardsWidget = new ThanksCardsWidget(thanksPanel);
    cardsWidget->setObjectName("AboutThanksCards");
    auto *cardsLayout = new FlowLayout(cardsWidget, 0, 8, 8);
    cardsLayout->setHorizontalAlignment(Qt::AlignHCenter);

    const QVector<ThanksEntry> thanksEntries = {
        {QStringLiteral("Arkoth79"), tr("French translation"), QStringLiteral("A"),
         QStringLiteral("https://github.com/Arkoth79"), QString()},
        {QStringLiteral("RainThings"), tr("D3D11 zero-copy & Anime4K"), QStringLiteral("R"),
         QStringLiteral("https://github.com/RainThings"),
         QStringLiteral(":/images/contributors/rainthings.jpg")},
    };
    for (const auto &entry : thanksEntries)
    {
        auto *card = new QFrame(cardsWidget);
        card->setObjectName("AboutThanksCard");
        card->setAttribute(Qt::WA_StyledBackground, true);
        if (!entry.profileUrl.isEmpty())
        {
            card->setAttribute(Qt::WA_Hover, true);
            card->setCursor(Qt::PointingHandCursor);
            card->setToolTip(entry.profileUrl);
            card->setProperty("profileUrl", entry.profileUrl);
            card->installEventFilter(this);
        }

        auto *cardLayout = new QHBoxLayout(card);
        cardLayout->setContentsMargins(6, 4, 10, 4);
        cardLayout->setSpacing(8);

        auto *avatarLabel = new QLabel(card);
        avatarLabel->setFixedSize(kThanksAvatarSize, kThanksAvatarSize);
        avatarLabel->setAlignment(Qt::AlignCenter);
        const QPixmap avatarPixmap =
            createCircularAvatarPixmap(entry.avatarPath, kThanksAvatarSize, devicePixelRatioF());
        if (!avatarPixmap.isNull())
        {
            avatarLabel->setProperty("hasAvatarImage", true);
            avatarLabel->setPixmap(avatarPixmap);
        }
        else
        {
            avatarLabel->setText(entry.initials);
        }
        avatarLabel->setObjectName("AboutThanksAvatar");
        avatarLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
        cardLayout->addWidget(avatarLabel, 0, Qt::AlignVCenter);

        auto *textLayout = new QVBoxLayout();
        textLayout->setContentsMargins(0, 0, 0, 0);
        textLayout->setSpacing(1);

        auto *nameLabel = new QLabel(entry.name, card);
        nameLabel->setObjectName("AboutThanksName");
        nameLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
        textLayout->addWidget(nameLabel);

        auto *roleLabel = new QLabel(entry.contribution, card);
        roleLabel->setObjectName("AboutThanksRole");
        roleLabel->setAttribute(Qt::WA_TransparentForMouseEvents, true);
        textLayout->addWidget(roleLabel);

        cardLayout->addLayout(textLayout);
        cardsLayout->addWidget(card);
    }

    thanksLayout->addWidget(cardsWidget);
    return thanksPanel;
}

void PageAbout::showLicensesDialog()
{
    LicensesDialog dialog(this->window());
    dialog.exec();
}
