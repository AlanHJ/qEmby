#pragma once

#include "playeroverlaydialog.h"

#include <QList>
#include <QSize>
#include <QString>

class QLabel;
class QPushButton;
class QScrollArea;
class QTimer;
class QVBoxLayout;
class QWidget;

class PlayerInfoDialog : public PlayerOverlayDialog
{
    Q_OBJECT
public:
    struct Field
    {
        QString label;
        QString value;
    };

    struct Section
    {
        QString title;
        QList<Field> fields;
    };

    explicit PlayerInfoDialog(const QString &title,
                              QWidget *parent = nullptr,
                              const QSize &preferredSize = QSize(560, -1));

    void setEmptyMessage(const QString &message);
    void setCopyToolTip(const QString &toolTip);
    void setSections(const QList<Section> &sections);
    QString formatPlainText() const;

private:
    struct RenderedSection
    {
        QString title;
        QList<QString> fieldLabels;
        QList<QLabel *> valueLabels;
    };

    void copyAllToClipboard();
    void resetCopyFeedback();
    bool matchesStructure(const QList<Section> &sections) const;
    void clearSectionWidgets();
    void rebuildSections(const QList<Section> &sections);
    void updateSectionValues(const QList<Section> &sections);

    QScrollArea *m_scrollArea = nullptr;
    QPushButton *m_copyButton = nullptr;
    QTimer *m_copyFeedbackTimer = nullptr;
    QLabel *m_emptyLabel = nullptr;
    QWidget *m_sectionsContainer = nullptr;
    QVBoxLayout *m_sectionsLayout = nullptr;
    QList<Section> m_sections;
    QList<RenderedSection> m_renderedSections;
};
