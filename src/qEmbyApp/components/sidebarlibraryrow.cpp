#include "sidebarlibraryrow.h"
#include "elidedlabel.h"
#include "../managers/thememanager.h"
#include <config/config_keys.h>
#include <config/configstore.h>
#include <QDebug>
#include <QEnterEvent>
#include <QHash>
#include <QStyle>
#include <QSizePolicy>
#include <QHBoxLayout>
#include <QPushButton>
#include <QStringList>

namespace {
const QHash<QString, QString> kLibraryIcons{
    {"movies", ":/svg/light/library-film.svg"},
    {"tvshows", ":/svg/light/video-output.svg"},
    {"livetv", ":/svg/light/video-output.svg"},
    {"music", ":/svg/light/library-music.svg"},
    {"photos", ":/svg/light/library-photos.svg"},
    {"homevideos", ":/svg/light/library-photos.svg"},
    {"playlists", ":/svg/light/library-playlist.svg"},
    {"boxsets", ":/svg/light/folder-stack.svg"},
};
}

SidebarLibraryRow::SidebarLibraryRow(QString serverId, QString libraryId,
                                     const QString &collectionType, const QString &title,
                                     bool pinned, QWidget *parent)
    : QWidget(parent), m_serverId(serverId), m_libraryId(libraryId),
      m_iconPath(kLibraryIcons.value(collectionType.toLower(), QStringLiteral(":/svg/light/folder.svg")))
{
    auto *layout = new QHBoxLayout(this);
    m_icon = new QLabel(this);
    m_icon->setObjectName("sidebar-library-icon");
    m_icon->setAlignment(Qt::AlignCenter);
    m_icon->setAttribute(Qt::WA_TransparentForMouseEvents);
    layout->addWidget(m_icon);
    m_name = new ElidedLabel(this);
    m_name->setObjectName("sidebar-library-name");
    m_name->setTextFormat(Qt::PlainText);
    m_name->setFullText(title);
    m_name->setMinimumWidth(0);
    m_name->setAttribute(Qt::WA_TransparentForMouseEvents);
    layout->addWidget(m_name, 1);
    m_visibilityButton = new QPushButton(this);
    m_visibilityButton->setObjectName("sidebar-library-visibility");
    m_visibilityButton->setCursor(Qt::PointingHandCursor);
    m_visibilityButton->setFocusPolicy(Qt::NoFocus);
    auto buttonPolicy = m_visibilityButton->sizePolicy();
    buttonPolicy.setRetainSizeWhenHidden(true);
    m_visibilityButton->setSizePolicy(buttonPolicy);
    m_visibilityButton->hide();
    layout->addWidget(m_visibilityButton, 0, Qt::AlignVCenter);
    setPinned(pinned);
    connect(m_visibilityButton, &QPushButton::clicked, this, [this]() {
        const QString key = ConfigKeys::forServer(m_serverId, ConfigKeys::HiddenHomeLibraries);
        auto *store = ConfigStore::instance();
        QStringList hidden = store->get<QStringList>(key);
        const bool visible = hidden.contains(m_libraryId);
        hidden.removeAll(m_libraryId);
        if (!visible) hidden.append(m_libraryId);
        qDebug() << "[SidebarLibraryRow] Home visibility changed"
                 << "| libraryId=" << m_libraryId << "| visible=" << visible;
        store->set(key, hidden);
    });
    connect(ConfigStore::instance(), &ConfigStore::valueChanged, this,
            [this](const QString &key, const QVariant &) {
        if (key == ConfigKeys::forServer(m_serverId, ConfigKeys::HiddenHomeLibraries))
            refreshVisibility();
    });
    connect(ThemeManager::instance(), &ThemeManager::themeChanged, this,
            [this]() { refreshIcon(); refreshVisibility(); });
    refreshVisibility();
}

void SidebarLibraryRow::setPinned(bool pinned)
{
    m_pinned = pinned;
    layout()->setContentsMargins(pinned ? QMargins(6, 0, 2, 0) : QMargins(4, 0, 2, 0));
    layout()->setSpacing(pinned ? 6 : 3);
    m_icon->setFixedWidth(pinned ? 16 : 18);
    m_visibilityButton->setFixedSize(pinned ? 16 : 20, 20);
    m_visibilityButton->setIconSize(pinned ? QSize(11, 11) : QSize(14, 14));
    refreshIcon();
}

void SidebarLibraryRow::setSelected(bool selected)
{
    if (m_selected == selected)
        return;
    m_selected = selected;
    setProperty("activeLibrary", selected);
    for (QLabel *label : QList<QLabel *>{m_icon, m_name}) {
        label->style()->unpolish(label);
        label->style()->polish(label);
        label->update();
    }
    refreshIcon();
}

void SidebarLibraryRow::refreshIcon()
{
    m_icon->ensurePolished();
    const int side = m_icon->width();
    const auto color = m_icon->palette().color(QPalette::WindowText);
    m_icon->setPixmap(ThemeManager::getAdaptiveIcon(m_iconPath, color)
                          .pixmap(QSize(side, side), devicePixelRatioF()));
}

QSize SidebarLibraryRow::sizeHint() const
{
    return QSize(0, m_pinned ? 34 : 40);
}

void SidebarLibraryRow::refreshVisibility()
{
    const bool hidden = ConfigStore::instance()->get<QStringList>(
        ConfigKeys::forServer(m_serverId, ConfigKeys::HiddenHomeLibraries)).contains(m_libraryId);
    m_visibilityButton->setIcon(ThemeManager::getAdaptiveIcon(
        hidden ? ":/svg/light/eye-off.svg" : ":/svg/light/eye.svg"));
    const QString action = hidden ? tr("Show on home page") : tr("Hide from home page");
    m_visibilityButton->setToolTip(action);
    m_visibilityButton->setAccessibleName(action);
}

void SidebarLibraryRow::enterEvent(QEnterEvent *event)
{
    QWidget::enterEvent(event);
    m_visibilityButton->show();
}

void SidebarLibraryRow::leaveEvent(QEvent *event)
{
    QWidget::leaveEvent(event);
    m_visibilityButton->hide();
}
