#pragma once

#include "anime4kshadermanager.h"

#include <QWidget>
#include <QHash>
#include <QTimer>

class DiscreteSlider;
class QAbstractButton;
class QAction;
class QLabel;
class QLineEdit;
class QStackedWidget;
class QListWidgetItem;
class QToolButton;
class ShaderListWidget;
namespace QEmbyPluginSettings { struct Ui; }

class Anime4KSettings final : public QWidget
{
    Q_OBJECT
public:
    Anime4KSettings(QWidget *parent, const QEmbyPluginSettings::Ui &ui);
    void setAdaptiveTier(int tier);
    static QString presetName(Anime4KShaderManager::Preset preset);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;
    void showEvent(QShowEvent *event) override;

private:
    void reload();
    void updateChainHeader(const Anime4KShaderManager::Settings &settings);
    void updateChainAction();
    void applyChainAction();
    void reloadCatalog(const QStringList &selectedIds);
    void filterCatalog();
    void updateEditorIcons();
    QIcon editorIcon(const QString &path) const;
    void insertShaders(const QStringList &ids, int position);
    void importShaders();
    void removeChainShaders(const QList<int> &rows);
    void deleteImportedShaders(const QList<int> &rows);
    QString shaderLabel(const Anime4KShaderManager::Shader &shader) const;
    QListWidgetItem *createShaderItem(const QString &id, bool inChain) const;
    void saveChain();

    const QEmbyPluginSettings::Ui &m_ui;
    Anime4KShaderManager m_shaders;
    QHash<QString, Anime4KShaderManager::Shader> m_catalogEntries;
    DiscreteSlider *m_preset;
    QAbstractButton *m_animationOnly;
    QLineEdit *m_search;
    ShaderListWidget *m_catalog;
    ShaderListWidget *m_chain;
    QAction *m_searchIcon = nullptr;
    QToolButton *m_import;
    QLabel *m_chainTitle;
    QLabel *m_chainHint;
    QAbstractButton *m_chainAction;
    QStackedWidget *m_pages;
    QLabel *m_adaptiveTitle;
    QStringList m_tierNames;
    QTimer m_clearConfirmationTimer;
    bool m_saving = false;
};
