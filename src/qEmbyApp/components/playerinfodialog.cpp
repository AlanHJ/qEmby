#include "playerinfodialog.h"

#include "../utils/layoututils.h"

#include <QClipboard>
#include <QDebug>
#include <QFrame>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QStringList>
#include <QStyle>
#include <QTimer>
#include <QVBoxLayout>
#include <utility>

namespace
{
constexpr int kCopyFeedbackDurationMs = 1800;
constexpr int kFieldLabelMinWidth = 108;
}

PlayerInfoDialog::PlayerInfoDialog(const QString &title,
                                   QWidget *parent,
                                   const QSize &preferredSize)
    : PlayerOverlayDialog(parent, true)
{
    setSurfaceObjectName(QStringLiteral("playerInfoDialog"));
    setSurfacePreferredSize(preferredSize);
    setTitle(title);

    m_scrollArea = surfaceWidget()->findChild<QScrollArea *>(QStringLiteral("playerDialogScroll"));
    if (m_scrollArea)
    {
        m_scrollArea->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    }

    m_copyButton = new QPushButton(tr("Copy"), surfaceWidget());
    m_copyButton->setObjectName(QStringLiteral("playerInfoCopyButton"));
    m_copyButton->setIcon(QIcon(QStringLiteral(":/svg/dark/context-copy.svg")));
    m_copyButton->setIconSize(QSize(13, 13));
    m_copyButton->setCursor(Qt::PointingHandCursor);
    m_copyButton->setFocusPolicy(Qt::StrongFocus);
    setCopyToolTip(tr("Copy all information"));
    m_copyButton->setEnabled(false);
    connect(m_copyButton, &QPushButton::clicked, this, &PlayerInfoDialog::copyAllToClipboard);
    addTitleBarWidget(m_copyButton);

    m_copyFeedbackTimer = new QTimer(this);
    m_copyFeedbackTimer->setSingleShot(true);
    connect(m_copyFeedbackTimer, &QTimer::timeout, this, &PlayerInfoDialog::resetCopyFeedback);

    auto *body = contentLayout();
    body->setContentsMargins(18, 12, 14, 16);
    body->setSpacing(12);

    QWidget *bodyParent = body->parentWidget();
    m_emptyLabel = new QLabel(tr("No information available"), bodyParent);
    m_emptyLabel->setObjectName(QStringLiteral("playerInfoEmptyLabel"));
    m_emptyLabel->setAlignment(Qt::AlignCenter);
    m_emptyLabel->setWordWrap(true);
    body->addWidget(m_emptyLabel);

    m_sectionsContainer = new QWidget(bodyParent);
    m_sectionsContainer->setObjectName(QStringLiteral("playerInfoSectionsContainer"));
    m_sectionsLayout = new QVBoxLayout(m_sectionsContainer);
    m_sectionsLayout->setContentsMargins(0, 0, 0, 0);
    m_sectionsLayout->setSpacing(14);
    m_sectionsContainer->hide();
    body->addWidget(m_sectionsContainer);
    body->addStretch(1);
}

void PlayerInfoDialog::setEmptyMessage(const QString &message)
{
    if (m_emptyLabel)
    {
        m_emptyLabel->setText(message);
    }
}

void PlayerInfoDialog::setCopyToolTip(const QString &toolTip)
{
    if (m_copyButton)
    {
        m_copyButton->setToolTip(toolTip);
        m_copyButton->setAccessibleName(toolTip);
    }
}

void PlayerInfoDialog::setSections(const QList<Section> &sections)
{
    QList<Section> nonEmptySections;
    nonEmptySections.reserve(sections.size());
    for (const Section &section : sections)
    {
        if (!section.fields.isEmpty())
        {
            nonEmptySections.append(section);
        }
    }

    m_sections = nonEmptySections;

    const bool hasContent = !m_sections.isEmpty();
    m_copyButton->setEnabled(hasContent);
    m_emptyLabel->setVisible(!hasContent);
    m_sectionsContainer->setVisible(hasContent);

    if (!hasContent)
    {
        clearSectionWidgets();
        return;
    }

    if (matchesStructure(m_sections))
    {
        updateSectionValues(m_sections);
        return;
    }

    rebuildSections(m_sections);
}

QString PlayerInfoDialog::formatPlainText() const
{
    QStringList blocks;
    blocks.reserve(m_sections.size());
    for (const Section &section : m_sections)
    {
        if (section.fields.isEmpty())
        {
            continue;
        }

        QStringList lines;
        if (!section.title.trimmed().isEmpty())
        {
            lines << QStringLiteral("[%1]").arg(section.title.trimmed());
        }
        for (const Field &field : section.fields)
        {
            lines << QStringLiteral("%1: %2").arg(field.label, field.value);
        }
        blocks << lines.join(QLatin1Char('\n'));
    }
    return blocks.join(QStringLiteral("\n\n"));
}

void PlayerInfoDialog::copyAllToClipboard()
{
    const QString text = formatPlainText();
    if (text.isEmpty())
    {
        return;
    }

    if (QClipboard *clipboard = QGuiApplication::clipboard())
    {
        clipboard->setText(text);
    }

    m_copyButton->setProperty("copied", true);
    m_copyButton->setIcon(QIcon(QStringLiteral(":/svg/dark/check.svg")));
    m_copyButton->setText(tr("Copied"));
    m_copyButton->style()->unpolish(m_copyButton);
    m_copyButton->style()->polish(m_copyButton);
    m_copyFeedbackTimer->start(kCopyFeedbackDurationMs);

    qDebug().noquote() << "[PlayerInfoDialog] Copied information to clipboard"
                       << "| sections=" << m_sections.size()
                       << "| chars=" << text.size();
}

void PlayerInfoDialog::resetCopyFeedback()
{
    m_copyButton->setProperty("copied", false);
    m_copyButton->setIcon(QIcon(QStringLiteral(":/svg/dark/context-copy.svg")));
    m_copyButton->setText(tr("Copy"));
    m_copyButton->style()->unpolish(m_copyButton);
    m_copyButton->style()->polish(m_copyButton);
}

bool PlayerInfoDialog::matchesStructure(const QList<Section> &sections) const
{
    if (m_renderedSections.size() != sections.size())
    {
        return false;
    }

    for (int i = 0; i < sections.size(); ++i)
    {
        const Section &section = sections.at(i);
        const RenderedSection &rendered = m_renderedSections.at(i);
        if (rendered.title != section.title ||
            rendered.fieldLabels.size() != section.fields.size())
        {
            return false;
        }
        for (int j = 0; j < section.fields.size(); ++j)
        {
            if (rendered.fieldLabels.at(j) != section.fields.at(j).label)
            {
                return false;
            }
        }
    }
    return true;
}

void PlayerInfoDialog::clearSectionWidgets()
{
    m_renderedSections.clear();
    if (!m_sectionsLayout)
    {
        return;
    }

    for (int i = 0; i < m_sectionsLayout->count(); ++i)
    {
        if (QWidget *widget = m_sectionsLayout->itemAt(i)->widget())
        {
            widget->hide();
        }
    }
    LayoutUtils::clearLayout(m_sectionsLayout);
}

void PlayerInfoDialog::rebuildSections(const QList<Section> &sections)
{
    const int previousScroll =
        (m_scrollArea && m_scrollArea->verticalScrollBar())
            ? m_scrollArea->verticalScrollBar()->value()
            : 0;

    clearSectionWidgets();
    m_renderedSections.reserve(sections.size());

    for (const Section &section : sections)
    {
        auto *sectionWidget = new QWidget(m_sectionsContainer);
        auto *sectionLayout = new QVBoxLayout(sectionWidget);
        sectionLayout->setContentsMargins(0, 0, 0, 0);
        sectionLayout->setSpacing(8);

        if (!section.title.trimmed().isEmpty())
        {
            auto *headerRow = new QHBoxLayout();
            headerRow->setContentsMargins(2, 0, 2, 0);
            headerRow->setSpacing(10);

            auto *heading = new QLabel(section.title, sectionWidget);
            heading->setObjectName(QStringLiteral("playerInfoSectionHeading"));
            heading->setTextFormat(Qt::PlainText);

            auto *rule = new QFrame(sectionWidget);
            rule->setObjectName(QStringLiteral("playerInfoSectionRule"));
            rule->setFixedHeight(1);

            headerRow->addWidget(heading);
            headerRow->addWidget(rule, 1);
            sectionLayout->addLayout(headerRow);
        }

        auto *card = new QFrame(sectionWidget);
        card->setObjectName(QStringLiteral("playerInfoSectionCard"));
        auto *grid = new QGridLayout(card);
        grid->setContentsMargins(14, 10, 14, 10);
        grid->setHorizontalSpacing(14);
        grid->setVerticalSpacing(6);
        grid->setColumnStretch(1, 1);

        RenderedSection rendered;
        rendered.title = section.title;
        rendered.fieldLabels.reserve(section.fields.size());
        rendered.valueLabels.reserve(section.fields.size());

        int gridRow = 0;
        for (int i = 0; i < section.fields.size(); ++i)
        {
            const Field &field = section.fields.at(i);
            if (i > 0)
            {
                auto *divider = new QFrame(card);
                divider->setObjectName(QStringLiteral("playerInfoRowDivider"));
                divider->setFixedHeight(1);
                grid->addWidget(divider, gridRow++, 0, 1, 2);
            }

            auto *keyLabel = new QLabel(field.label, card);
            keyLabel->setObjectName(QStringLiteral("playerInfoFieldLabel"));
            keyLabel->setTextFormat(Qt::PlainText);
            keyLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
            keyLabel->setMinimumWidth(kFieldLabelMinWidth);

            auto *valueLabel = new QLabel(field.value, card);
            valueLabel->setObjectName(QStringLiteral("playerInfoFieldValue"));
            valueLabel->setTextFormat(Qt::PlainText);
            valueLabel->setAlignment(Qt::AlignLeft | Qt::AlignTop);
            valueLabel->setWordWrap(true);
            valueLabel->setTextInteractionFlags(Qt::TextSelectableByMouse);
            valueLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
            valueLabel->setAccessibleName(field.label);

            grid->addWidget(keyLabel, gridRow, 0);
            grid->addWidget(valueLabel, gridRow, 1);
            ++gridRow;

            rendered.fieldLabels.append(field.label);
            rendered.valueLabels.append(valueLabel);
        }

        sectionLayout->addWidget(card);
        m_sectionsLayout->addWidget(sectionWidget);
        m_renderedSections.append(std::move(rendered));
    }

    if (m_scrollArea && m_scrollArea->verticalScrollBar())
    {
        m_sectionsLayout->activate();
        m_scrollArea->verticalScrollBar()->setValue(previousScroll);
    }
}

void PlayerInfoDialog::updateSectionValues(const QList<Section> &sections)
{
    for (int i = 0; i < sections.size(); ++i)
    {
        const Section &section = sections.at(i);
        const RenderedSection &rendered = m_renderedSections.at(i);
        for (int j = 0; j < section.fields.size(); ++j)
        {
            QLabel *valueLabel = rendered.valueLabels.at(j);
            const QString &nextValue = section.fields.at(j).value;
            if (valueLabel && valueLabel->text() != nextValue)
            {
                valueLabel->setText(nextValue);
            }
        }
    }
}
