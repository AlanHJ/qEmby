#include "subtitlefontcombobox.h"

#include "fontpreviewitemdelegate.h"
#include "../utils/subtitleoptionutils.h"

#include <QAbstractItemModel>
#include <QDebug>
#include <QElapsedTimer>
#include <QSet>
#include <QSignalBlocker>
#include <QStandardItem>
#include <QStandardItemModel>

SubtitleFontComboBox::SubtitleFontComboBox(QWidget *surface,
                                           const QString &automaticLabel,
                                           const QString &automaticValue,
                                           const QString &previewSample,
                                           QWidget *parent)
    : ModernComboBox(parent),
      m_automaticLabel(automaticLabel),
      m_automaticValue(automaticValue)
{
    setObjectName(QStringLiteral("playerSubtitleFontCombo"));
    setPopupSurface(surface);
    setFieldPopupFontPreview(previewSample);
    setMaxVisibleItems(7);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    setMinimumWidth(80);
    setMaxTextWidth(220);

    addItem(m_automaticLabel, m_automaticValue);
    setBeforePopupCallback([this]() { ensureFamiliesPopulated(); });
}

void SubtitleFontComboBox::selectFontFamily(const QString &family)
{
    const QSignalBlocker blocker(this);
    int index = findData(family);
    if (index < 0 && !family.isEmpty()) {
        addItem(family, family);
        index = count() - 1;
        if (family != m_automaticValue) {
            setItemData(index, family, FontPreviewItemDelegate::FontFamilyRole);
        }
    }
    if (index >= 0) {
        setCurrentIndex(index);
    }
}

void SubtitleFontComboBox::ensureFamiliesPopulated()
{
    if (m_familiesPopulated) {
        return;
    }
    m_familiesPopulated = true;

    QElapsedTimer timer;
    timer.start();

    const QString selectedData = currentData().toString();
    const QStringList families = SubtitleOptionUtils::availableFontFamilies();

    auto *newModel = new QStandardItemModel(this);
    newModel->setColumnCount(1);

    auto *autoItem = new QStandardItem(m_automaticLabel);
    autoItem->setData(m_automaticValue, Qt::UserRole);
    newModel->appendRow(autoItem);

    QSet<QString> seen;
    seen.reserve(families.size() + 2);
    seen.insert(m_automaticValue);

    for (const QString &family : families) {
        if (family.isEmpty() || seen.contains(family)) {
            continue;
        }
        seen.insert(family);
        auto *item = new QStandardItem(family);
        item->setData(family, Qt::UserRole);
        item->setData(family, FontPreviewItemDelegate::FontFamilyRole);
        newModel->appendRow(item);
    }

    if (!selectedData.isEmpty() && !seen.contains(selectedData)) {
        auto *customItem = new QStandardItem(selectedData);
        customItem->setData(selectedData, Qt::UserRole);
        customItem->setData(selectedData, FontPreviewItemDelegate::FontFamilyRole);
        newModel->appendRow(customItem);
    }

    QAbstractItemModel *oldModel = model();
    {
        const QSignalBlocker blocker(this);
        setModel(newModel);
        const int targetIndex = findData(selectedData);
        setCurrentIndex(targetIndex >= 0 ? targetIndex : 0);
    }
    if (oldModel && oldModel != newModel && oldModel->parent() == this) {
        oldModel->deleteLater();
    }

    qDebug().noquote() << "[SubtitleFontComboBox] Lazily populated font families"
                       << "| count=" << families.size()
                       << "| elapsedMs=" << timer.elapsed();
}
