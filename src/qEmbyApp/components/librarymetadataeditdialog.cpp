#include "librarymetadataeditdialog.h"

#include "elidedlabel.h"
#include "flowlayout.h"
#include "metadatatageditor.h"
#include "moderncombobox.h"
#include "modernswitch.h"
#include "moderntoast.h"
#include "optionaldateedit.h"
#include "slidingstackedwidget.h"
#include "trailingwidgetlineedit.h"
#include "../managers/thememanager.h"
#include "../utils/layoututils.h"

#include <services/admin/adminservice.h>

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QDebug>
#include <QDoubleValidator>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QIntValidator>
#include <QJsonArray>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QShortcut>
#include <QSignalBlocker>
#include <QStyle>
#include <QTimeZone>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <exception>
#include <initializer_list>
#include <utility>

namespace {

constexpr qint64 TicksPerMinute = 600000000LL;

QStringList deduplicateValues(const QStringList& values)
{
    QStringList result;
    for (const QString& value : values) {
        const QString trimmed = value.trimmed();
        if (!trimmed.isEmpty() && !result.contains(trimmed)) {
            result.append(trimmed);
        }
    }
    return result;
}

QJsonArray stringArray(const QStringList& values)
{
    QJsonArray array;
    for (const QString& value : deduplicateValues(values)) {
        array.append(value);
    }
    return array;
}

QJsonArray namedObjectArray(const QStringList& values)
{
    QJsonArray array;
    for (const QString& value : deduplicateValues(values)) {
        QJsonObject object;
        object.insert(QStringLiteral("Name"), value);
        array.append(object);
    }
    return array;
}

QStringList valuesFromValue(const QJsonValue& value)
{
    QStringList values;
    auto appendValue = [&values](QString text) {
        text = text.trimmed();
        if (!text.isEmpty() && !values.contains(text)) {
            values.append(text);
        }
    };

    if (value.isArray()) {
        for (const QJsonValue& entry : value.toArray()) {
            if (entry.isObject()) {
                appendValue(
                    entry.toObject().value(QStringLiteral("Name")).toString());
            } else {
                appendValue(entry.toVariant().toString());
            }
        }
        return values;
    }

    if (value.isObject()) {
        appendValue(value.toObject().value(QStringLiteral("Name")).toString());
        return values;
    }

    appendValue(value.toVariant().toString());
    return values;
}

QString firstNonEmptyValue(const QJsonValue& value)
{
    const QStringList values = valuesFromValue(value);
    return values.isEmpty() ? QString() : values.first();
}

QString compactNumberText(double value, int precision)
{
    QString text = QString::number(value, 'f', precision);
    while (text.contains(QChar('.')) &&
           (text.endsWith(QChar('0')) || text.endsWith(QChar('.')))) {
        if (text.endsWith(QChar('.'))) {
            text.chop(1);
            break;
        }
        text.chop(1);
    }
    return text;
}

QString numberText(const QJsonValue& value)
{
    if (value.isDouble()) {
        return compactNumberText(value.toDouble(), 2);
    }

    return value.toVariant().toString().trimmed();
}

QString minutesTextFromTicks(const QJsonValue& value)
{
    const qint64 ticks = value.toVariant().toLongLong();
    if (ticks <= 0) {
        return {};
    }

    if (ticks % TicksPerMinute == 0) {
        return QString::number(ticks / TicksPerMinute);
    }

    return compactNumberText(
        static_cast<double>(ticks) / static_cast<double>(TicksPerMinute), 1);
}

QString dateOnlyText(QString rawValue)
{
    rawValue = rawValue.trimmed();
    const int separatorIndex = rawValue.indexOf(QChar('T'));
    if (separatorIndex > 0) {
        return rawValue.left(separatorIndex);
    }
    return rawValue;
}

QDateTime parseServerDateTime(QString rawValue)
{
    rawValue = rawValue.trimmed();
    if (rawValue.isEmpty()) {
        return {};
    }

    QDateTime parsed = QDateTime::fromString(rawValue, Qt::ISODateWithMs);
    if (!parsed.isValid()) {
        parsed = QDateTime::fromString(rawValue, Qt::ISODate);
    }
    if (!parsed.isValid()) {
        parsed = QDateTime::fromString(
            rawValue, QStringLiteral("yyyy-MM-ddTHH:mm:ss.zzzzzzzZ"));
        if (parsed.isValid()) {
            parsed.setTimeZone(QTimeZone(0));
        }
    }

    return parsed;
}

QDateTime parseEditableLocalDateTime(QString value)
{
    value = value.trimmed();
    if (value.isEmpty()) {
        return {};
    }

    static const QStringList formats = {
        QStringLiteral("yyyy-MM-dd HH:mm:ss"),
        QStringLiteral("yyyy-MM-dd HH:mm"),
        QStringLiteral("yyyy-MM-ddTHH:mm:ss"),
        QStringLiteral("yyyy-MM-ddTHH:mm")
    };

    for (const QString& format : formats) {
        const QDateTime parsed = QDateTime::fromString(value, format);
        if (parsed.isValid()) {
            return parsed;
        }
    }

    QDateTime parsed = QDateTime::fromString(value, Qt::ISODateWithMs);
    if (!parsed.isValid()) {
        parsed = QDateTime::fromString(value, Qt::ISODate);
    }
    return parsed;
}

QString localDateTimeDisplayText(QString rawValue)
{
    const QDateTime parsed = parseServerDateTime(rawValue);
    if (!parsed.isValid()) {
        return rawValue.trimmed();
    }

    return parsed.toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
}

QString normalizedDateCreated(QString dateText)
{
    dateText = dateText.trimmed();
    if (dateText.isEmpty()) {
        return {};
    }

    const QDateTime parsed = parseEditableLocalDateTime(dateText);
    if (!parsed.isValid()) {
        return dateText;
    }

    return parsed.toUTC().toString(Qt::ISODateWithMs);
}

QString normalizedDateWithOriginalTime(const QJsonObject& itemData,
                                       const QString& key, QString dateText)
{
    dateText = dateText.trimmed();
    if (dateText.isEmpty()) {
        return {};
    }

    const QString rawValue = itemData.value(key).toString().trimmed();
    const int separatorIndex = rawValue.indexOf(QChar('T'));
    if (separatorIndex > 0) {
        return dateText + rawValue.mid(separatorIndex);
    }

    return dateText;
}

QWidget* createScrollableTabPage(QVBoxLayout*& innerLayout, QWidget* parent)
{

    auto* scrollArea = new QScrollArea(parent);
    scrollArea->setObjectName(QStringLiteral("LibraryMetadataScrollArea"));
    scrollArea->setWidgetResizable(true);
    scrollArea->setFrameShape(QFrame::NoFrame);
    scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scrollArea->viewport()->setAutoFillBackground(false);

    auto* container = new QWidget(scrollArea);
    container->setObjectName(QStringLiteral("LibraryMetadataScrollPage"));
    container->setAttribute(Qt::WA_StyledBackground, true);

    innerLayout = new QVBoxLayout(container);
    innerLayout->setContentsMargins(28, 22, 24, 24);
    innerLayout->setSpacing(16);

    scrollArea->setWidget(container);
    return scrollArea;
}

bool isItemType(QString itemType, std::initializer_list<const char*> candidates)
{
    itemType = itemType.trimmed();
    for (const char* candidate : candidates) {
        if (itemType.compare(QLatin1String(candidate), Qt::CaseInsensitive) == 0) {
            return true;
        }
    }
    return false;
}

bool containsAnyKey(const QJsonObject& object,
                    std::initializer_list<const char*> keys)
{
    for (const char* key : keys) {
        if (object.contains(QLatin1String(key))) {
            return true;
        }
    }
    return false;
}

bool isStandardProviderKey(const QString& key)
{
    return key.compare(QStringLiteral("Imdb"), Qt::CaseInsensitive) == 0 ||
           key.compare(QStringLiteral("Tmdb"), Qt::CaseInsensitive) == 0 ||
           key.compare(QStringLiteral("TheMovieDb"), Qt::CaseInsensitive) == 0 ||
           key.compare(QStringLiteral("Tvdb"), Qt::CaseInsensitive) == 0 ||
           key.compare(QStringLiteral("TheTVDB"), Qt::CaseInsensitive) == 0;
}

QStringList defaultParentalRatings()
{
    return {
        QStringLiteral("G"),
        QStringLiteral("PG"),
        QStringLiteral("PG-13"),
        QStringLiteral("R"),
        QStringLiteral("NC-17"),
        QStringLiteral("TV-Y"),
        QStringLiteral("TV-Y7"),
        QStringLiteral("TV-G"),
        QStringLiteral("TV-PG"),
        QStringLiteral("TV-14"),
        QStringLiteral("TV-MA"),
        QStringLiteral("NR")
    };
}

} 

LibraryMetadataEditDialog::LibraryMetadataEditDialog(
    QJsonObject itemData, QWidget* parent, AdminService* adminService)
    : ModernDialogBase(parent),
      m_itemData(std::move(itemData)),
      m_adminService(adminService),
      m_parentalRatingNames(defaultParentalRatings())
{
    setObjectName(QStringLiteral("LibraryMetadataEditDialog"));
    resize(880, 620);
    setMinimumSize(760, 520);
    setTitle(tr("Edit Metadata"));


    auto* outerLayout = contentLayout();
    outerLayout->setContentsMargins(0, 0, 0, 0);
    outerLayout->setSpacing(0);

    auto* workspace = new QFrame(this);
    workspace->setObjectName(QStringLiteral("LibraryMetadataWorkspace"));
    workspace->setAttribute(Qt::WA_StyledBackground, true);
    auto* workspaceLayout = new QHBoxLayout(workspace);
    workspaceLayout->setContentsMargins(0, 0, 0, 0);
    workspaceLayout->setSpacing(0);

    workspaceLayout->addWidget(createSidebar());

    m_pageStack = new SlidingStackedWidget(workspace);
    m_pageStack->setObjectName(QStringLiteral("LibraryMetadataPageStack"));
    m_pageStack->setSpeed(200);
    m_pageStack->setEasingCurve(QEasingCurve::OutCubic);

    m_pageStack->addWidget(createBasicPage());
    m_pageStack->addWidget(createClassificationPage());
    m_pageStack->addWidget(createReleaseRatingsPage());
    m_pageStack->addWidget(createExternalIdsPage());
    m_pageStack->addWidget(createSettingsLocksPage());

    m_currentPageIndex = 0;
    m_pageStack->setCurrentIndex(0);
    for (int i = 1; i < m_pageStack->count(); ++i) {
        if (QWidget* page = m_pageStack->widget(i)) {
            page->hide();
        }
    }

    workspaceLayout->addWidget(m_pageStack, 1);
    outerLayout->addWidget(workspace, 1);
    outerLayout->addWidget(createFooterBar());

    auto* saveShortcut = new QShortcut(QKeySequence::Save, this);
    connect(saveShortcut, &QShortcut::activated, this, [this]() {
        if (m_saveButton && m_saveButton->isEnabled()) {
            commitAndAccept();
        }
    });

    connect(ThemeManager::instance(), &ThemeManager::themeChanged, this,
            &LibraryMetadataEditDialog::refreshNavIcons);

    populateLanguageCombo({}, {});
    populateCountryCombo({}, {});
    populateForm();
    refreshNavIcons();
    updateNavigationState();
    updateHeaderSummary();
    updateOverviewCounter();
    updateLockSummary();
    updateSaveButtonState();

    qDebug() << "[LibraryMetadataEditDialog] Initialized"
             << "| itemType=" << m_itemData.value(QStringLiteral("Type")).toString()
             << "| hasPath=" << !displayPath().isEmpty()
             << "| seriesMeta=" << shouldShowSeriesMetadata()
             << "| musicMeta=" << shouldShowMusicMetadata()
             << "| personMeta=" << shouldShowPersonMetadata()
             << "| indexMeta=" << shouldShowIndexMetadata()
             << "| extraProviderCount=" << m_extraProviderFields.size()
             << "| lockFieldCount=" << m_lockedFieldOptions.size()
             << "| hasAdminService=" << !m_adminService.isNull();

    if (m_adminService) {
        m_optionsTask = loadRemoteOptions();
    }
}

QFrame* LibraryMetadataEditDialog::createSidebar()
{
    auto* sidebar = new QFrame(this);
    sidebar->setObjectName(QStringLiteral("LibraryMetadataSidebar"));
    sidebar->setAttribute(Qt::WA_StyledBackground, true);
    sidebar->setFixedWidth(212);

    auto* layout = new QVBoxLayout(sidebar);
    layout->setContentsMargins(14, 18, 14, 16);
    layout->setSpacing(10);


    auto* badgeRow = new QHBoxLayout();
    badgeRow->setContentsMargins(2, 0, 2, 0);
    badgeRow->setSpacing(6);

    m_headerTypeBadge = new QLabel(sidebar);
    m_headerTypeBadge->setObjectName(QStringLiteral("LibraryMetadataTypeBadge"));
    badgeRow->addWidget(m_headerTypeBadge, 0, Qt::AlignVCenter);

    m_headerMetaBadge = new QLabel(sidebar);
    m_headerMetaBadge->setObjectName(QStringLiteral("LibraryMetadataMetaBadge"));
    m_headerMetaBadge->hide();
    badgeRow->addWidget(m_headerMetaBadge, 0, Qt::AlignVCenter);
    badgeRow->addStretch(1);
    layout->addLayout(badgeRow);

    m_headerTitleLabel = new ElidedLabel(sidebar);
    m_headerTitleLabel->setObjectName(QStringLiteral("LibraryMetadataSidebarTitle"));
    m_headerTitleLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    m_headerTitleLabel->setMaximumLines(2, true);
    m_headerTitleLabel->setContentsMargins(2, 0, 2, 0);
    layout->addWidget(m_headerTitleLabel);

    m_headerLockBadge = new QLabel(sidebar);
    m_headerLockBadge->setObjectName(QStringLiteral("LibraryMetadataLockBadge"));
    m_headerLockBadge->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
    m_headerLockBadge->hide();
    layout->addWidget(m_headerLockBadge);

    layout->addSpacing(4);
    layout->addWidget(LayoutUtils::createSeparator(sidebar));
    layout->addSpacing(2);


    struct NavSpec {
        QString title;
        QString iconPath;
    };
    const QList<NavSpec> navSpecs = {
        {tr("Basic Information"), QStringLiteral(":/svg/dark/edit.svg")},
        {tr("Classification"), QStringLiteral(":/svg/dark/library.svg")},
        {tr("Release & Ratings"), QStringLiteral(":/svg/dark/star.svg")},
        {tr("External IDs"), QStringLiteral(":/svg/dark/url-replace.svg")},
        {tr("Settings & Locks"), QStringLiteral(":/svg/dark/lock.svg")}
    };

    auto* navContainer = new QVBoxLayout();
    navContainer->setContentsMargins(0, 0, 0, 0);
    navContainer->setSpacing(4);

    for (int i = 0; i < navSpecs.size(); ++i) {
        auto* button = new QPushButton(
            QStringLiteral("  ") + navSpecs.at(i).title, sidebar);
        button->setObjectName(QStringLiteral("LibraryMetadataNavBtn"));
        button->setCheckable(true);
        button->setAutoDefault(false);
        button->setIconSize(QSize(15, 15));
        button->setCursor(Qt::PointingHandCursor);
        connect(button, &QPushButton::clicked, this,
                [this, i]() { onNavigationChanged(i); });
        m_navItems.append({button, navSpecs.at(i).iconPath});
        navContainer->addWidget(button);
    }

    layout->addLayout(navContainer);
    layout->addStretch(1);


    const QString pathText = displayPath();
    if (!pathText.isEmpty()) {
        layout->addWidget(LayoutUtils::createSeparator(sidebar));
        layout->addSpacing(2);

        auto* pathHeader = new QHBoxLayout();
        pathHeader->setContentsMargins(2, 0, 0, 0);
        pathHeader->setSpacing(6);

        auto* pathKey = new QLabel(tr("Path"), sidebar);
        pathKey->setObjectName(QStringLiteral("LibraryMetadataSidebarPathKey"));
        pathHeader->addWidget(pathKey, 0, Qt::AlignVCenter);
        pathHeader->addStretch(1);

        auto* copyBtn = new QToolButton(sidebar);
        copyBtn->setObjectName(QStringLiteral("LibraryMetadataCopyPathBtn"));
        copyBtn->setCursor(Qt::PointingHandCursor);
        copyBtn->setFixedSize(22, 22);
        copyBtn->setFocusPolicy(Qt::NoFocus);
        copyBtn->setToolTip(tr("Copy path"));
        connect(copyBtn, &QToolButton::clicked, this, [pathText]() {
            if (QClipboard* clipboard = QApplication::clipboard()) {
                clipboard->setText(pathText);
                ModernToast::showMessage(tr("Path copied to clipboard"), 1600);
            }
        });
        pathHeader->addWidget(copyBtn, 0, Qt::AlignVCenter);
        layout->addLayout(pathHeader);

        m_headerPathLabel = new ElidedLabel(sidebar);
        m_headerPathLabel->setObjectName(QStringLiteral("LibraryMetadataSidebarPath"));
        m_headerPathLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
        m_headerPathLabel->setMaximumLines(2, true);
        m_headerPathLabel->setContentsMargins(2, 0, 2, 0);
        m_headerPathLabel->setFullText(pathText);
        layout->addWidget(m_headerPathLabel);
    }

    return sidebar;
}

QWidget* LibraryMetadataEditDialog::createBasicPage()
{
    QVBoxLayout* pageLayout = nullptr;
    QWidget* page = createScrollableTabPage(pageLayout, m_pageStack);
    QWidget* host = pageLayout->parentWidget();

    pageLayout->addWidget(createPageHeader(
        tr("Basic Information"),
        tr("Edit display title, sorting name, tagline, and synopsis."), host));

    auto* identityGrid = new QGridLayout();
    identityGrid->setContentsMargins(0, 0, 0, 0);
    identityGrid->setHorizontalSpacing(16);
    identityGrid->setVerticalSpacing(14);
    identityGrid->setColumnStretch(0, 1);
    identityGrid->setColumnStretch(1, 1);

    m_nameEdit = createLineEdit(tr("Enter title"));
    identityGrid->addWidget(
        createFieldBlock(tr("Name"), m_nameEdit, host, true), 0, 0, 1, 2);

    m_originalTitleEdit = createLineEdit(tr("Original or native title"));
    identityGrid->addWidget(
        createFieldBlock(tr("Original Title"), m_originalTitleEdit, host),
        1, 0);

    m_sortNameEdit = createLineEdit(tr("Custom sort key"));
    identityGrid->addWidget(
        createFieldBlock(tr("Sort Name"), m_sortNameEdit, host), 1, 1);

    m_taglineEdit = createLineEdit(tr("Short promotional tagline"));
    identityGrid->addWidget(
        createFieldBlock(tr("Tagline"), m_taglineEdit, host), 2, 0, 1, 2);

    pageLayout->addLayout(identityGrid);

    m_overviewCountLabel = new QLabel(host);
    m_overviewCountLabel->setObjectName(QStringLiteral("LibraryMetadataCardHint"));
    pageLayout->addSpacing(4);
    pageLayout->addWidget(
        createSectionDivider(tr("Overview"), host, m_overviewCountLabel));

    m_overviewEdit = new QPlainTextEdit(host);
    m_overviewEdit->setObjectName(QStringLiteral("LibraryMetadataOverviewEdit"));
    m_overviewEdit->setPlaceholderText(tr("Enter synopsis or description..."));
    m_overviewEdit->setMinimumHeight(168);
    pageLayout->addWidget(m_overviewEdit, 1);

    connect(m_nameEdit, &QLineEdit::textChanged, this, [this]() {
        markDirty();
        updateHeaderSummary();
        updateSaveButtonState();
    });
    connect(m_originalTitleEdit, &QLineEdit::textChanged, this,
            &LibraryMetadataEditDialog::markDirty);
    connect(m_sortNameEdit, &QLineEdit::textChanged, this,
            &LibraryMetadataEditDialog::markDirty);
    connect(m_taglineEdit, &QLineEdit::textChanged, this,
            &LibraryMetadataEditDialog::markDirty);
    connect(m_overviewEdit, &QPlainTextEdit::textChanged, this, [this]() {
        markDirty();
        updateOverviewCounter();
    });

    return page;
}

QWidget* LibraryMetadataEditDialog::createClassificationPage()
{
    QVBoxLayout* pageLayout = nullptr;
    QWidget* page = createScrollableTabPage(pageLayout, m_pageStack);
    QWidget* host = pageLayout->parentWidget();

    pageLayout->addWidget(createPageHeader(
        tr("Classification"),
        tr("Press Enter or comma to add chips, or Backspace to remove the last item."),
        host));

    m_genresEditor = new MetadataTagEditor(host);
    m_genresEditor->setPlaceholderText(tr("Add genres (e.g. Action, Sci-Fi)..."));
    pageLayout->addWidget(createFieldBlock(tr("Genres"), m_genresEditor, host));

    m_tagsEditor = new MetadataTagEditor(host);
    m_tagsEditor->setPlaceholderText(tr("Add custom tags..."));
    pageLayout->addWidget(createFieldBlock(tr("Tags"), m_tagsEditor, host));

    m_studiosEditor = new MetadataTagEditor(host);
    m_studiosEditor->setPlaceholderText(tr("Add studios or networks..."));
    pageLayout->addWidget(createFieldBlock(tr("Studios"), m_studiosEditor, host));

    connect(m_genresEditor, &MetadataTagEditor::valuesChanged, this,
            &LibraryMetadataEditDialog::markDirty);
    connect(m_tagsEditor, &MetadataTagEditor::valuesChanged, this,
            &LibraryMetadataEditDialog::markDirty);
    connect(m_studiosEditor, &MetadataTagEditor::valuesChanged, this,
            &LibraryMetadataEditDialog::markDirty);

    if (shouldShowMusicMetadata()) {
        pageLayout->addSpacing(6);
        pageLayout->addWidget(
            createSectionDivider(tr("Music Metadata"), host));

        auto* musicGrid = new QGridLayout();
        musicGrid->setContentsMargins(0, 0, 0, 0);
        musicGrid->setHorizontalSpacing(16);
        musicGrid->setVerticalSpacing(14);
        musicGrid->setColumnStretch(0, 1);
        musicGrid->setColumnStretch(1, 1);

        m_albumEdit = createLineEdit(tr("Album name"));
        musicGrid->addWidget(
            createFieldBlock(tr("Album"), m_albumEdit, host), 0, 0);

        m_albumArtistEdit = createLineEdit(tr("Primary album artist"));
        musicGrid->addWidget(
            createFieldBlock(tr("Album Artist"), m_albumArtistEdit, host),
            0, 1);

        pageLayout->addLayout(musicGrid);

        m_artistsEditor = new MetadataTagEditor(host);
        m_artistsEditor->setPlaceholderText(tr("Add artists..."));
        pageLayout->addWidget(
            createFieldBlock(tr("Artists"), m_artistsEditor, host));

        m_composersEditor = new MetadataTagEditor(host);
        m_composersEditor->setPlaceholderText(tr("Add composers..."));
        pageLayout->addWidget(
            createFieldBlock(tr("Composers"), m_composersEditor, host));

        connect(m_albumEdit, &QLineEdit::textChanged, this,
                &LibraryMetadataEditDialog::markDirty);
        connect(m_albumArtistEdit, &QLineEdit::textChanged, this,
                &LibraryMetadataEditDialog::markDirty);
        connect(m_artistsEditor, &MetadataTagEditor::valuesChanged, this,
                &LibraryMetadataEditDialog::markDirty);
        connect(m_composersEditor, &MetadataTagEditor::valuesChanged, this,
                &LibraryMetadataEditDialog::markDirty);
    }

    pageLayout->addStretch(1);
    return page;
}

QWidget* LibraryMetadataEditDialog::createReleaseRatingsPage()
{
    QVBoxLayout* pageLayout = nullptr;
    QWidget* page = createScrollableTabPage(pageLayout, m_pageStack);
    QWidget* host = pageLayout->parentWidget();

    pageLayout->addWidget(createPageHeader(
        tr("Release & Ratings"),
        tr("Configure release dates, runtime, parental rating, and scores."),
        host));

    pageLayout->addWidget(createSectionDivider(tr("Release & Schedule"), host));

    auto* releaseGrid = new QGridLayout();
    releaseGrid->setContentsMargins(0, 0, 0, 0);
    releaseGrid->setHorizontalSpacing(16);
    releaseGrid->setVerticalSpacing(14);

    QList<QWidget*> releaseFields;

    m_productionYearEdit = createLineEdit(tr("e.g. 2024"));
    m_productionYearEdit->setValidator(new QIntValidator(0, 9999, this));
    releaseFields.append(
        createFieldBlock(tr("Production Year"), m_productionYearEdit, host));

    m_premiereDateEdit = new OptionalDateEdit(OptionalDateEdit::Mode::Date, host);
    releaseFields.append(createFieldBlock(
        shouldShowPersonMetadata() ? tr("Birth Date") : tr("Premiere Date"),
        m_premiereDateEdit, host));

    if (shouldShowSeriesMetadata() || shouldShowPersonMetadata()) {
        m_endDateEdit = new OptionalDateEdit(OptionalDateEdit::Mode::Date, host);
        releaseFields.append(createFieldBlock(
            shouldShowPersonMetadata() ? tr("Death Date") : tr("End Date"),
            m_endDateEdit, host));
    }

    m_dateAddedEdit =
        new OptionalDateEdit(OptionalDateEdit::Mode::DateTime, host);
    releaseFields.append(
        createFieldBlock(tr("Date Added"), m_dateAddedEdit, host));

    if (shouldShowRuntimeMetadata()) {
        m_runtimeMinutesEdit = createSuffixLineEdit(tr("min"), tr("0"));
        auto* runtimeValidator = new QDoubleValidator(0.0, 100000.0, 1, this);
        runtimeValidator->setNotation(QDoubleValidator::StandardNotation);
        m_runtimeMinutesEdit->setValidator(runtimeValidator);
        releaseFields.append(
            createFieldBlock(tr("Runtime"), m_runtimeMinutesEdit, host));
    }

    if (shouldShowSeriesMetadata()) {
        m_statusCombo = LayoutUtils::createStyledCombo(host);
        m_statusCombo->setObjectName(QStringLiteral("LibraryMetadataComboBox"));
        m_statusCombo->addItem(tr("Not Set"), QString());
        m_statusCombo->addItem(tr("Continuing"), QStringLiteral("Continuing"));
        m_statusCombo->addItem(tr("Ended"), QStringLiteral("Ended"));
        releaseFields.append(
            createFieldBlock(tr("Status"), m_statusCombo, host));
    }

    const int releaseCols = releaseFields.size() >= 5 ? 3 : 2;
    for (int c = 0; c < releaseCols; ++c) {
        releaseGrid->setColumnStretch(c, 1);
    }
    for (int i = 0; i < releaseFields.size(); ++i) {
        releaseGrid->addWidget(releaseFields.at(i), i / releaseCols,
                               i % releaseCols);
    }
    pageLayout->addLayout(releaseGrid);

    pageLayout->addSpacing(4);
    pageLayout->addWidget(createSectionDivider(tr("Ratings & Content"), host));

    auto* ratingGrid = new QGridLayout();
    ratingGrid->setContentsMargins(0, 0, 0, 0);
    ratingGrid->setHorizontalSpacing(16);
    ratingGrid->setVerticalSpacing(14);
    ratingGrid->setColumnStretch(0, 1);
    ratingGrid->setColumnStretch(1, 1);

    m_communityRatingEdit =
        createSuffixLineEdit(QStringLiteral("/ 10"), tr("0.0 - 10.0"));
    auto* communityValidator = new QDoubleValidator(0.0, 10.0, 2, this);
    communityValidator->setNotation(QDoubleValidator::StandardNotation);
    m_communityRatingEdit->setValidator(communityValidator);
    ratingGrid->addWidget(
        createFieldBlock(tr("Community Rating"), m_communityRatingEdit, host),
        0, 0);

    m_criticRatingEdit =
        createSuffixLineEdit(QStringLiteral("/ 100"), tr("0 - 100"));
    auto* criticValidator = new QDoubleValidator(0.0, 100.0, 1, this);
    criticValidator->setNotation(QDoubleValidator::StandardNotation);
    m_criticRatingEdit->setValidator(criticValidator);
    ratingGrid->addWidget(
        createFieldBlock(tr("Critic Rating"), m_criticRatingEdit, host), 0, 1);

    m_officialRatingEdit = createOfficialRatingEdit();
    ratingGrid->addWidget(
        createFieldBlock(tr("Official Rating"), m_officialRatingEdit, host),
        1, 0);

    m_customRatingEdit = createLineEdit(tr("Optional custom rating"));
    ratingGrid->addWidget(
        createFieldBlock(tr("Custom Rating"), m_customRatingEdit, host), 1, 1);

    pageLayout->addLayout(ratingGrid);

    const bool hasAdditionalSection = shouldShowChannelMetadata() ||
                                      shouldShowPersonMetadata() ||
                                      shouldShowIndexMetadata();
    if (hasAdditionalSection) {
        pageLayout->addSpacing(4);
        pageLayout->addWidget(
            createSectionDivider(tr("Additional Details"), host));

        auto* extraGrid = new QGridLayout();
        extraGrid->setContentsMargins(0, 0, 0, 0);
        extraGrid->setHorizontalSpacing(16);
        extraGrid->setVerticalSpacing(14);
        extraGrid->setColumnStretch(0, 1);
        extraGrid->setColumnStretch(1, 1);

        int row = 0;
        if (shouldShowIndexMetadata()) {
            m_parentIndexNumberEdit = createLineEdit(tr("e.g. 1"));
            m_parentIndexNumberEdit->setValidator(
                new QIntValidator(0, 99999, this));
            extraGrid->addWidget(
                createFieldBlock(tr("Parent Index Number"),
                                 m_parentIndexNumberEdit, host),
                row, 0);

            m_indexNumberEdit = createLineEdit(tr("e.g. 1"));
            m_indexNumberEdit->setValidator(new QIntValidator(0, 99999, this));
            extraGrid->addWidget(
                createFieldBlock(tr("Index Number"), m_indexNumberEdit, host),
                row, 1);
            ++row;

            connect(m_parentIndexNumberEdit, &QLineEdit::textChanged, this,
                    [this]() {
                markDirty();
                updateHeaderSummary();
            });
            connect(m_indexNumberEdit, &QLineEdit::textChanged, this, [this]() {
                markDirty();
                updateHeaderSummary();
            });
        }

        if (shouldShowChannelMetadata()) {
            m_channelNumberEdit = createLineEdit(tr("Channel number"));
            extraGrid->addWidget(
                createFieldBlock(tr("Channel Number"), m_channelNumberEdit, host),
                row, 0, 1, 2);
            ++row;
            connect(m_channelNumberEdit, &QLineEdit::textChanged, this,
                    &LibraryMetadataEditDialog::markDirty);
        }

        if (shouldShowPersonMetadata()) {
            m_placeOfBirthEdit = createLineEdit(
                tr("Separate multiple places with semicolons"));
            extraGrid->addWidget(
                createFieldBlock(tr("Place of Birth"), m_placeOfBirthEdit, host),
                row, 0, 1, 2);
            ++row;
            connect(m_placeOfBirthEdit, &QLineEdit::textChanged, this,
                    &LibraryMetadataEditDialog::markDirty);
        }

        pageLayout->addLayout(extraGrid);
    }

    pageLayout->addStretch(1);

    connect(m_productionYearEdit, &QLineEdit::textChanged, this, [this]() {
        markDirty();
        updateHeaderSummary();
    });
    connect(m_premiereDateEdit, &QLineEdit::textChanged, this, [this]() {
        markDirty();
        updateSaveButtonState();
    });
    if (m_endDateEdit) {
        connect(m_endDateEdit, &QLineEdit::textChanged, this, [this]() {
            markDirty();
            updateSaveButtonState();
        });
    }
    connect(m_dateAddedEdit, &QLineEdit::textChanged, this, [this]() {
        markDirty();
        updateSaveButtonState();
    });
    if (m_runtimeMinutesEdit) {
        connect(m_runtimeMinutesEdit, &QLineEdit::textChanged, this,
                &LibraryMetadataEditDialog::markDirty);
    }
    if (m_statusCombo) {
        connect(m_statusCombo, qOverload<int>(&QComboBox::currentIndexChanged),
                this, [this](int) { markDirty(); });
    }
    connect(m_officialRatingEdit, &QLineEdit::textChanged, this,
            &LibraryMetadataEditDialog::markDirty);
    connect(m_customRatingEdit, &QLineEdit::textChanged, this,
            &LibraryMetadataEditDialog::markDirty);
    connect(m_communityRatingEdit, &QLineEdit::textChanged, this,
            &LibraryMetadataEditDialog::markDirty);
    connect(m_criticRatingEdit, &QLineEdit::textChanged, this,
            &LibraryMetadataEditDialog::markDirty);

    return page;
}

QWidget* LibraryMetadataEditDialog::createExternalIdsPage()
{
    QVBoxLayout* pageLayout = nullptr;
    QWidget* page = createScrollableTabPage(pageLayout, m_pageStack);
    QWidget* host = pageLayout->parentWidget();

    pageLayout->addWidget(createPageHeader(
        tr("External IDs"),
        tr("Link this item to external metadata databases. Leave a field blank to remove its ID."),
        host));

    auto* standardGrid = new QGridLayout();
    standardGrid->setContentsMargins(0, 0, 0, 0);
    standardGrid->setHorizontalSpacing(16);
    standardGrid->setVerticalSpacing(14);
    standardGrid->setColumnStretch(0, 1);
    standardGrid->setColumnStretch(1, 1);
    standardGrid->setColumnStretch(2, 1);

    m_imdbIdEdit = createLineEdit(tr("e.g. tt0133093"));
    standardGrid->addWidget(
        createFieldBlock(tr("IMDb Id"), m_imdbIdEdit, host), 0, 0);

    m_movieDbIdEdit = createLineEdit(tr("e.g. 603"));
    standardGrid->addWidget(
        createFieldBlock(tr("MovieDb Id"), m_movieDbIdEdit, host), 0, 1);

    m_tvdbIdEdit = createLineEdit(tr("e.g. 81189"));
    standardGrid->addWidget(
        createFieldBlock(tr("TheTVDB Id"), m_tvdbIdEdit, host), 0, 2);

    pageLayout->addLayout(standardGrid);

    connect(m_imdbIdEdit, &QLineEdit::textChanged, this,
            &LibraryMetadataEditDialog::markDirty);
    connect(m_movieDbIdEdit, &QLineEdit::textChanged, this,
            &LibraryMetadataEditDialog::markDirty);
    connect(m_tvdbIdEdit, &QLineEdit::textChanged, this,
            &LibraryMetadataEditDialog::markDirty);

    const QJsonObject providerIds =
        m_itemData.value(QStringLiteral("ProviderIds")).toObject();
    QStringList extraKeys;
    for (auto it = providerIds.begin(); it != providerIds.end(); ++it) {
        const QString key = it.key().trimmed();
        if (!key.isEmpty() && !isStandardProviderKey(key) &&
            !it.value().toString().trimmed().isEmpty()) {
            extraKeys.append(key);
        }
    }
    std::sort(extraKeys.begin(), extraKeys.end(),
              [](const QString& a, const QString& b) {
                  return a.compare(b, Qt::CaseInsensitive) < 0;
              });

    if (!extraKeys.isEmpty()) {
        pageLayout->addSpacing(6);
        pageLayout->addWidget(
            createSectionDivider(tr("Other Provider IDs"), host));

        auto* otherGrid = new QGridLayout();
        otherGrid->setContentsMargins(0, 0, 0, 0);
        otherGrid->setHorizontalSpacing(16);
        otherGrid->setVerticalSpacing(14);
        otherGrid->setColumnStretch(0, 1);
        otherGrid->setColumnStretch(1, 1);

        for (int i = 0; i < extraKeys.size(); ++i) {
            const QString& key = extraKeys.at(i);
            auto* edit = createLineEdit();
            otherGrid->addWidget(
                createFieldBlock(key, edit, host), i / 2, i % 2);
            connect(edit, &QLineEdit::textChanged, this,
                    &LibraryMetadataEditDialog::markDirty);
            m_extraProviderFields.append({key, edit});
        }

        pageLayout->addLayout(otherGrid);
    }

    pageLayout->addStretch(1);
    return page;
}

QWidget* LibraryMetadataEditDialog::createSettingsLocksPage()
{
    QVBoxLayout* pageLayout = nullptr;
    QWidget* page = createScrollableTabPage(pageLayout, m_pageStack);
    QWidget* host = pageLayout->parentWidget();

    pageLayout->addWidget(createPageHeader(
        tr("Settings & Locks"),
        tr("Override metadata language and country, or lock fields against automatic refreshes."),
        host));

    pageLayout->addWidget(createSectionDivider(tr("Metadata Settings"), host));

    auto* locGrid = new QGridLayout();
    locGrid->setContentsMargins(0, 0, 0, 0);
    locGrid->setHorizontalSpacing(16);
    locGrid->setVerticalSpacing(14);
    locGrid->setColumnStretch(0, 1);
    locGrid->setColumnStretch(1, 1);

    m_preferredLanguageCombo = LayoutUtils::createStyledCombo(host);
    m_preferredLanguageCombo->setObjectName(
        QStringLiteral("LibraryMetadataComboBox"));
    m_preferredLanguageCombo->setMaxTextWidth(240);
    locGrid->addWidget(
        createFieldBlock(tr("Preferred Metadata Language"),
                         m_preferredLanguageCombo, host),
        0, 0);

    m_metadataCountryCombo = LayoutUtils::createStyledCombo(host);
    m_metadataCountryCombo->setObjectName(
        QStringLiteral("LibraryMetadataComboBox"));
    m_metadataCountryCombo->setMaxTextWidth(240);
    locGrid->addWidget(
        createFieldBlock(tr("Metadata Country Code"),
                         m_metadataCountryCombo, host),
        0, 1);

    pageLayout->addLayout(locGrid);

    connect(m_preferredLanguageCombo,
            qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this](int) { markDirty(); });
    connect(m_metadataCountryCombo,
            qOverload<int>(&QComboBox::currentIndexChanged), this,
            [this](int) { markDirty(); });

    pageLayout->addSpacing(6);
    m_lockedCountBadge = new QLabel(host);
    m_lockedCountBadge->setObjectName(QStringLiteral("LibraryMetadataCountBadge"));
    pageLayout->addWidget(
        createSectionDivider(tr("Metadata Protection"), host, m_lockedCountBadge));

    auto* switchRow = new QFrame(host);
    switchRow->setObjectName(QStringLiteral("LibraryMetadataSwitchRow"));
    switchRow->setAttribute(Qt::WA_StyledBackground, true);
    auto* switchLayout = new QHBoxLayout(switchRow);
    switchLayout->setContentsMargins(14, 12, 14, 12);
    switchLayout->setSpacing(12);

    auto* switchTextLayout = new QVBoxLayout();
    switchTextLayout->setContentsMargins(0, 0, 0, 0);
    switchTextLayout->setSpacing(3);

    auto* switchTitle = new QLabel(tr("Lock metadata"), switchRow);
    switchTitle->setObjectName(QStringLiteral("LibraryMetadataSwitchTitle"));
    switchTextLayout->addWidget(switchTitle);

    auto* switchDesc = new QLabel(
        tr("Prevent future automatic metadata refreshes from overwriting this item."),
        switchRow);
    switchDesc->setObjectName(QStringLiteral("LibraryMetadataCardDesc"));
    switchDesc->setWordWrap(true);
    switchTextLayout->addWidget(switchDesc);

    switchLayout->addLayout(switchTextLayout, 1);

    m_lockDataSwitch = new ModernSwitch(switchRow);
    switchLayout->addWidget(m_lockDataSwitch, 0, Qt::AlignVCenter);
    pageLayout->addWidget(switchRow);

    auto* fieldLocksHeader = new QHBoxLayout();
    fieldLocksHeader->setContentsMargins(0, 4, 0, 0);
    fieldLocksHeader->setSpacing(6);

    auto* fieldLocksTitle = new QLabel(tr("Field Locks"), host);
    fieldLocksTitle->setObjectName(QStringLiteral("LibraryMetadataSubTitle"));
    fieldLocksHeader->addWidget(fieldLocksTitle);
    fieldLocksHeader->addStretch(1);

    m_selectAllLocksButton = new QPushButton(tr("Select All"), host);
    m_selectAllLocksButton->setObjectName(QStringLiteral("LibraryMetadataLinkBtn"));
    m_selectAllLocksButton->setAutoDefault(false);
    m_selectAllLocksButton->setCursor(Qt::PointingHandCursor);
    fieldLocksHeader->addWidget(m_selectAllLocksButton);

    m_clearLocksButton = new QPushButton(tr("Clear"), host);
    m_clearLocksButton->setObjectName(QStringLiteral("LibraryMetadataLinkBtn"));
    m_clearLocksButton->setAutoDefault(false);
    m_clearLocksButton->setCursor(Qt::PointingHandCursor);
    fieldLocksHeader->addWidget(m_clearLocksButton);

    pageLayout->addLayout(fieldLocksHeader);

    m_lockGlobalHintLabel = new QLabel(
        tr("Full metadata lock is enabled. Individual field selections below are still preserved."),
        host);
    m_lockGlobalHintLabel->setObjectName(QStringLiteral("LibraryMetadataInfoBanner"));
    m_lockGlobalHintLabel->setWordWrap(true);
    m_lockGlobalHintLabel->hide();
    pageLayout->addWidget(m_lockGlobalHintLabel);

    auto* pillsContainer = new QWidget(host);
    pillsContainer->setObjectName(QStringLiteral("LibraryMetadataLockPillsHost"));
    auto* pillsLayout = new FlowLayout(pillsContainer, 0, 8, 8);

    addLockedFieldOption(pillsLayout, QStringLiteral("Name"), tr("Name"));
    addLockedFieldOption(pillsLayout, QStringLiteral("OriginalTitle"),
                         tr("Original Title"));
    addLockedFieldOption(pillsLayout, QStringLiteral("SortName"),
                         tr("Sort Name"));
    addLockedFieldOption(pillsLayout, QStringLiteral("Tagline"),
                         tr("Tagline"));
    addLockedFieldOption(pillsLayout, QStringLiteral("Overview"),
                         tr("Overview"));
    addLockedFieldOption(pillsLayout, QStringLiteral("Genres"), tr("Genres"));
    addLockedFieldOption(pillsLayout, QStringLiteral("Tags"), tr("Tags"));
    addLockedFieldOption(pillsLayout, QStringLiteral("Studios"), tr("Studios"));
    addLockedFieldOption(
        pillsLayout, QStringLiteral("PremiereDate"),
        shouldShowPersonMetadata() ? tr("Birth Date") : tr("Premiere Date"));
    addLockedFieldOption(pillsLayout, QStringLiteral("ProductionYear"),
                         tr("Production Year"));
    addLockedFieldOption(pillsLayout, QStringLiteral("OfficialRating"),
                         tr("Official Rating"));
    addLockedFieldOption(pillsLayout, QStringLiteral("CustomRating"),
                         tr("Custom Rating"));
    addLockedFieldOption(pillsLayout, QStringLiteral("CommunityRating"),
                         tr("Community Rating"));
    addLockedFieldOption(pillsLayout, QStringLiteral("CriticRating"),
                         tr("Critic Rating"));

    if (m_statusCombo) {
        addLockedFieldOption(pillsLayout, QStringLiteral("Status"), tr("Status"));
    }
    if (m_endDateEdit) {
        addLockedFieldOption(
            pillsLayout, QStringLiteral("EndDate"),
            shouldShowPersonMetadata() ? tr("Death Date") : tr("End Date"));
    }
    if (m_runtimeMinutesEdit) {
        addLockedFieldOption(pillsLayout, QStringLiteral("RunTimeTicks"),
                             tr("Runtime (Minutes)"));
    }
    if (m_albumEdit) {
        addLockedFieldOption(pillsLayout, QStringLiteral("Album"), tr("Album"));
    }
    if (m_albumArtistEdit) {
        addLockedFieldOption(pillsLayout, QStringLiteral("AlbumArtist"),
                             tr("Album Artist"));
    }
    if (m_artistsEditor) {
        addLockedFieldOption(pillsLayout, QStringLiteral("Artists"),
                             tr("Artists"));
    }
    if (m_composersEditor) {
        addLockedFieldOption(pillsLayout, QStringLiteral("Composers"),
                             tr("Composers"));
    }
    if (m_channelNumberEdit) {
        addLockedFieldOption(pillsLayout, QStringLiteral("ChannelNumber"),
                             tr("Channel Number"));
    }
    if (m_placeOfBirthEdit) {
        addLockedFieldOption(
            pillsLayout,
            shouldShowPersonMetadata() ? QStringLiteral("ProductionLocations")
                                       : QStringLiteral("PlaceOfBirth"),
            tr("Place of Birth"));
    }
    if (m_parentIndexNumberEdit) {
        addLockedFieldOption(pillsLayout, QStringLiteral("ParentIndexNumber"),
                             tr("Parent Index Number"));
    }
    if (m_indexNumberEdit) {
        addLockedFieldOption(pillsLayout, QStringLiteral("IndexNumber"),
                             tr("Index Number"));
    }

    pageLayout->addWidget(pillsContainer);
    pageLayout->addStretch(1);

    connect(m_lockDataSwitch, &ModernSwitch::toggled, this, [this](bool) {
        markDirty();
        updateLockSummary();
        updateHeaderSummary();
    });
    connect(m_selectAllLocksButton, &QPushButton::clicked, this, [this]() {
        bool changed = false;
        for (LockedFieldOption& option : m_lockedFieldOptions) {
            if (option.pillButton && !option.pillButton->isChecked()) {
                const QSignalBlocker blocker(option.pillButton);
                option.pillButton->setChecked(true);
                changed = true;
            }
        }
        if (changed) {
            markDirty();
            updateLockSummary();
            updateHeaderSummary();
        }
    });
    connect(m_clearLocksButton, &QPushButton::clicked, this, [this]() {
        bool changed = false;
        for (LockedFieldOption& option : m_lockedFieldOptions) {
            if (option.pillButton && option.pillButton->isChecked()) {
                const QSignalBlocker blocker(option.pillButton);
                option.pillButton->setChecked(false);
                changed = true;
            }
        }
        if (changed) {
            markDirty();
            updateLockSummary();
            updateHeaderSummary();
        }
    });

    return page;
}

QFrame* LibraryMetadataEditDialog::createFooterBar()
{
    auto* footer = new QFrame(this);
    footer->setObjectName(QStringLiteral("LibraryMetadataFooterBar"));
    footer->setAttribute(Qt::WA_StyledBackground, true);

    auto* layout = new QHBoxLayout(footer);
    layout->setContentsMargins(20, 12, 20, 14);
    layout->setSpacing(10);

    m_resetButton = new QPushButton(tr("Revert Changes"), footer);
    m_resetButton->setObjectName(QStringLiteral("LibraryMetadataLinkBtn"));
    m_resetButton->setAutoDefault(false);
    m_resetButton->setCursor(Qt::PointingHandCursor);
    m_resetButton->hide();
    connect(m_resetButton, &QPushButton::clicked, this,
            &LibraryMetadataEditDialog::resetForm);
    layout->addWidget(m_resetButton);

    m_validationLabel = new QLabel(footer);
    m_validationLabel->setObjectName(
        QStringLiteral("LibraryMetadataValidationLabel"));
    m_validationLabel->hide();
    layout->addWidget(m_validationLabel);

    layout->addStretch(1);

    auto* cancelButton = new QPushButton(tr("Cancel"), footer);
    cancelButton->setObjectName(QStringLiteral("dialog-btn-cancel"));
    cancelButton->setAutoDefault(false);
    cancelButton->setCursor(Qt::PointingHandCursor);
    connect(cancelButton, &QPushButton::clicked, this, &QDialog::reject);
    layout->addWidget(cancelButton);

    m_saveButton = new QPushButton(tr("Save"), footer);
    m_saveButton->setObjectName(QStringLiteral("dialog-btn-primary"));
    m_saveButton->setAutoDefault(false);
    m_saveButton->setDefault(false);
    m_saveButton->setCursor(Qt::PointingHandCursor);
    connect(m_saveButton, &QPushButton::clicked, this,
            &LibraryMetadataEditDialog::commitAndAccept);
    layout->addWidget(m_saveButton);

    return footer;
}

QWidget* LibraryMetadataEditDialog::createPageHeader(
    const QString& title, const QString& subtitle, QWidget* parent) const
{
    auto* header = new QWidget(parent);
    auto* layout = new QVBoxLayout(header);
    layout->setContentsMargins(0, 0, 0, 4);
    layout->setSpacing(4);

    auto* titleLabel = new QLabel(title, header);
    titleLabel->setObjectName(QStringLiteral("LibraryMetadataPageTitle"));
    layout->addWidget(titleLabel);

    if (!subtitle.trimmed().isEmpty()) {
        auto* descLabel = new QLabel(subtitle, header);
        descLabel->setObjectName(QStringLiteral("LibraryMetadataCardDesc"));
        descLabel->setWordWrap(true);
        layout->addWidget(descLabel);
    }

    return header;
}

QWidget* LibraryMetadataEditDialog::createSectionDivider(
    const QString& title, QWidget* parent, QWidget* trailingWidget) const
{
    auto* container = new QWidget(parent);
    auto* layout = new QVBoxLayout(container);
    layout->setContentsMargins(0, 0, 0, 2);
    layout->setSpacing(7);

    auto* row = new QHBoxLayout();
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(8);

    auto* titleLabel = new QLabel(title, container);
    titleLabel->setObjectName(QStringLiteral("LibraryMetadataSectionHeading"));
    row->addWidget(titleLabel);
    row->addStretch(1);

    if (trailingWidget) {
        trailingWidget->setParent(container);
        row->addWidget(trailingWidget, 0, Qt::AlignVCenter);
    }

    layout->addLayout(row);
    layout->addWidget(LayoutUtils::createSeparator(container));
    return container;
}

QWidget* LibraryMetadataEditDialog::createFieldBlock(
    const QString& labelText, QWidget* field, QWidget* parent, bool required,
    const QString& hintText) const
{
    auto* block = new QWidget(parent);
    auto* layout = new QVBoxLayout(block);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(6);

    auto* labelRow = new QHBoxLayout();
    labelRow->setContentsMargins(0, 0, 0, 0);
    labelRow->setSpacing(4);

    auto* label = new QLabel(labelText, block);
    label->setObjectName(QStringLiteral("LibraryMetadataFormLabel"));
    labelRow->addWidget(label);

    if (required) {
        auto* mark = new QLabel(QStringLiteral("*"), block);
        mark->setObjectName(QStringLiteral("LibraryMetadataRequiredMark"));
        labelRow->addWidget(mark);
    }

    labelRow->addStretch(1);
    layout->addLayout(labelRow);
    layout->addWidget(field);

    if (!hintText.trimmed().isEmpty()) {
        auto* hint = new QLabel(hintText, block);
        hint->setObjectName(QStringLiteral("LibraryMetadataFieldHint"));
        hint->setWordWrap(true);
        layout->addWidget(hint);
    }

    return block;
}

QLineEdit* LibraryMetadataEditDialog::createLineEdit(QString placeholderText,
                                                     bool readOnly) const
{
    auto* edit = new QLineEdit(const_cast<LibraryMetadataEditDialog*>(this));
    edit->setObjectName(QStringLiteral("LibraryMetadataLineEdit"));
    edit->setReadOnly(readOnly);
    edit->setClearButtonEnabled(!readOnly);
    if (!placeholderText.trimmed().isEmpty()) {
        edit->setPlaceholderText(placeholderText.trimmed());
    }
    return edit;
}

TrailingWidgetLineEdit* LibraryMetadataEditDialog::createSuffixLineEdit(
    const QString& suffixText, QString placeholderText) const
{
    auto* edit =
        new TrailingWidgetLineEdit(const_cast<LibraryMetadataEditDialog*>(this));
    edit->setObjectName(QStringLiteral("LibraryMetadataLineEdit"));
    edit->setClearButtonEnabled(false);
    if (!placeholderText.trimmed().isEmpty()) {
        edit->setPlaceholderText(placeholderText.trimmed());
    }

    auto* suffixLabel = new QLabel(suffixText, edit);
    suffixLabel->setObjectName(QStringLiteral("LibraryMetadataUnitSuffix"));
    edit->setTrailingWidget(suffixLabel);
    return edit;
}

TrailingWidgetLineEdit* LibraryMetadataEditDialog::createOfficialRatingEdit()
{
    auto* edit = new TrailingWidgetLineEdit(this);
    edit->setObjectName(QStringLiteral("LibraryMetadataLineEdit"));
    edit->setClearButtonEnabled(false);
    edit->setPlaceholderText(tr("e.g. PG-13, TV-MA"));

    auto* trailingBox = new QWidget(edit);
    auto* trailingLayout = new QHBoxLayout(trailingBox);
    trailingLayout->setContentsMargins(0, 0, 0, 0);
    trailingLayout->setSpacing(2);

    m_officialRatingClearBtn = new QToolButton(trailingBox);
    m_officialRatingClearBtn->setObjectName(QStringLiteral("OptionalDateClearBtn"));
    m_officialRatingClearBtn->setCursor(Qt::PointingHandCursor);
    m_officialRatingClearBtn->setFixedSize(20, 20);
    m_officialRatingClearBtn->setFocusPolicy(Qt::NoFocus);
    m_officialRatingClearBtn->setToolTip(tr("Clear"));
    m_officialRatingClearBtn->hide();
    trailingLayout->addWidget(m_officialRatingClearBtn);

    auto* dropBtn = new QToolButton(trailingBox);
    dropBtn->setObjectName(QStringLiteral("LibraryMetadataPickerBtn"));
    dropBtn->setCursor(Qt::PointingHandCursor);
    dropBtn->setFixedSize(22, 22);
    dropBtn->setFocusPolicy(Qt::NoFocus);
    dropBtn->setToolTip(tr("Choose preset rating"));
    trailingLayout->addWidget(dropBtn);

    edit->setTrailingWidget(trailingBox);

    connect(m_officialRatingClearBtn, &QToolButton::clicked, this, [edit]() {
        edit->clear();
        edit->setFocus();
    });
    connect(dropBtn, &QToolButton::clicked, this,
            &LibraryMetadataEditDialog::showOfficialRatingMenu);
    connect(edit, &QLineEdit::textChanged, this, [this, edit]() {
        if (m_officialRatingClearBtn) {
            m_officialRatingClearBtn->setVisible(!edit->text().isEmpty());
        }
    });

    return edit;
}

void LibraryMetadataEditDialog::showOfficialRatingMenu()
{
    if (!m_officialRatingEdit) {
        return;
    }

    auto* menu = new QMenu(this);
    menu->setObjectName(QStringLiteral("TagPresetMenu"));

    const QString current = m_officialRatingEdit->text().trimmed();
    auto* emptyAction = menu->addAction(tr("None"));
    emptyAction->setCheckable(true);
    emptyAction->setChecked(current.isEmpty());
    connect(emptyAction, &QAction::triggered, this, [this]() {
        if (m_officialRatingEdit) {
            m_officialRatingEdit->clear();
        }
    });

    if (!m_parentalRatingNames.isEmpty()) {
        menu->addSeparator();
    }

    for (const QString& ratingName : m_parentalRatingNames) {
        auto* action = menu->addAction(ratingName);
        action->setCheckable(true);
        action->setChecked(current.compare(ratingName, Qt::CaseInsensitive) == 0);
        connect(action, &QAction::triggered, this, [this, ratingName]() {
            if (m_officialRatingEdit) {
                m_officialRatingEdit->setText(ratingName);
            }
        });
    }

    menu->setMinimumWidth(qMax(150, m_officialRatingEdit->width()));
    menu->popup(m_officialRatingEdit->mapToGlobal(
        QPoint(0, m_officialRatingEdit->height() + 4)));
    connect(menu, &QMenu::aboutToHide, menu, &QMenu::deleteLater);
}

void LibraryMetadataEditDialog::addLockedFieldOption(FlowLayout* layout,
                                                     QString key,
                                                     QString labelText)
{
    auto* pill = new QPushButton(labelText, this);
    pill->setObjectName(QStringLiteral("LibraryMetadataLockPill"));
    pill->setCheckable(true);
    pill->setAutoDefault(false);
    pill->setCursor(Qt::PointingHandCursor);
    layout->addWidget(pill);

    connect(pill, &QPushButton::toggled, this, [this](bool) {
        markDirty();
        updateLockSummary();
        updateHeaderSummary();
    });

    LockedFieldOption option;
    option.key = std::move(key);
    option.label = std::move(labelText);
    option.pillButton = pill;
    m_lockedFieldOptions.append(option);
}

void LibraryMetadataEditDialog::onNavigationChanged(int index)
{
    if (!m_pageStack || index < 0 || index >= m_pageStack->count() ||
        index == m_currentPageIndex) {
        updateNavigationState();
        return;
    }

    m_currentPageIndex = index;
    m_pageStack->slideInIdx(index);
    updateNavigationState();
}

void LibraryMetadataEditDialog::updateNavigationState()
{
    for (int i = 0; i < m_navItems.size(); ++i) {
        if (QPushButton* button = m_navItems.at(i).button) {
            const QSignalBlocker blocker(button);
            button->setChecked(i == m_currentPageIndex);
        }
    }
}

void LibraryMetadataEditDialog::refreshNavIcons()
{
    for (const NavItem& item : m_navItems) {
        if (item.button && !item.iconPath.isEmpty()) {
            item.button->setIcon(ThemeManager::getAdaptiveIcon(item.iconPath));
        }
    }
}

void LibraryMetadataEditDialog::markDirty()
{
    if (m_isPopulating) {
        return;
    }

    if (!m_hasEdits) {
        m_hasEdits = true;
        if (m_resetButton) {
            m_resetButton->show();
        }
    }
}

void LibraryMetadataEditDialog::resetForm()
{
    qDebug() << "[LibraryMetadataEditDialog] Resetting form to initial item data";
    populateForm();
    updateHeaderSummary();
    updateOverviewCounter();
    updateLockSummary();
    updateSaveButtonState();
    ModernToast::showMessage(tr("Changes reverted"), 1500);
}

void LibraryMetadataEditDialog::commitAndAccept()
{
    if (m_genresEditor) {
        m_genresEditor->commitPendingText();
    }
    if (m_tagsEditor) {
        m_tagsEditor->commitPendingText();
    }
    if (m_studiosEditor) {
        m_studiosEditor->commitPendingText();
    }
    if (m_artistsEditor) {
        m_artistsEditor->commitPendingText();
    }
    if (m_composersEditor) {
        m_composersEditor->commitPendingText();
    }

    updateSaveButtonState();
    if (m_saveButton && !m_saveButton->isEnabled()) {
        return;
    }

    qDebug() << "[LibraryMetadataEditDialog] Accepted metadata changes"
             << "| name=" << (m_nameEdit ? m_nameEdit->text().trimmed() : QString())
             << "| lockData=" << (m_lockDataSwitch && m_lockDataSwitch->isChecked())
             << "| lockedFieldCount=" << lockedFieldKeys().size();
    accept();
}

QCoro::Task<void> LibraryMetadataEditDialog::loadRemoteOptions()
{
    QPointer<LibraryMetadataEditDialog> safeThis(this);
    QPointer<AdminService> adminService = m_adminService;
    if (!adminService) {
        co_return;
    }

    try {
        const AdminService::LocalizationOptions options =
            co_await adminService->getLocalizationOptions();
        if (!safeThis) {
            co_return;
        }

        const QString currentLanguage =
            safeThis->m_preferredLanguageCombo
                ? safeThis->m_preferredLanguageCombo->currentData().toString()
                : QString();
        const QString currentCountry =
            safeThis->m_metadataCountryCombo
                ? safeThis->m_metadataCountryCombo->currentData().toString()
                : QString();

        safeThis->m_availableCultures = options.cultures;
        safeThis->m_availableCountries = options.countries;
        safeThis->populateLanguageCombo(options.cultures, currentLanguage);
        safeThis->populateCountryCombo(options.countries, currentCountry);

        qDebug() << "[LibraryMetadataEditDialog] Loaded localization options"
                 << "| cultures=" << options.cultures.size()
                 << "| countries=" << options.countries.size();
    } catch (const std::exception& e) {
        qWarning() << "[LibraryMetadataEditDialog] Failed to load localization options"
                   << "| error=" << QString::fromUtf8(e.what());
    }

    if (!safeThis || !adminService) {
        co_return;
    }

    try {
        const QList<AdminParentalRatingInfo> ratings =
            co_await adminService->getParentalRatings();
        if (!safeThis) {
            co_return;
        }

        QStringList ratingNames;
        for (const AdminParentalRatingInfo& rating : ratings) {
            const QString name = rating.name.trimmed();
            if (!name.isEmpty() && !ratingNames.contains(name)) {
                ratingNames.append(name);
            }
        }
        if (!ratingNames.isEmpty()) {
            safeThis->m_parentalRatingNames = ratingNames;
        }

        qDebug() << "[LibraryMetadataEditDialog] Loaded parental rating presets"
                 << "| count=" << safeThis->m_parentalRatingNames.size();
    } catch (const std::exception& e) {
        qWarning() << "[LibraryMetadataEditDialog] Failed to load parental ratings"
                   << "| error=" << QString::fromUtf8(e.what());
    }
}

void LibraryMetadataEditDialog::populateLanguageCombo(
    const QList<LocalizationCulture>& cultures, const QString& preserveCode)
{
    if (!m_preferredLanguageCombo) {
        return;
    }

    const QSignalBlocker blocker(m_preferredLanguageCombo);
    m_preferredLanguageCombo->clear();
    m_preferredLanguageCombo->addItem(tr("Server Default"), QString());

    if (!cultures.isEmpty()) {
        QStringList addedCodes;
        for (const LocalizationCulture& culture : cultures) {
            const QString code = culture.canonicalCode();
            const QString label = culture.visibleName();
            if (code.isEmpty() || label.isEmpty() ||
                addedCodes.contains(code, Qt::CaseInsensitive)) {
                continue;
            }
            m_preferredLanguageCombo->addItem(
                QStringLiteral("%1 (%2)").arg(label, code), code);
            m_preferredLanguageCombo->setItemData(
                m_preferredLanguageCombo->count() - 1, label, Qt::ToolTipRole);
            addedCodes.append(code);
        }
    } else {
        m_preferredLanguageCombo->addItem(tr("English (en)"), QStringLiteral("en"));
        m_preferredLanguageCombo->addItem(tr("Chinese Simplified (zh-CN)"),
                                          QStringLiteral("zh-CN"));
        m_preferredLanguageCombo->addItem(tr("Chinese Traditional (zh-TW)"),
                                          QStringLiteral("zh-TW"));
        m_preferredLanguageCombo->addItem(tr("Chinese Hong Kong (zh-HK)"),
                                          QStringLiteral("zh-HK"));
        m_preferredLanguageCombo->addItem(tr("Japanese (ja)"), QStringLiteral("ja"));
        m_preferredLanguageCombo->addItem(tr("Korean (ko)"), QStringLiteral("ko"));
        m_preferredLanguageCombo->addItem(tr("French (fr)"), QStringLiteral("fr"));
        m_preferredLanguageCombo->addItem(tr("German (de)"), QStringLiteral("de"));
        m_preferredLanguageCombo->addItem(tr("Spanish (es)"), QStringLiteral("es"));
        m_preferredLanguageCombo->addItem(tr("Russian (ru)"), QStringLiteral("ru"));
        m_preferredLanguageCombo->addItem(tr("Portuguese (pt)"), QStringLiteral("pt"));
        m_preferredLanguageCombo->addItem(tr("Italian (it)"), QStringLiteral("it"));
    }

    applyComboCodeSelection(m_preferredLanguageCombo, preserveCode, true);
}

void LibraryMetadataEditDialog::populateCountryCombo(
    const QList<LocalizationCountry>& countries, const QString& preserveCode)
{
    if (!m_metadataCountryCombo) {
        return;
    }

    const QSignalBlocker blocker(m_metadataCountryCombo);
    m_metadataCountryCombo->clear();
    m_metadataCountryCombo->addItem(tr("Server Default"), QString());

    if (!countries.isEmpty()) {
        QStringList addedCodes;
        for (const LocalizationCountry& country : countries) {
            const QString code = country.canonicalCode();
            const QString label = country.visibleName();
            if (code.isEmpty() || label.isEmpty() ||
                addedCodes.contains(code, Qt::CaseInsensitive)) {
                continue;
            }
            m_metadataCountryCombo->addItem(
                QStringLiteral("%1 (%2)").arg(label, code), code);
            m_metadataCountryCombo->setItemData(
                m_metadataCountryCombo->count() - 1, label, Qt::ToolTipRole);
            addedCodes.append(code);
        }
    } else {
        m_metadataCountryCombo->addItem(tr("United States (US)"),
                                        QStringLiteral("US"));
        m_metadataCountryCombo->addItem(tr("China (CN)"), QStringLiteral("CN"));
        m_metadataCountryCombo->addItem(tr("Taiwan (TW)"), QStringLiteral("TW"));
        m_metadataCountryCombo->addItem(tr("Hong Kong (HK)"),
                                        QStringLiteral("HK"));
        m_metadataCountryCombo->addItem(tr("Japan (JP)"), QStringLiteral("JP"));
        m_metadataCountryCombo->addItem(tr("South Korea (KR)"),
                                        QStringLiteral("KR"));
        m_metadataCountryCombo->addItem(tr("United Kingdom (GB)"),
                                        QStringLiteral("GB"));
        m_metadataCountryCombo->addItem(tr("France (FR)"), QStringLiteral("FR"));
        m_metadataCountryCombo->addItem(tr("Germany (DE)"), QStringLiteral("DE"));
    }

    applyComboCodeSelection(m_metadataCountryCombo, preserveCode, false);
}

void LibraryMetadataEditDialog::applyComboCodeSelection(
    ModernComboBox* combo, const QString& rawCode, bool isLanguage) const
{
    if (!combo) {
        return;
    }

    const QString trimmed = rawCode.trimmed();
    if (trimmed.isEmpty()) {
        combo->setCurrentIndex(0);
        return;
    }

    const QString normalized =
        isLanguage ? normalizedCultureCode(trimmed) : normalizedCountryCode(trimmed);
    for (int i = 0; i < combo->count(); ++i) {
        const QString itemCode = combo->itemData(i).toString().trimmed();
        if (itemCode.compare(trimmed, Qt::CaseInsensitive) == 0 ||
            itemCode.compare(normalized, Qt::CaseInsensitive) == 0) {
            combo->setCurrentIndex(i);
            return;
        }
    }

    combo->addItem(trimmed, trimmed);
    combo->setCurrentIndex(combo->count() - 1);
}

QString LibraryMetadataEditDialog::normalizedCultureCode(
    const QString& value) const
{
    const QString trimmed = value.trimmed();
    if (trimmed.isEmpty()) {
        return {};
    }

    for (const LocalizationCulture& culture : m_availableCultures) {
        const QString canonical = culture.canonicalCode();
        for (const QString& candidate : culture.allCodes()) {
            if (candidate.compare(trimmed, Qt::CaseInsensitive) == 0) {
                return canonical.isEmpty() ? trimmed : canonical;
            }
        }
    }

    return trimmed;
}

QString LibraryMetadataEditDialog::normalizedCountryCode(
    const QString& value) const
{
    const QString trimmed = value.trimmed();
    if (trimmed.isEmpty()) {
        return {};
    }

    for (const LocalizationCountry& country : m_availableCountries) {
        const QString canonical = country.canonicalCode();
        for (const QString& candidate : country.allCodes()) {
            if (candidate.compare(trimmed, Qt::CaseInsensitive) == 0) {
                return canonical.isEmpty() ? trimmed : canonical;
            }
        }
    }

    return trimmed;
}

QJsonObject LibraryMetadataEditDialog::updatedItemData() const
{
    QJsonObject itemData = m_itemData;

    itemData.insert(QStringLiteral("Name"),
                    m_nameEdit ? m_nameEdit->text().trimmed() : QString());
    itemData.insert(QStringLiteral("OriginalTitle"),
                    m_originalTitleEdit ? m_originalTitleEdit->text().trimmed()
                                        : QString());
    itemData.insert(QStringLiteral("SortName"),
                    m_sortNameEdit ? m_sortNameEdit->text().trimmed()
                                   : QString());
    if (itemData.contains(QStringLiteral("ForcedSortName"))) {
        itemData.insert(QStringLiteral("ForcedSortName"),
                        m_sortNameEdit ? m_sortNameEdit->text().trimmed()
                                       : QString());
    }

    itemData.insert(QStringLiteral("Overview"),
                    m_overviewEdit ? m_overviewEdit->toPlainText().trimmed()
                                   : QString());

    const QString tagline = currentTagline();
    itemData.insert(QStringLiteral("Taglines"),
                    tagline.isEmpty() ? QJsonArray() : QJsonArray {tagline});
    if (itemData.contains(QStringLiteral("Tagline")) || !tagline.isEmpty()) {
        itemData.insert(QStringLiteral("Tagline"), tagline);
    }

    const QStringList genres =
        m_genresEditor ? m_genresEditor->values() : QStringList();
    itemData.insert(QStringLiteral("Genres"), stringArray(genres));
    itemData.insert(QStringLiteral("GenreItems"), namedObjectArray(genres));

    const QStringList tags =
        m_tagsEditor ? m_tagsEditor->values() : QStringList();
    itemData.insert(QStringLiteral("Tags"), stringArray(tags));
    itemData.insert(QStringLiteral("TagItems"), namedObjectArray(tags));

    const QStringList studios =
        m_studiosEditor ? m_studiosEditor->values() : QStringList();
    itemData.insert(QStringLiteral("Studios"), namedObjectArray(studios));

    const QString dateAdded =
        m_dateAddedEdit ? m_dateAddedEdit->dateText() : QString();
    if (dateAdded.isEmpty()) {
        itemData.remove(QStringLiteral("DateCreated"));
    } else {
        itemData.insert(QStringLiteral("DateCreated"),
                        normalizedDateCreated(dateAdded));
    }

    const QString productionYearText =
        m_productionYearEdit ? m_productionYearEdit->text().trimmed()
                             : QString();
    if (productionYearText.isEmpty()) {
        itemData.remove(QStringLiteral("ProductionYear"));
    } else {
        itemData.insert(QStringLiteral("ProductionYear"),
                        productionYearText.toInt());
    }

    const QString premiereDate = normalizedPremiereDate(
        m_premiereDateEdit ? m_premiereDateEdit->dateText() : QString());
    if (premiereDate.isEmpty()) {
        itemData.remove(QStringLiteral("PremiereDate"));
    } else {
        itemData.insert(QStringLiteral("PremiereDate"), premiereDate);
    }

    if (m_endDateEdit) {
        const QString endDate = normalizedDateWithOriginalTime(
            m_itemData, QStringLiteral("EndDate"), m_endDateEdit->dateText());
        if (endDate.isEmpty()) {
            itemData.remove(QStringLiteral("EndDate"));
        } else {
            itemData.insert(QStringLiteral("EndDate"), endDate);
        }
    }

    if (m_statusCombo) {
        const QString status = m_statusCombo->currentData().toString().trimmed();
        if (status.isEmpty()) {
            itemData.remove(QStringLiteral("Status"));
        } else {
            itemData.insert(QStringLiteral("Status"), status);
        }
    }

    if (m_runtimeMinutesEdit) {
        const QString runtimeText = m_runtimeMinutesEdit->text().trimmed();
        if (runtimeText.isEmpty()) {
            itemData.remove(QStringLiteral("RunTimeTicks"));
        } else {
            const double runtimeMinutes = runtimeText.toDouble();
            itemData.insert(
                QStringLiteral("RunTimeTicks"),
                static_cast<qint64>(runtimeMinutes *
                                    static_cast<double>(TicksPerMinute)));
        }
    }

    itemData.insert(
        QStringLiteral("OfficialRating"),
        m_officialRatingEdit ? m_officialRatingEdit->text().trimmed() : QString());

    if (m_customRatingEdit) {
        const QString customRating = m_customRatingEdit->text().trimmed();
        if (customRating.isEmpty()) {
            itemData.remove(QStringLiteral("CustomRating"));
        } else {
            itemData.insert(QStringLiteral("CustomRating"), customRating);
        }
    }

    const QString communityRatingText =
        m_communityRatingEdit ? m_communityRatingEdit->text().trimmed()
                              : QString();
    if (communityRatingText.isEmpty()) {
        itemData.remove(QStringLiteral("CommunityRating"));
    } else {
        itemData.insert(QStringLiteral("CommunityRating"),
                        communityRatingText.toDouble());
    }

    const QString criticRatingText =
        m_criticRatingEdit ? m_criticRatingEdit->text().trimmed() : QString();
    if (criticRatingText.isEmpty()) {
        itemData.remove(QStringLiteral("CriticRating"));
    } else {
        itemData.insert(QStringLiteral("CriticRating"),
                        criticRatingText.toDouble());
    }

    QJsonObject providerIds =
        itemData.value(QStringLiteral("ProviderIds")).toObject();
    setProviderIdValue(providerIds, {QStringLiteral("Imdb")},
                       m_imdbIdEdit ? m_imdbIdEdit->text() : QString());
    setProviderIdValue(providerIds,
                       {QStringLiteral("Tmdb"), QStringLiteral("TheMovieDb")},
                       m_movieDbIdEdit ? m_movieDbIdEdit->text() : QString());
    setProviderIdValue(providerIds,
                       {QStringLiteral("Tvdb"), QStringLiteral("TheTVDB")},
                       m_tvdbIdEdit ? m_tvdbIdEdit->text() : QString());
    for (const ExtraProviderField& field : m_extraProviderFields) {
        if (!field.edit) {
            continue;
        }
        setProviderIdValue(providerIds, {field.key}, field.edit->text());
    }
    itemData.insert(QStringLiteral("ProviderIds"), providerIds);

    if (m_albumEdit) {
        const QString album = m_albumEdit->text().trimmed();
        if (album.isEmpty()) {
            itemData.remove(QStringLiteral("Album"));
        } else {
            itemData.insert(QStringLiteral("Album"), album);
        }
    }

    if (m_albumArtistEdit) {
        const QString albumArtistName = m_albumArtistEdit->text().trimmed();
        if (albumArtistName.isEmpty()) {
            itemData.remove(QStringLiteral("AlbumArtist"));
        } else {
            QJsonObject albumArtist;
            albumArtist.insert(QStringLiteral("Name"), albumArtistName);
            itemData.insert(QStringLiteral("AlbumArtist"), albumArtist);
        }
    }

    if (m_artistsEditor) {
        itemData.insert(QStringLiteral("Artists"),
                        namedObjectArray(m_artistsEditor->values()));
    }

    if (m_composersEditor) {
        itemData.insert(QStringLiteral("Composers"),
                        stringArray(m_composersEditor->values()));
    }

    if (m_channelNumberEdit) {
        const QString channelNumber = m_channelNumberEdit->text().trimmed();
        if (channelNumber.isEmpty()) {
            itemData.remove(QStringLiteral("ChannelNumber"));
        } else {
            itemData.insert(QStringLiteral("ChannelNumber"), channelNumber);
        }
    }

    if (m_placeOfBirthEdit) {
        const QString placeOfBirth = m_placeOfBirthEdit->text().trimmed();
        if (shouldShowPersonMetadata()) {
            QStringList locations = placeOfBirth.split(';', Qt::SkipEmptyParts);
            for (QString& location : locations) {
                location = location.trimmed();
            }
            locations.removeAll(QString());
            itemData.insert(QStringLiteral("ProductionLocations"),
                            stringArray(locations));
        } else if (placeOfBirth.isEmpty()) {
            itemData.remove(QStringLiteral("PlaceOfBirth"));
        } else {
            itemData.insert(QStringLiteral("PlaceOfBirth"), placeOfBirth);
        }
    }

    if (m_parentIndexNumberEdit) {
        const QString parentIndexNumber =
            m_parentIndexNumberEdit->text().trimmed();
        if (parentIndexNumber.isEmpty()) {
            itemData.remove(QStringLiteral("ParentIndexNumber"));
        } else {
            itemData.insert(QStringLiteral("ParentIndexNumber"),
                            parentIndexNumber.toInt());
        }
    }

    if (m_indexNumberEdit) {
        const QString indexNumber = m_indexNumberEdit->text().trimmed();
        if (indexNumber.isEmpty()) {
            itemData.remove(QStringLiteral("IndexNumber"));
        } else {
            itemData.insert(QStringLiteral("IndexNumber"), indexNumber.toInt());
        }
    }

    if (m_preferredLanguageCombo) {
        const QString preferredLanguage =
            m_preferredLanguageCombo->currentData().toString().trimmed();
        if (preferredLanguage.isEmpty()) {
            itemData.remove(QStringLiteral("PreferredMetadataLanguage"));
        } else {
            itemData.insert(QStringLiteral("PreferredMetadataLanguage"),
                            preferredLanguage);
        }
    }

    if (m_metadataCountryCombo) {
        const QString countryCode =
            m_metadataCountryCombo->currentData().toString().trimmed();
        if (countryCode.isEmpty()) {
            itemData.remove(QStringLiteral("MetadataCountryCode"));
        } else {
            itemData.insert(QStringLiteral("MetadataCountryCode"), countryCode);
        }
    }

    itemData.insert(QStringLiteral("LockedFields"),
                    stringArray(lockedFieldKeys()));
    itemData.insert(QStringLiteral("LockData"),
                    m_lockDataSwitch && m_lockDataSwitch->isChecked());

    return itemData;
}

QString LibraryMetadataEditDialog::providerIdValue(
    const QStringList& keys) const
{
    const QJsonObject providerIds =
        m_itemData.value(QStringLiteral("ProviderIds")).toObject();
    for (const QString& key : keys) {
        const QString value = providerIds.value(key).toString().trimmed();
        if (!value.isEmpty()) {
            return value;
        }
    }

    return {};
}

void LibraryMetadataEditDialog::setProviderIdValue(QJsonObject& providerIds,
                                                   const QStringList& keys,
                                                   QString value) const
{
    value = value.trimmed();
    for (const QString& key : keys) {
        if (key.trimmed().isEmpty()) {
            continue;
        }

        if (value.isEmpty()) {
            providerIds.remove(key);
        } else {
            providerIds.insert(key, value);
        }
    }
}

QStringList LibraryMetadataEditDialog::valuesFromJson(
    const QJsonValue& value) const
{
    return valuesFromValue(value);
}

QString LibraryMetadataEditDialog::currentTagline() const
{
    return m_taglineEdit ? m_taglineEdit->text().trimmed() : QString();
}

QString LibraryMetadataEditDialog::normalizedPremiereDate(
    QString dateText) const
{
    return normalizedDateWithOriginalTime(
        m_itemData, QStringLiteral("PremiereDate"), std::move(dateText));
}

QString LibraryMetadataEditDialog::displayPath() const
{
    const QString directPath =
        m_itemData.value(QStringLiteral("Path")).toString().trimmed();
    if (!directPath.isEmpty()) {
        return directPath;
    }

    const QJsonArray mediaSources =
        m_itemData.value(QStringLiteral("MediaSources")).toArray();
    for (const QJsonValue& sourceValue : mediaSources) {
        const QString path =
            sourceValue.toObject().value(QStringLiteral("Path")).toString().trimmed();
        if (!path.isEmpty()) {
            return path;
        }
    }

    return {};
}

QString LibraryMetadataEditDialog::itemTypeDisplayName() const
{
    const QString type =
        m_itemData.value(QStringLiteral("Type")).toString().trimmed();
    if (type.compare(QStringLiteral("Movie"), Qt::CaseInsensitive) == 0) {
        return tr("Movie");
    }
    if (type.compare(QStringLiteral("Series"), Qt::CaseInsensitive) == 0) {
        return tr("Series");
    }
    if (type.compare(QStringLiteral("Season"), Qt::CaseInsensitive) == 0) {
        return tr("Season");
    }
    if (type.compare(QStringLiteral("Episode"), Qt::CaseInsensitive) == 0) {
        return tr("Episode");
    }
    if (type.compare(QStringLiteral("Person"), Qt::CaseInsensitive) == 0) {
        return tr("Person");
    }
    if (type.compare(QStringLiteral("MusicAlbum"), Qt::CaseInsensitive) == 0) {
        return tr("Album");
    }
    if (type.compare(QStringLiteral("MusicArtist"), Qt::CaseInsensitive) == 0) {
        return tr("Artist");
    }
    if (type.compare(QStringLiteral("Audio"), Qt::CaseInsensitive) == 0) {
        return tr("Audio");
    }
    if (type.compare(QStringLiteral("MusicVideo"), Qt::CaseInsensitive) == 0) {
        return tr("Music Video");
    }
    if (type.compare(QStringLiteral("BoxSet"), Qt::CaseInsensitive) == 0) {
        return tr("Collection");
    }
    if (type.compare(QStringLiteral("Video"), Qt::CaseInsensitive) == 0) {
        return tr("Video");
    }
    if (type.compare(QStringLiteral("Channel"), Qt::CaseInsensitive) == 0) {
        return tr("Channel");
    }
    return type.isEmpty() ? tr("Item") : type;
}

QStringList LibraryMetadataEditDialog::lockedFieldKeys() const
{
    QStringList keys;
    for (const LockedFieldOption& option : m_lockedFieldOptions) {
        if (option.pillButton && option.pillButton->isChecked() &&
            !option.key.trimmed().isEmpty() && !keys.contains(option.key)) {
            keys.append(option.key);
        }
    }
    return keys;
}

bool LibraryMetadataEditDialog::shouldShowSeriesMetadata() const
{
    const QString itemType =
        m_itemData.value(QStringLiteral("Type")).toString().trimmed();
    return isItemType(itemType, {"Series", "Season", "Episode"}) ||
           containsAnyKey(m_itemData, {"Status", "EndDate"});
}

bool LibraryMetadataEditDialog::shouldShowMusicMetadata() const
{
    const QString itemType =
        m_itemData.value(QStringLiteral("Type")).toString().trimmed();
    return itemType.startsWith(QStringLiteral("Music"), Qt::CaseInsensitive) ||
           isItemType(itemType, {"Audio", "MusicVideo"}) ||
           containsAnyKey(m_itemData,
                          {"Album", "AlbumArtist", "Artists", "Composers"});
}

bool LibraryMetadataEditDialog::shouldShowPersonMetadata() const
{
    return isItemType(m_itemData.value(QStringLiteral("Type")).toString(),
                      {"Person"}) ||
           m_itemData.contains(QStringLiteral("PlaceOfBirth"));
}

bool LibraryMetadataEditDialog::shouldShowChannelMetadata() const
{
    return isItemType(m_itemData.value(QStringLiteral("Type")).toString(),
                      {"Channel"}) ||
           m_itemData.contains(QStringLiteral("ChannelNumber"));
}

bool LibraryMetadataEditDialog::shouldShowIndexMetadata() const
{
    const QString itemType =
        m_itemData.value(QStringLiteral("Type")).toString().trimmed();
    return containsAnyKey(m_itemData, {"ParentIndexNumber", "IndexNumber"}) ||
           isItemType(itemType, {"Season", "Episode", "Audio"});
}

bool LibraryMetadataEditDialog::shouldShowRuntimeMetadata() const
{
    const QString itemType =
        m_itemData.value(QStringLiteral("Type")).toString().trimmed();
    return m_itemData.contains(QStringLiteral("RunTimeTicks")) ||
           isItemType(itemType, {"Movie", "Video", "Episode", "Series",
                                 "Season", "Audio", "Trailer", "MusicVideo"});
}

void LibraryMetadataEditDialog::populateForm()
{
    m_isPopulating = true;

    if (m_nameEdit) {
        m_nameEdit->setText(m_itemData.value(QStringLiteral("Name")).toString());
        m_nameEdit->setFocus();
        m_nameEdit->selectAll();
    }

    if (m_originalTitleEdit) {
        m_originalTitleEdit->setText(
            m_itemData.value(QStringLiteral("OriginalTitle")).toString());
    }

    if (m_sortNameEdit) {
        m_sortNameEdit->setText(
            m_itemData.value(QStringLiteral("SortName")).toString());
    }

    if (m_taglineEdit) {
        const QString tagline =
            !m_itemData.value(QStringLiteral("Tagline")).toString().trimmed().isEmpty()
                ? m_itemData.value(QStringLiteral("Tagline")).toString().trimmed()
                : firstNonEmptyValue(m_itemData.value(QStringLiteral("Taglines")));
        m_taglineEdit->setText(tagline);
    }

    if (m_overviewEdit) {
        m_overviewEdit->setPlainText(
            m_itemData.value(QStringLiteral("Overview")).toString());
    }

    if (m_genresEditor) {
        const QStringList genreItems =
            valuesFromJson(m_itemData.value(QStringLiteral("GenreItems")));
        m_genresEditor->setValues(
            genreItems.isEmpty()
                ? valuesFromJson(m_itemData.value(QStringLiteral("Genres")))
                : genreItems);
    }

    if (m_tagsEditor) {
        const QStringList tagItems =
            valuesFromJson(m_itemData.value(QStringLiteral("TagItems")));
        m_tagsEditor->setValues(
            tagItems.isEmpty()
                ? valuesFromJson(m_itemData.value(QStringLiteral("Tags")))
                : tagItems);
    }

    if (m_studiosEditor) {
        m_studiosEditor->setValues(
            valuesFromJson(m_itemData.value(QStringLiteral("Studios"))));
    }

    if (m_dateAddedEdit) {
        m_dateAddedEdit->setDateText(localDateTimeDisplayText(
            m_itemData.value(QStringLiteral("DateCreated")).toString()));
    }

    if (m_productionYearEdit) {
        const int productionYear =
            m_itemData.contains(QStringLiteral("ProductionYear"))
                ? m_itemData.value(QStringLiteral("ProductionYear")).toInt()
                : 0;
        m_productionYearEdit->setText(
            productionYear > 0 ? QString::number(productionYear) : QString());
    }

    if (m_premiereDateEdit) {
        m_premiereDateEdit->setDateText(
            dateOnlyText(m_itemData.value(QStringLiteral("PremiereDate")).toString()));
    }

    if (m_endDateEdit) {
        m_endDateEdit->setDateText(
            dateOnlyText(m_itemData.value(QStringLiteral("EndDate")).toString()));
    }

    if (m_statusCombo) {
        const QSignalBlocker blocker(m_statusCombo);
        const QString status =
            m_itemData.value(QStringLiteral("Status")).toString().trimmed();
        int matchedIndex = 0;
        if (!status.isEmpty()) {
            matchedIndex = -1;
            for (int i = 0; i < m_statusCombo->count(); ++i) {
                if (m_statusCombo->itemData(i).toString().compare(
                        status, Qt::CaseInsensitive) == 0) {
                    matchedIndex = i;
                    break;
                }
            }
            if (matchedIndex < 0) {
                m_statusCombo->addItem(status, status);
                matchedIndex = m_statusCombo->count() - 1;
            }
        }
        m_statusCombo->setCurrentIndex(matchedIndex);
    }

    if (m_runtimeMinutesEdit) {
        m_runtimeMinutesEdit->setText(
            minutesTextFromTicks(m_itemData.value(QStringLiteral("RunTimeTicks"))));
    }

    if (m_officialRatingEdit) {
        m_officialRatingEdit->setText(
            m_itemData.value(QStringLiteral("OfficialRating")).toString());
        if (m_officialRatingClearBtn) {
            m_officialRatingClearBtn->setVisible(
                !m_officialRatingEdit->text().isEmpty());
        }
    }

    if (m_customRatingEdit) {
        m_customRatingEdit->setText(
            m_itemData.value(QStringLiteral("CustomRating")).toString());
    }

    if (m_communityRatingEdit) {
        m_communityRatingEdit->setText(
            m_itemData.contains(QStringLiteral("CommunityRating"))
                ? numberText(m_itemData.value(QStringLiteral("CommunityRating")))
                : QString());
    }

    if (m_criticRatingEdit) {
        m_criticRatingEdit->setText(
            m_itemData.contains(QStringLiteral("CriticRating"))
                ? numberText(m_itemData.value(QStringLiteral("CriticRating")))
                : QString());
    }

    if (m_imdbIdEdit) {
        m_imdbIdEdit->setText(providerIdValue({QStringLiteral("Imdb")}));
    }

    if (m_movieDbIdEdit) {
        m_movieDbIdEdit->setText(
            providerIdValue({QStringLiteral("Tmdb"),
                             QStringLiteral("TheMovieDb")}));
    }

    if (m_tvdbIdEdit) {
        m_tvdbIdEdit->setText(
            providerIdValue({QStringLiteral("Tvdb"),
                             QStringLiteral("TheTVDB")}));
    }

    for (const ExtraProviderField& field : m_extraProviderFields) {
        if (field.edit) {
            field.edit->setText(providerIdValue({field.key}));
        }
    }

    if (m_albumEdit) {
        m_albumEdit->setText(
            m_itemData.value(QStringLiteral("Album")).toString());
    }

    if (m_albumArtistEdit) {
        const QJsonValue albumArtistValue =
            m_itemData.value(QStringLiteral("AlbumArtist"));
        if (albumArtistValue.isObject()) {
            m_albumArtistEdit->setText(
                albumArtistValue.toObject()
                    .value(QStringLiteral("Name"))
                    .toString());
        } else {
            m_albumArtistEdit->setText(albumArtistValue.toString());
        }
    }

    if (m_artistsEditor) {
        m_artistsEditor->setValues(
            valuesFromJson(m_itemData.value(QStringLiteral("Artists"))));
    }

    if (m_composersEditor) {
        m_composersEditor->setValues(
            valuesFromJson(m_itemData.value(QStringLiteral("Composers"))));
    }

    if (m_channelNumberEdit) {
        m_channelNumberEdit->setText(
            m_itemData.value(QStringLiteral("ChannelNumber")).toString());
    }

    if (m_placeOfBirthEdit) {
        m_placeOfBirthEdit->setText(
            shouldShowPersonMetadata()
                ? valuesFromJson(
                      m_itemData.value(QStringLiteral("ProductionLocations")))
                      .join(QStringLiteral("; "))
                : m_itemData.value(QStringLiteral("PlaceOfBirth")).toString());
    }

    if (m_parentIndexNumberEdit) {
        m_parentIndexNumberEdit->setText(
            m_itemData.contains(QStringLiteral("ParentIndexNumber"))
                ? QString::number(
                      m_itemData.value(QStringLiteral("ParentIndexNumber")).toInt())
                : QString());
    }

    if (m_indexNumberEdit) {
        m_indexNumberEdit->setText(
            m_itemData.contains(QStringLiteral("IndexNumber"))
                ? QString::number(
                      m_itemData.value(QStringLiteral("IndexNumber")).toInt())
                : QString());
    }

    if (m_preferredLanguageCombo) {
        const QSignalBlocker blocker(m_preferredLanguageCombo);
        applyComboCodeSelection(
            m_preferredLanguageCombo,
            m_itemData.value(QStringLiteral("PreferredMetadataLanguage")).toString(),
            true);
    }

    if (m_metadataCountryCombo) {
        const QSignalBlocker blocker(m_metadataCountryCombo);
        applyComboCodeSelection(
            m_metadataCountryCombo,
            m_itemData.value(QStringLiteral("MetadataCountryCode")).toString(),
            false);
    }

    if (m_lockDataSwitch) {
        const QSignalBlocker blocker(m_lockDataSwitch);
        m_lockDataSwitch->setChecked(
            m_itemData.value(QStringLiteral("LockData")).toBool(false));
    }

    populateLockedFieldChecks();

    m_hasEdits = false;
    if (m_resetButton) {
        m_resetButton->hide();
    }
    m_isPopulating = false;
}

void LibraryMetadataEditDialog::populateLockedFieldChecks()
{
    const QStringList lockedFields =
        valuesFromJson(m_itemData.value(QStringLiteral("LockedFields")));
    for (LockedFieldOption& option : m_lockedFieldOptions) {
        if (option.pillButton) {
            const QSignalBlocker blocker(option.pillButton);
            option.pillButton->setChecked(lockedFields.contains(option.key));
        }
    }
}

void LibraryMetadataEditDialog::updateHeaderSummary()
{
    if (m_headerTitleLabel) {
        const QString title =
            m_nameEdit ? m_nameEdit->text().trimmed() : QString();
        m_headerTitleLabel->setFullText(title.isEmpty() ? tr("Untitled") : title);
    }

    if (m_headerTypeBadge) {
        m_headerTypeBadge->setText(itemTypeDisplayName());
    }

    if (m_headerMetaBadge) {
        QStringList metaParts;
        const QString itemType =
            m_itemData.value(QStringLiteral("Type")).toString().trimmed();
        if (m_parentIndexNumberEdit && m_indexNumberEdit) {
            const QString parentNum = m_parentIndexNumberEdit->text().trimmed();
            const QString indexNum = m_indexNumberEdit->text().trimmed();
            if (itemType.compare(QStringLiteral("Episode"), Qt::CaseInsensitive) == 0) {
                if (!parentNum.isEmpty() && !indexNum.isEmpty()) {
                    metaParts.append(QStringLiteral("S%1 \u00B7 E%2")
                                         .arg(parentNum.toInt(), 2, 10, QChar('0'))
                                         .arg(indexNum.toInt(), 2, 10, QChar('0')));
                } else if (!indexNum.isEmpty()) {
                    metaParts.append(QStringLiteral("E%1")
                                         .arg(indexNum.toInt(), 2, 10, QChar('0')));
                }
            } else if (itemType.compare(QStringLiteral("Season"), Qt::CaseInsensitive) == 0) {
                if (!indexNum.isEmpty()) {
                    metaParts.append(tr("Season %1").arg(indexNum));
                }
            } else {
                if (!parentNum.isEmpty() && !indexNum.isEmpty()) {
                    metaParts.append(QStringLiteral("%1 \u00B7 #%2").arg(parentNum, indexNum));
                } else if (!indexNum.isEmpty()) {
                    metaParts.append(QStringLiteral("#%1").arg(indexNum));
                }
            }
        }

        if (m_productionYearEdit) {
            const QString year = m_productionYearEdit->text().trimmed();
            if (!year.isEmpty()) {
                metaParts.append(year);
            }
        }

        const QString metaText = metaParts.join(QStringLiteral(" \u00B7 "));
        m_headerMetaBadge->setText(metaText);
        m_headerMetaBadge->setVisible(!metaText.isEmpty());
    }

    if (m_headerLockBadge) {
        const bool lockAll = m_lockDataSwitch && m_lockDataSwitch->isChecked();
        const int lockedCount = lockedFieldKeys().size();
        if (lockAll) {
            m_headerLockBadge->setText(tr("Locked"));
            m_headerLockBadge->show();
        } else if (lockedCount > 0) {
            m_headerLockBadge->setText(tr("%1 locked").arg(lockedCount));
            m_headerLockBadge->show();
        } else {
            m_headerLockBadge->hide();
        }
    }
}

void LibraryMetadataEditDialog::updateOverviewCounter()
{
    if (!m_overviewCountLabel || !m_overviewEdit) {
        return;
    }

    const int length = m_overviewEdit->toPlainText().trimmed().size();
    m_overviewCountLabel->setText(tr("%1 chars").arg(length));
}

void LibraryMetadataEditDialog::updateLockSummary()
{
    const int total = m_lockedFieldOptions.size();
    const int selected = lockedFieldKeys().size();

    if (m_lockedCountBadge) {
        m_lockedCountBadge->setText(tr("%1 / %2 locked").arg(selected).arg(total));
    }
    if (m_selectAllLocksButton) {
        m_selectAllLocksButton->setEnabled(selected < total);
    }
    if (m_clearLocksButton) {
        m_clearLocksButton->setEnabled(selected > 0);
    }
    if (m_lockGlobalHintLabel && m_lockDataSwitch) {
        m_lockGlobalHintLabel->setVisible(m_lockDataSwitch->isChecked());
    }
}

void LibraryMetadataEditDialog::updateSaveButtonState()
{
    if (!m_saveButton) {
        return;
    }

    QString errorText;
    if (!m_nameEdit || m_nameEdit->text().trimmed().isEmpty()) {
        errorText = tr("Name cannot be empty");
    } else if (m_premiereDateEdit && !m_premiereDateEdit->isValidOrEmpty()) {
        errorText = tr("Invalid date format in Release & Ratings");
    } else if (m_endDateEdit && !m_endDateEdit->isValidOrEmpty()) {
        errorText = tr("Invalid date format in Release & Ratings");
    } else if (m_dateAddedEdit && !m_dateAddedEdit->isValidOrEmpty()) {
        errorText = tr("Invalid date format in Release & Ratings");
    }

    m_saveButton->setEnabled(errorText.isEmpty());
    if (m_validationLabel) {
        m_validationLabel->setText(errorText);
        m_validationLabel->setVisible(!errorText.isEmpty());
    }
}
