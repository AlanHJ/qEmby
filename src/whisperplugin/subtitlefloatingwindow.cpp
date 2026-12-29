#include "subtitlefloatingwindow.h"
#include "aisubtitleconfig.h"
#include "subtitlecolorpicker.h"
#include "../plugins/pluginsettingsapi.h"

#include <QApplication>
#include <QCursor>
#include <QFont>
#include <QFontMetrics>
#include <QFrame>
#include <QGlyphRun>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QIcon>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QRawFont>
#include <QResizeEvent>
#include <QScreen>
#include <QSizeGrip>
#include <QTextLayout>
#include <QTextFormat>
#include <QtMath>
#include <QTimer>
#include <QVBoxLayout>
#include <QWindow>

SubtitleFloatingWindow::SubtitleFloatingWindow(QWidget *parent, const QEmbyPluginSettings::Ui &ui)
    : QWidget(parent, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus),
      m_ui(ui), m_toolbar(new QWidget(this)), m_bold(ui.createButton(m_toolbar, tr("B"))),
      m_italic(ui.createButton(m_toolbar, tr("I"))),
      m_pin(ui.createButton(m_toolbar, {})),
      m_textColor(new SubtitleColorPicker(ui, m_appearance.textColor, m_toolbar, true)), m_grip(new QSizeGrip(this))
{
    setObjectName(QStringLiteral("AiSubtitleFloatingWindow"));
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setMinimumSize(260, 70);
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(8, 5, 8, 4);
    layout->setSpacing(0);
    m_toolbar->setObjectName(QStringLiteral("aiSubtitleFloatingToolbar"));
    m_toolbar->setAttribute(Qt::WA_StyledBackground);
    m_toolbar->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    auto *tools = new QHBoxLayout(m_toolbar);
    tools->setContentsMargins(6, 4, 6, 4);
    tools->setSpacing(3);
    const auto addSeparator = [tools, this] {
        tools->addSpacing(3);
        auto *line = new QFrame(m_toolbar);
        line->setObjectName(QStringLiteral("aiSubtitleFloatingSeparator"));
        line->setFixedSize(1, 14);
        tools->addWidget(line, 0, Qt::AlignVCenter);
        tools->addSpacing(3);
    };
    const auto addButton = [&ui, tools, this](const QString &label, const QString &icon, QPushButton *button = nullptr) {
        if (!button) button = ui.createButton(m_toolbar, {});
        button->setObjectName(QStringLiteral("aiSubtitleFloatingButton"));
        button->setProperty("toolbarIcon", icon);
        button->setIconSize(QSize(15, 15));
        button->setFixedSize(26, 26);
        button->setFocusPolicy(Qt::NoFocus);
        button->setCursor(Qt::PointingHandCursor);
        button->setAccessibleName(label);
        button->setToolTip(label);
        tools->addWidget(button, 0, Qt::AlignVCenter);
        return button;
    };
    auto *smaller = addButton(tr("Decrease subtitle size"), QStringLiteral(":/svg/dark/minus.svg"));
    auto *larger = addButton(tr("Increase subtitle size"), QStringLiteral(":/svg/dark/plus.svg"));
    addSeparator();
    const auto addFontStyle = [this, addButton](QPushButton *button, const QString &label,
                                               bool SubtitleAppearance::*member) {
        addButton(label, {}, button);
        button->setCheckable(true);
        auto font = button->font();
        font.setBold(member == &SubtitleAppearance::bold);
        font.setItalic(member == &SubtitleAppearance::italic);
        button->setFont(font);
        connect(button, &QPushButton::clicked, this, [member](bool checked) {
            auto appearance = SubtitleAppearance::load();
            if (!appearance.floating) return;
            appearance.*member = checked;
            appearance.save();
        });
    };
    addFontStyle(m_bold, tr("Bold"), &SubtitleAppearance::bold);
    addFontStyle(m_italic, tr("Italic"), &SubtitleAppearance::italic);
    auto *colorButton = m_textColor->focusProxy();
    colorButton->setObjectName(QStringLiteral("aiSubtitleFloatingButton"));
    colorButton->setToolTip(tr("Text color"));
    colorButton->setAccessibleName(tr("Text color"));
    colorButton->setFixedSize(26, 26);
    colorButton->setFocusPolicy(Qt::NoFocus);
    colorButton->setCursor(Qt::PointingHandCursor);
    tools->addWidget(m_textColor, 0, Qt::AlignVCenter);
    addSeparator();
    addButton(tr("Keep the floating window on top"), QStringLiteral(":/svg/dark/pin.svg"), m_pin);
    m_pin->setCheckable(true);
    auto *settings = addButton(tr("Floating subtitle settings"), QStringLiteral(":/svg/dark/settings.svg"));
    auto *embed = addButton(tr("Switch to subtitles inside the video"), QStringLiteral(":/svg/dark/window-player.svg"));
    auto *lock = ui.createButton(m_toolbar, tr("Lock"));
    addButton(tr("Lock the floating window. Unlock it in AI Subtitle Settings."), {}, lock);
    lock->setProperty("textAction", true);
    lock->setMinimumSize(0, 26);
    lock->setMaximumSize(QWIDGETSIZE_MAX, 26);
    lock->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    refreshToolbarIcons();
    layout->addWidget(m_toolbar, 0, Qt::AlignHCenter);
    layout->addStretch(1);
    layout->addWidget(m_grip, 0, Qt::AlignRight);
    const auto margins = layout->contentsMargins();
    m_toolbar->ensurePolished();
    setMinimumWidth(qMax(minimumWidth(), m_toolbar->sizeHint().width() + margins.left() + margins.right()));
    updateControls();

    const auto resizeText = [](int step) {
        auto appearance = SubtitleAppearance::load();
        if (!appearance.floating) return;
        appearance.size = qBound(12, appearance.size + step, 96);
        appearance.save();
    };
    connect(smaller, &QPushButton::clicked, this, [resizeText] { resizeText(-2); });
    connect(larger, &QPushButton::clicked, this, [resizeText] { resizeText(2); });
    connect(m_textColor, &SubtitleColorPicker::colorChanged, this, [](const QColor &color) {
        auto appearance = SubtitleAppearance::load();
        if (!appearance.floating) return;
        appearance.textColor = color;
        appearance.save();
    });
    connect(m_textColor, &SubtitleColorPicker::popupVisibilityChanged, this, [this](bool visible) {
        m_colorPickerOpen = visible;
        if (visible) {
            updateControls();
            return;
        }
        QTimer::singleShot(0, this, [this] {
            auto *underPointer = QApplication::widgetAt(QCursor::pos());
            m_hovered = underPointer && (underPointer == this || isAncestorOf(underPointer));
            updateControls();
        });
    });
    connect(m_pin, &QPushButton::clicked, this, [](bool pinned) {
        auto appearance = SubtitleAppearance::load();
        if (!appearance.floating) return;
        appearance.pinned = pinned;
        appearance.save();
    });
    connect(settings, &QPushButton::clicked, this, &SubtitleFloatingWindow::appearanceSettingsRequested);
    connect(lock, &QPushButton::clicked, this, [] {
        auto appearance = SubtitleAppearance::load();
        if (!appearance.floating) return;
        appearance.locked = true;
        appearance.save();
    });
    connect(embed, &QPushButton::clicked, this, [] {
        SubtitleAppearance::setFloatingMode(false);
    });

    const auto saved = AiSubtitleConfig::get<QByteArray>(AiSubtitleConfig::SubtitleWindowGeometry);
    if (!saved.isEmpty() && restoreGeometry(saved)) return;
    auto *target = parent ? parent->screen() : QGuiApplication::primaryScreen();
    if (target) {
        const auto area = target->availableGeometry();
        resize(qMin(680, area.width()), 94);
        move(area.center().x() - width() / 2, area.bottom() - height() - 65);
    }
}

void SubtitleFloatingWindow::refreshToolbarIcons()
{
    for (auto *button : m_toolbar->findChildren<QPushButton *>(QString(), Qt::FindDirectChildrenOnly)) {
        const auto path = button->property("toolbarIcon").toString();
        if (!path.isEmpty()) button->setIcon(QIcon(path));
    }
}

SubtitleFloatingWindow::~SubtitleFloatingWindow()
{
    if (isVisible()) AiSubtitleConfig::set(AiSubtitleConfig::SubtitleWindowGeometry, saveGeometry());
}

void SubtitleFloatingWindow::apply(const SubtitleAppearance &appearance)
{
    m_appearance = appearance;
    m_bold->setChecked(appearance.bold);
    m_italic->setChecked(appearance.italic);
    m_pin->setChecked(appearance.pinned);
    m_textColor->setColor(appearance.textColor);
    setWindowFlag(Qt::WindowStaysOnTopHint, appearance.pinned);
    setWindowFlag(Qt::WindowTransparentForInput, appearance.locked);
    updateControls();
    updateMinimumHeight();
    update();
}

void SubtitleFloatingWindow::showSubtitle(const QString &text, const QString &source, bool keepAvailable)
{
    if (text.isEmpty() && source.isEmpty() && (!keepAvailable || m_appearance.locked)) {
        hide();
        return;
    }
    m_text = text;
    m_text.remove('\r');
    m_sourceStart = -1;
    if (!source.isEmpty()) {
        if (!m_text.isEmpty()) m_text += QLatin1Char('\n');
        m_sourceStart = m_text.size();
        m_text += source;
        m_text.remove('\r');
    }
    setAccessibleName(m_text);
    updateMinimumHeight();
    update();
    observePlayerWindow();
    show();
}

void SubtitleFloatingWindow::observePlayerWindow()
{
    auto *playerWindow = parentWidget() ? parentWidget()->window() : nullptr;
    if (m_playerWindow == playerWindow) return;
    if (m_playerWindow) m_playerWindow->removeEventFilter(this);
    m_playerWindow = playerWindow;
    if (m_playerWindow) m_playerWindow->installEventFilter(this);
    raiseAboveFullscreenPlayer();
}

bool SubtitleFloatingWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (watched == m_playerWindow.data() && (event->type() == QEvent::WindowStateChange ||
        event->type() == QEvent::WindowActivate || event->type() == QEvent::WinIdChange)) {
        QTimer::singleShot(0, this, &SubtitleFloatingWindow::raiseAboveFullscreenPlayer);
    }
    return QWidget::eventFilter(watched, event);
}

void SubtitleFloatingWindow::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    QTimer::singleShot(0, this, &SubtitleFloatingWindow::raiseAboveFullscreenPlayer);
}

void SubtitleFloatingWindow::raiseAboveFullscreenPlayer()
{
    if (!m_appearance.pinned || !isVisible() || !m_playerWindow || !m_playerWindow->isFullScreen()) return;
    auto *overlay = windowHandle();
    auto *player = m_playerWindow->windowHandle();
    if (overlay && player && overlay->transientParent() != player) overlay->setTransientParent(player);
    raise();
}

void SubtitleFloatingWindow::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    painter.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing);
    auto background = m_appearance.backgroundColor;
    
    background.setAlpha(m_text.isEmpty() ? 1 : qMax(m_appearance.locked ? 0 : 1,
        qRound(m_appearance.backgroundOpacity * 255.0 / 100.0)));
    const bool showFrameHint = !m_appearance.locked && (m_hovered || m_colorPickerOpen);
    painter.setPen(showFrameHint ? QPen(QColor(186, 207, 234, 52), 1.0) : Qt::NoPen);
    painter.setBrush(background);
    painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 12, 12);
    if (m_text.isEmpty()) return;

    const int top = m_appearance.locked ? 8 : m_toolbar->sizeHint().height() + 10;
    const QRectF area = QRectF(rect()).adjusted(16, top, -16, m_appearance.locked ? -8 : -16);
    QTextLayout layout(QString(), subtitleFont(), this);
    const qreal height = layoutSubtitle(layout, area.width());
    const QPointF origin(area.left(), area.top() + qMax(qreal{0}, (area.height() - height) / 2));
    painter.setClipRect(rect());

    QPainterPath glyphs;
    glyphs.setFillRule(Qt::WindingFill);
    for (const auto &run : layout.glyphRuns()) {
        const auto font = run.rawFont();
        const auto indexes = run.glyphIndexes();
        const auto positions = run.positions();
        for (qsizetype i = 0; i < qMin(indexes.size(), positions.size()); ++i) {
            auto path = font.pathForGlyph(indexes.at(i));
            path.translate(origin + positions.at(i));
            glyphs.addPath(path);
        }
    }
    if (m_appearance.shadow > 0) {
        painter.fillPath(glyphs.translated(m_appearance.shadow, m_appearance.shadow), m_appearance.shadowColor);
    }
    if (m_appearance.outline > 0) {
        painter.strokePath(glyphs, QPen(m_appearance.outlineColor, m_appearance.outline * 2, Qt::SolidLine,
                                        Qt::RoundCap, Qt::RoundJoin));
    }
    painter.fillPath(glyphs, m_appearance.textColor);
    painter.setPen(m_appearance.textColor);
    layout.draw(&painter, origin);
}

QFont SubtitleFloatingWindow::subtitleFont() const
{
    auto result = font();
    if (!m_appearance.fontFamily.isEmpty()) result.setFamily(m_appearance.fontFamily);
    result.setPixelSize(m_appearance.size);
    result.setBold(m_appearance.bold);
    result.setItalic(m_appearance.italic);
    return result;
}

qreal SubtitleFloatingWindow::layoutSubtitle(QTextLayout &layout, qreal width) const
{
    QString text = m_text;
    text.replace(QLatin1Char('\n'), QChar::LineSeparator);
    layout.setText(text);
    if (m_sourceStart >= 0) {
        QTextLayout::FormatRange range;
        range.start = m_sourceStart;
        range.length = text.size() - m_sourceStart;
        range.format.setProperty(QTextFormat::FontPixelSize, m_appearance.bilingualSourceSize());
        layout.setFormats({range});
    }
    QTextOption option;
    option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    option.setAlignment(m_appearance.alignment == 0 ? Qt::AlignLeft
        : m_appearance.alignment == 2 ? Qt::AlignRight : Qt::AlignHCenter);
    layout.setTextOption(option);
    layout.beginLayout();
    qreal height = 0;
    for (auto line = layout.createLine(); line.isValid(); line = layout.createLine()) {
        line.setLineWidth(width);
        line.setPosition({0, height});
        height += line.height();
    }
    layout.endLayout();
    return height;
}

void SubtitleFloatingWindow::updateMinimumHeight()
{
    const int toolbarSpace = m_appearance.locked ? 0 : m_toolbar->sizeHint().height() + 14;
    const QFontMetrics metrics(subtitleFont(), this);
    QTextLayout layout(QString(), subtitleFont(), this);
    const int textHeight = qCeil(layoutSubtitle(layout, qMax(1, width() - 32)));
    setMinimumHeight(qMax(70, toolbarSpace + qMax(metrics.height(), textHeight) + 20));
}

void SubtitleFloatingWindow::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    if (event->oldSize().width() != event->size().width()) updateMinimumHeight();
}

void SubtitleFloatingWindow::enterEvent(QEnterEvent *event)
{
    QWidget::enterEvent(event);
    m_hovered = true;
    updateControls();
}

void SubtitleFloatingWindow::leaveEvent(QEvent *event)
{
    QWidget::leaveEvent(event);
    m_hovered = false;
    updateControls();
}

void SubtitleFloatingWindow::updateControls()
{
    const bool showControls = !m_appearance.locked && (m_hovered || m_colorPickerOpen);
    m_toolbar->setVisible(showControls);
    m_grip->setVisible(showControls);
    update();
}

void SubtitleFloatingWindow::mousePressEvent(QMouseEvent *event)
{
    if (event->button() != Qt::LeftButton) return;
    if (windowHandle() && windowHandle()->startSystemMove()) return;
    m_dragOrigin = event->globalPosition().toPoint() - frameGeometry().topLeft();
    m_dragging = true;
}

void SubtitleFloatingWindow::mouseMoveEvent(QMouseEvent *event)
{
    if (m_dragging && (event->buttons() & Qt::LeftButton))
        move(event->globalPosition().toPoint() - m_dragOrigin);
}

void SubtitleFloatingWindow::mouseReleaseEvent(QMouseEvent *)
{
    m_dragging = false;
}

void SubtitleFloatingWindow::hideEvent(QHideEvent *event)
{
    m_dragging = false;
    m_hovered = false;
    m_textColor->closePopup();
    updateControls();
    AiSubtitleConfig::set(AiSubtitleConfig::SubtitleWindowGeometry, saveGeometry());
    QWidget::hideEvent(event);
}
