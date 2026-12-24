#include "pageplugins.h"

#include "../../components/pluginsettingsheader.h"
#include "../../components/modernswitch.h"
#include "../../components/settingscard.h"
#include "../../components/settingssubpanel.h"
#include "../../managers/pluginhost.h"
#include "../../utils/pluginsettingsutils.h"
#include "../../../plugins/aisubtitlesplugin.h"
#include "../../../plugins/pluginplaybackhudapi.h"
#include <QCoreApplication>
#include <QDebug>
#include <QElapsedTimer>
#include <QEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QStyle>
#include <QTimer>

PagePlugins::PagePlugins(QEmbyCore *core, QWidget *parent)
    : SettingsPageBase(core, tr("Plugins"), parent)
{
    QElapsedTimer elapsed;
    elapsed.start();
    const auto settingsIcon = QStringLiteral(":/svg/dark/settings.svg");
    auto installed = PluginHost::installedPluginIds();
    const bool hasAiSubtitles = installed.removeOne(QString::fromLatin1(QEmbyAiSubtitles::PluginId));
    addPlugin(QEmbyAiSubtitles::PluginId, tr("AI subtitles"), QStringLiteral(":/svg/dark/subtitle-lang.svg"),
              tr("Translate existing subtitles or create them from speech using online or local recognition."), hasAiSubtitles);
    for (const auto &id : installed) {
        const auto *hud = PluginHost::playbackHud(id.toUtf8().constData());
        const auto name = hud ? QCoreApplication::translate("PlaybackPlugin", hud->toggleLabel) : id;
        const auto icon = id == QLatin1String("org.qemby.anime4k")
            ? QStringLiteral(":/svg/dark/anime4k.svg") : settingsIcon;
        addPlugin(id, name, icon, {}, true);
    }
    m_mainLayout->addStretch();
    auto *area = scrollArea();
    area->viewport()->installEventFilter(this);
    connect(area->verticalScrollBar(), &QScrollBar::valueChanged, this, &PagePlugins::updateHeaderPositions);
    connect(area->verticalScrollBar(), &QScrollBar::rangeChanged, this, &PagePlugins::updateHeaderPositions);
    updateHeaderPositions();
    qInfo() << "[Plugins] Settings list initialized in" << elapsed.elapsed() << "ms";
}

bool PagePlugins::eventFilter(QObject *watched, QEvent *event)
{
    if ((event->type() == QEvent::Resize || event->type() == QEvent::LayoutRequest) && !m_headerUpdatePending) {
        m_headerUpdatePending = true;
        QTimer::singleShot(0, this, [this] {
            m_headerUpdatePending = false;
            updateHeaderPositions();
        });
    }
    return SettingsPageBase::eventFilter(watched, event);
}

void PagePlugins::updateHeaderPositions()
{
    auto *viewport = scrollArea()->viewport();
    for (const auto &[header, slot] : m_pluginRows) {
        const int height = qMax(header->minimumHeight(), header->minimumSizeHint().height());
        if (slot->minimumHeight() != height) slot->setFixedHeight(height);
        QRect geometry = slot->geometry();
        geometry.setHeight(height);
        const int top = slot->mapTo(viewport, QPoint()).y();
        const int limit = qMax(0, header->parentWidget()->height() - geometry.y() - height);
        const int offset = header->isChecked() ? qBound(0, -top, limit) : 0;
        geometry.translate(0, offset);
        if (header->property("sticky").toBool() != (offset > 0)) {
            header->setProperty("sticky", offset > 0);
            header->style()->unpolish(header);
            header->style()->polish(header);
            header->update();
        }
        header->setGeometry(geometry);
    }
}

void PagePlugins::addPlugin(const QString &id, const QString &name, const QString &icon,
                            const QString &description, bool installed)
{
    const auto status = installed ? tr("Installed") : tr("Not installed");
    auto *row = new QWidget(this);
    auto *toggle = installed ? new ModernSwitch(row) : nullptr;
    auto *header = new PluginSettingsHeader(name, description, status, icon, toggle, row);
    
    auto *headerSlot = new QWidget(row);
    auto *listRow = new QVBoxLayout(row);
    listRow->setContentsMargins(0, 0, 0, 0);
    listRow->setSpacing(0);
    listRow->addWidget(headerSlot);
    m_mainLayout->addWidget(row);
    auto *detailsPanel = new SettingsSubPanel(row);
    auto *details = new QVBoxLayout;
    details->setContentsMargins(0, 10, 0, 0);
    detailsPanel->contentLayout()->addLayout(details);
    listRow->addWidget(detailsPanel);
    header->ensurePolished();
    header->raise();
    m_pluginRows.append({header, headerSlot});
    row->installEventFilter(this);
    if (toggle) {
        toggle->setAccessibleName(tr("Enable %1").arg(name));
        if (PluginHost::playbackHud(id.toUtf8().constData())) {
            PluginHost::observeEnabled(id, toggle, [toggle](bool enabled) { toggle->setChecked(enabled); });
        } else {
            toggle->setToolTip(tr("Playback changes apply when you open a new player."));
        }
        toggle->setChecked(PluginHost::isEnabled(id));
        header->setExpandable(toggle->isChecked());
        connect(toggle, &ModernSwitch::toggled, this, [header, detailsPanel, details, id](bool enabled) {
            PluginHost::setEnabled(id, enabled);
            header->setExpandable(enabled);
            if (!enabled) {
                if (auto *item = details->takeAt(0)) {
                    detailsPanel->setExpandedImmediately(false);
                    item->widget()->deleteLater();
                    delete item;
                }
            }
        });
    }
    connect(header, &QToolButton::toggled, this,
            [this, header, detailsPanel, details, id, installed](bool expanded) {
        if (expanded) {
            for (const auto &pluginRow : m_pluginRows) {
                if (pluginRow.header != header && pluginRow.header->isChecked())
                    pluginRow.header->setChecked(false);
            }
        }
        if (expanded && details->count() == 0) {
            QElapsedTimer elapsed;
            elapsed.start();
            auto *settings = installed ? PluginSettingsUtils::create(id.toUtf8().constData(), detailsPanel) : nullptr;
            if (!settings) {
                settings = new SettingsCard(QStringLiteral(":/svg/dark/settings.svg"),
                    installed ? tr("This plugin has no settings.") : tr("Not installed"),
                    installed ? QString() : tr("Place qEmbyAiSubtitles in the application's plugin folder and restart qEmby."),
                    nullptr, {}, detailsPanel);
            }
            details->addWidget(settings);
            qInfo() << "[Plugins] Settings panel initialized" << id << "in" << elapsed.elapsed() << "ms";
        }
        detailsPanel->setExpanded(expanded);
        updateHeaderPositions();
    });
}
