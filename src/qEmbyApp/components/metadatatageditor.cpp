#include "metadatatageditor.h"

#include "flowlayout.h"

#include <QEvent>
#include <QFontMetrics>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QStyle>
#include <QToolButton>
#include <QWidget>

namespace {

const QRegularExpression kDelimiterRegex(
    QStringLiteral("[,;\\r\\n\\x{FF0C}\\x{FF1B}]"));

}

MetadataTagEditor::MetadataTagEditor(QWidget* parent)
    : QFrame(parent)
{
    setObjectName(QStringLiteral("MetadataTagEditor"));
    setFrameShape(QFrame::NoFrame);
    setAttribute(Qt::WA_StyledBackground, true);
    setProperty("focused", false);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    setMinimumHeight(38);
    setCursor(Qt::IBeamCursor);

    auto* outerLayout = new QHBoxLayout(this);
    outerLayout->setContentsMargins(9, 6, 7, 6);
    outerLayout->setSpacing(6);

    m_flowContainer = new QWidget(this);
    m_flowContainer->setObjectName(QStringLiteral("MetadataTagFlowContainer"));
    m_flowContainer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Minimum);
    m_flowLayout = new FlowLayout(m_flowContainer, 0, 6, 6);
    outerLayout->addWidget(m_flowContainer, 1);

    m_lineEdit = new QLineEdit(m_flowContainer);
    m_lineEdit->setObjectName(QStringLiteral("MetadataTagInlineEdit"));
    m_lineEdit->setFrame(false);
    m_lineEdit->setFixedHeight(25);
    m_lineEdit->setMinimumWidth(120);
    m_lineEdit->installEventFilter(this);
    m_flowLayout->addWidget(m_lineEdit);

    m_clearButton = new QToolButton(this);
    m_clearButton->setObjectName(QStringLiteral("MetadataTagClearBtn"));
    m_clearButton->setCursor(Qt::PointingHandCursor);
    m_clearButton->setFixedSize(20, 20);
    m_clearButton->setFocusPolicy(Qt::NoFocus);
    m_clearButton->setToolTip(tr("Clear all"));
    outerLayout->addWidget(m_clearButton, 0, Qt::AlignTop);

    connect(m_clearButton, &QToolButton::clicked, this, [this]() {
        const bool hadContent = !m_values.isEmpty() || !m_lineEdit->text().trimmed().isEmpty();
        clear();
        if (hadContent) {
            emit valuesChanged(m_values);
        }
        m_lineEdit->setFocus();
    });

    connect(m_lineEdit, &QLineEdit::textChanged, this, [this](const QString& text) {
        if (m_updatingInlineText) {
            return;
        }

        if (text.contains(kDelimiterRegex)) {
            const bool endsWithDelimiter =
                !text.isEmpty() &&
                text.right(1).contains(kDelimiterRegex);
            QString normalized = text;
            normalized.replace(QChar('\r'), QChar('\n'));
            const QStringList rawParts = normalized.split(kDelimiterRegex, Qt::KeepEmptyParts);

            QStringList tokensToAdd;
            QString trailingText;
            if (endsWithDelimiter || rawParts.size() > 2) {
                tokensToAdd = splitDelimitedTokens(normalized);
            } else if (rawParts.size() == 2) {
                tokensToAdd = splitDelimitedTokens(rawParts.first());
                trailingText = rawParts.last();
            }

            m_updatingInlineText = true;
            m_lineEdit->setText(trailingText);
            m_updatingInlineText = false;

            if (appendTokens(tokensToAdd)) {
                emit valuesChanged(m_values);
            }
        }

        updateInlineEditWidth();
        updateClearButtonState();
    });

    setPlaceholderText(tr("Type and press Enter to add"));
    updateClearButtonState();
    updateInlineEditWidth();
}

void MetadataTagEditor::setValues(const QStringList& values)
{
    QStringList deduplicated;
    for (const QString& value : values) {
        const QString trimmed = value.trimmed();
        if (!trimmed.isEmpty() && !deduplicated.contains(trimmed)) {
            deduplicated.append(trimmed);
        }
    }

    m_updatingInlineText = true;
    m_lineEdit->clear();
    m_updatingInlineText = false;

    m_values = deduplicated;
    rebuildChips();
}

QStringList MetadataTagEditor::values() const
{
    QStringList result = m_values;
    if (m_lineEdit) {
        const QStringList pending = splitDelimitedTokens(m_lineEdit->text());
        for (const QString& token : pending) {
            if (!result.contains(token)) {
                result.append(token);
            }
        }
    }
    return result;
}

void MetadataTagEditor::setPlaceholderText(const QString& text)
{
    m_placeholderText = text;
    if (m_lineEdit) {
        m_lineEdit->setPlaceholderText(m_values.isEmpty() ? m_placeholderText
                                                          : tr("Add more..."));
    }
    updateInlineEditWidth();
}

void MetadataTagEditor::commitPendingText()
{
    if (!m_lineEdit) {
        return;
    }

    const QString raw = m_lineEdit->text();
    if (raw.trimmed().isEmpty()) {
        if (!raw.isEmpty()) {
            m_updatingInlineText = true;
            m_lineEdit->clear();
            m_updatingInlineText = false;
            updateClearButtonState();
        }
        return;
    }

    const QStringList tokens = splitDelimitedTokens(raw);
    m_updatingInlineText = true;
    m_lineEdit->clear();
    m_updatingInlineText = false;

    if (appendTokens(tokens)) {
        emit valuesChanged(m_values);
    } else {
        updateInlineEditWidth();
        updateClearButtonState();
    }
}

void MetadataTagEditor::clear()
{
    m_values.clear();
    m_updatingInlineText = true;
    m_lineEdit->clear();
    m_updatingInlineText = false;
    rebuildChips();
}

QSize MetadataTagEditor::sizeHint() const
{
    const QSize base = QFrame::sizeHint();
    return QSize(qMax(220, base.width()), qMax(36, base.height()));
}

QSize MetadataTagEditor::minimumSizeHint() const
{
    const QSize base = QFrame::minimumSizeHint();
    return QSize(180, qMax(36, base.height()));
}

bool MetadataTagEditor::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == m_lineEdit && event) {
        switch (event->type()) {
        case QEvent::FocusIn:
            setFocusedProperty(true);
            break;
        case QEvent::FocusOut:
            setFocusedProperty(false);
            commitPendingText();
            break;
        case QEvent::KeyPress: {
            auto* keyEvent = static_cast<QKeyEvent*>(event);
            if (keyEvent->key() == Qt::Key_Return ||
                keyEvent->key() == Qt::Key_Enter) {
                commitPendingText();
                return true;
            }
            if (keyEvent->key() == Qt::Key_Backspace &&
                m_lineEdit->text().isEmpty() &&
                !m_values.isEmpty()) {
                m_values.removeLast();
                rebuildChips();
                emit valuesChanged(m_values);
                return true;
            }
            break;
        }
        default:
            break;
        }
    }

    return QFrame::eventFilter(watched, event);
}

void MetadataTagEditor::mousePressEvent(QMouseEvent* event)
{
    QFrame::mousePressEvent(event);
    if (m_lineEdit) {
        m_lineEdit->setFocus();
    }
}

void MetadataTagEditor::resizeEvent(QResizeEvent* event)
{
    QFrame::resizeEvent(event);
    updateInlineEditWidth();
}

QStringList MetadataTagEditor::splitDelimitedTokens(QString text)
{
    text.replace(QChar('\r'), QChar('\n'));
    const QStringList parts = text.split(kDelimiterRegex, Qt::SkipEmptyParts);
    QStringList deduplicated;
    for (const QString& part : parts) {
        const QString trimmed = part.trimmed();
        if (!trimmed.isEmpty() && !deduplicated.contains(trimmed)) {
            deduplicated.append(trimmed);
        }
    }
    return deduplicated;
}

bool MetadataTagEditor::appendTokens(const QStringList& tokens)
{
    bool changed = false;
    for (const QString& token : tokens) {
        const QString trimmed = token.trimmed();
        if (!trimmed.isEmpty() && !m_values.contains(trimmed)) {
            m_values.append(trimmed);
            changed = true;
        }
    }

    if (changed) {
        rebuildChips();
    }
    return changed;
}

void MetadataTagEditor::rebuildChips()
{
    if (!m_flowLayout || !m_lineEdit) {
        return;
    }

    m_flowLayout->removeWidget(m_lineEdit);
    while (QLayoutItem* item = m_flowLayout->takeAt(0)) {
        if (QWidget* widget = item->widget()) {
            widget->hide();
            widget->deleteLater();
        }
        delete item;
    }

    for (const QString& value : m_values) {
        m_flowLayout->addWidget(createChipWidget(value));
    }
    m_flowLayout->addWidget(m_lineEdit);

    m_lineEdit->setPlaceholderText(m_values.isEmpty() ? m_placeholderText
                                                      : tr("Add more..."));
    updateInlineEditWidth();
    updateClearButtonState();

    m_flowLayout->invalidate();
    m_flowContainer->updateGeometry();
    updateGeometry();
}

void MetadataTagEditor::updateClearButtonState()
{
    if (!m_clearButton) {
        return;
    }

    const bool hasContent =
        !m_values.isEmpty() ||
        (m_lineEdit && !m_lineEdit->text().isEmpty());
    m_clearButton->setVisible(hasContent);
}

void MetadataTagEditor::updateInlineEditWidth()
{
    if (!m_lineEdit) {
        return;
    }

    const int containerWidth =
        m_flowContainer && m_flowContainer->width() > 0
            ? m_flowContainer->width()
            : qMax(200, width() - 40);
    const QFontMetrics fm(m_lineEdit->font());
    const QString measuredText =
        m_lineEdit->text().isEmpty() ? m_lineEdit->placeholderText()
                                     : m_lineEdit->text();
    const int textWidth = fm.horizontalAdvance(measuredText) + 22;
    const int minWidth = m_values.isEmpty() ? qMin(containerWidth, qMax(180, textWidth))
                                            : qMax(104, textWidth);
    const int targetWidth = qBound(96, minWidth, qMax(120, containerWidth));

    if (m_lineEdit->width() != targetWidth ||
        m_lineEdit->minimumWidth() != targetWidth) {
        m_lineEdit->setFixedWidth(targetWidth);
        if (m_flowLayout) {
            m_flowLayout->invalidate();
        }
        if (m_flowContainer) {
            m_flowContainer->updateGeometry();
        }
        updateGeometry();
    }
}

void MetadataTagEditor::setFocusedProperty(bool focused)
{
    if (property("focused").toBool() == focused) {
        return;
    }

    setProperty("focused", focused);
    style()->unpolish(this);
    style()->polish(this);
    update();
}

QWidget* MetadataTagEditor::createChipWidget(const QString& value)
{
    auto* chip = new QFrame(m_flowContainer);
    chip->setObjectName(QStringLiteral("MetadataTagChip"));
    chip->setAttribute(Qt::WA_StyledBackground, true);
    chip->setFixedHeight(25);
    chip->setToolTip(value);
    chip->setCursor(Qt::ArrowCursor);

    auto* chipLayout = new QHBoxLayout(chip);
    chipLayout->setContentsMargins(8, 0, 4, 0);
    chipLayout->setSpacing(4);

    auto* textLabel = new QLabel(chip);
    textLabel->setObjectName(QStringLiteral("MetadataTagChipText"));
    textLabel->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Preferred);
    const QFontMetrics chipFm(textLabel->font());
    textLabel->setText(chipFm.elidedText(value, Qt::ElideRight, 230));
    chipLayout->addWidget(textLabel);

    auto* removeButton = new QToolButton(chip);
    removeButton->setObjectName(QStringLiteral("MetadataTagChipClose"));
    removeButton->setCursor(Qt::PointingHandCursor);
    removeButton->setFixedSize(16, 16);
    removeButton->setFocusPolicy(Qt::NoFocus);
    removeButton->setToolTip(tr("Remove \"%1\"").arg(value));
    chipLayout->addWidget(removeButton);

    connect(removeButton, &QToolButton::clicked, this, [this, value]() {
        if (m_values.removeAll(value) > 0) {
            rebuildChips();
            emit valuesChanged(m_values);
            if (m_lineEdit) {
                m_lineEdit->setFocus();
            }
        }
    });

    return chip;
}
