#ifndef LIBRARYMETADATAEDITDIALOG_H
#define LIBRARYMETADATAEDITDIALOG_H

#include "moderndialogbase.h"
#include <QJsonObject>
#include <QJsonValue>
#include <QList>
#include <QPointer>
#include <QStringList>
#include <models/admin/adminmodels.h>
#include <optional>
#include <qcorotask.h>

class AdminService;
class ElidedLabel;
class FlowLayout;
class MetadataTagEditor;
class ModernComboBox;
class ModernSwitch;
class OptionalDateEdit;
class QFrame;
class QGridLayout;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QToolButton;
class QVBoxLayout;
class SlidingStackedWidget;
class TrailingWidgetLineEdit;

class LibraryMetadataEditDialog : public ModernDialogBase
{
    Q_OBJECT
public:
    explicit LibraryMetadataEditDialog(QJsonObject itemData,
                                       QWidget* parent = nullptr,
                                       AdminService* adminService = nullptr);

    QJsonObject updatedItemData() const;

private:
    struct LockedFieldOption {
        QString key;
        QString label;
        QPushButton* pillButton = nullptr;
    };

    struct ExtraProviderField {
        QString key;
        QLineEdit* edit = nullptr;
    };

    struct NavItem {
        QPushButton* button = nullptr;
        QString iconPath;
    };

    QFrame* createSidebar();
    QWidget* createBasicPage();
    QWidget* createClassificationPage();
    QWidget* createReleaseRatingsPage();
    QWidget* createExternalIdsPage();
    QWidget* createSettingsLocksPage();
    QFrame* createFooterBar();

    QWidget* createPageHeader(const QString& title, const QString& subtitle,
                              QWidget* parent) const;
    QWidget* createSectionDivider(const QString& title, QWidget* parent,
                                  QWidget* trailingWidget = nullptr) const;
    QWidget* createFieldBlock(const QString& labelText, QWidget* field,
                              QWidget* parent, bool required = false,
                              const QString& hintText = QString()) const;
    QLineEdit* createLineEdit(QString placeholderText = QString(),
                              bool readOnly = false) const;
    TrailingWidgetLineEdit* createSuffixLineEdit(
        const QString& suffixText,
        QString placeholderText = QString()) const;
    TrailingWidgetLineEdit* createOfficialRatingEdit();
    void showOfficialRatingMenu();
    void addLockedFieldOption(FlowLayout* layout, QString key,
                              QString labelText);

    void onNavigationChanged(int index);
    void updateNavigationState();
    void refreshNavIcons();
    void markDirty();
    void resetForm();
    void commitAndAccept();

    QCoro::Task<void> loadRemoteOptions();
    void populateLanguageCombo(const QList<LocalizationCulture>& cultures,
                               const QString& preserveCode);
    void populateCountryCombo(const QList<LocalizationCountry>& countries,
                              const QString& preserveCode);
    void applyComboCodeSelection(ModernComboBox* combo, const QString& rawCode,
                                 bool isLanguage) const;
    QString normalizedCultureCode(const QString& value) const;
    QString normalizedCountryCode(const QString& value) const;

    QString providerIdValue(const QStringList& keys) const;
    void setProviderIdValue(QJsonObject& providerIds, const QStringList& keys,
                            QString value) const;
    QStringList valuesFromJson(const QJsonValue& value) const;
    QString currentTagline() const;
    QString normalizedPremiereDate(QString dateText) const;
    QString displayPath() const;
    QString itemTypeDisplayName() const;
    QStringList lockedFieldKeys() const;

    bool shouldShowSeriesMetadata() const;
    bool shouldShowMusicMetadata() const;
    bool shouldShowPersonMetadata() const;
    bool shouldShowChannelMetadata() const;
    bool shouldShowIndexMetadata() const;
    bool shouldShowRuntimeMetadata() const;

    void populateForm();
    void populateLockedFieldChecks();
    void updateHeaderSummary();
    void updateOverviewCounter();
    void updateLockSummary();
    void updateSaveButtonState();

    QJsonObject m_itemData;
    QPointer<AdminService> m_adminService;
    std::optional<QCoro::Task<void>> m_optionsTask;
    QList<LocalizationCulture> m_availableCultures;
    QList<LocalizationCountry> m_availableCountries;
    QStringList m_parentalRatingNames;


    ElidedLabel* m_headerTitleLabel = nullptr;
    QLabel* m_headerTypeBadge = nullptr;
    QLabel* m_headerMetaBadge = nullptr;
    QLabel* m_headerLockBadge = nullptr;
    ElidedLabel* m_headerPathLabel = nullptr;
    QList<NavItem> m_navItems;


    SlidingStackedWidget* m_pageStack = nullptr;
    int m_currentPageIndex = 0;


    QLineEdit* m_nameEdit = nullptr;
    QLineEdit* m_originalTitleEdit = nullptr;
    QLineEdit* m_sortNameEdit = nullptr;
    QLineEdit* m_taglineEdit = nullptr;
    QPlainTextEdit* m_overviewEdit = nullptr;
    QLabel* m_overviewCountLabel = nullptr;


    MetadataTagEditor* m_genresEditor = nullptr;
    MetadataTagEditor* m_tagsEditor = nullptr;
    MetadataTagEditor* m_studiosEditor = nullptr;
    MetadataTagEditor* m_artistsEditor = nullptr;
    MetadataTagEditor* m_composersEditor = nullptr;


    QLineEdit* m_productionYearEdit = nullptr;
    OptionalDateEdit* m_premiereDateEdit = nullptr;
    OptionalDateEdit* m_endDateEdit = nullptr;
    OptionalDateEdit* m_dateAddedEdit = nullptr;
    ModernComboBox* m_statusCombo = nullptr;
    TrailingWidgetLineEdit* m_runtimeMinutesEdit = nullptr;
    TrailingWidgetLineEdit* m_officialRatingEdit = nullptr;
    QToolButton* m_officialRatingClearBtn = nullptr;
    QLineEdit* m_customRatingEdit = nullptr;
    TrailingWidgetLineEdit* m_communityRatingEdit = nullptr;
    TrailingWidgetLineEdit* m_criticRatingEdit = nullptr;
    QLineEdit* m_albumEdit = nullptr;
    QLineEdit* m_albumArtistEdit = nullptr;
    QLineEdit* m_channelNumberEdit = nullptr;
    QLineEdit* m_placeOfBirthEdit = nullptr;
    QLineEdit* m_parentIndexNumberEdit = nullptr;
    QLineEdit* m_indexNumberEdit = nullptr;


    QLineEdit* m_imdbIdEdit = nullptr;
    QLineEdit* m_movieDbIdEdit = nullptr;
    QLineEdit* m_tvdbIdEdit = nullptr;
    QList<ExtraProviderField> m_extraProviderFields;


    ModernComboBox* m_preferredLanguageCombo = nullptr;
    ModernComboBox* m_metadataCountryCombo = nullptr;
    ModernSwitch* m_lockDataSwitch = nullptr;
    QLabel* m_lockGlobalHintLabel = nullptr;
    QLabel* m_lockedCountBadge = nullptr;
    QPushButton* m_selectAllLocksButton = nullptr;
    QPushButton* m_clearLocksButton = nullptr;
    QList<LockedFieldOption> m_lockedFieldOptions;


    QPushButton* m_resetButton = nullptr;
    QLabel* m_validationLabel = nullptr;
    QPushButton* m_saveButton = nullptr;

    bool m_isPopulating = false;
    bool m_hasEdits = false;
};

#endif 
