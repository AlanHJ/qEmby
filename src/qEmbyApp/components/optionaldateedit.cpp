#include "optionaldateedit.h"

#include <QCalendarWidget>
#include <QFocusEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QIcon>
#include <QLabel>
#include <QPushButton>
#include <QScreen>
#include <QSpinBox>
#include <QStyle>
#include <QTextCharFormat>
#include <QTime>
#include <QToolButton>
#include <QVBoxLayout>

namespace {

class ZeroPaddedTimeSpinBox : public QSpinBox
{
public:
    explicit ZeroPaddedTimeSpinBox(int maximum, QWidget* parent = nullptr)
        : QSpinBox(parent)
    {
        setObjectName(QStringLiteral("OptionalDateTimeSpin"));
        setRange(0, maximum);
        setWrapping(true);
        setAlignment(Qt::AlignCenter);
        setButtonSymbols(QAbstractSpinBox::NoButtons);
        setFixedSize(40, 28);
    }

protected:
    QString textFromValue(int val) const override
    {
        return QStringLiteral("%1").arg(val, 2, 10, QChar('0'));
    }
};

}

OptionalDateEdit::OptionalDateEdit(Mode mode, QWidget* parent)
    : TrailingWidgetLineEdit(parent), m_mode(mode)
{
    setObjectName(QStringLiteral("OptionalDateEdit"));
    setClearButtonEnabled(false);
    setProperty("invalid", false);
    setPlaceholderText(m_mode == Mode::Date
                           ? tr("yyyy-MM-dd")
                           : tr("yyyy-MM-dd HH:mm:ss"));

    auto* trailingContainer = new QWidget(this);
    trailingContainer->setObjectName(QStringLiteral("OptionalDateTrailingBox"));
    auto* trailingLayout = new QHBoxLayout(trailingContainer);
    trailingLayout->setContentsMargins(0, 0, 0, 0);
    trailingLayout->setSpacing(2);

    m_clearButton = new QToolButton(trailingContainer);
    m_clearButton->setObjectName(QStringLiteral("OptionalDateClearBtn"));
    m_clearButton->setCursor(Qt::PointingHandCursor);
    m_clearButton->setFixedSize(20, 20);
    m_clearButton->setFocusPolicy(Qt::NoFocus);
    m_clearButton->setToolTip(tr("Clear"));
    trailingLayout->addWidget(m_clearButton);

    m_pickerButton = new QToolButton(trailingContainer);
    m_pickerButton->setObjectName(QStringLiteral("OptionalDatePickerBtn"));
    m_pickerButton->setCursor(Qt::PointingHandCursor);
    m_pickerButton->setFixedSize(22, 22);
    m_pickerButton->setFocusPolicy(Qt::NoFocus);
    m_pickerButton->setToolTip(
        m_mode == Mode::Date ? tr("Choose date") : tr("Choose date and time"));
    trailingLayout->addWidget(m_pickerButton);

    setTrailingWidget(trailingContainer);

    connect(m_clearButton, &QToolButton::clicked, this, [this]() {
        clear();
        setFocus();
    });
    connect(m_pickerButton, &QToolButton::clicked, this,
            &OptionalDateEdit::openCalendarPopup);
    connect(this, &QLineEdit::textChanged, this, [this]() {
        updateActionButtons();
        updateValidityProperty();
    });

    updateActionButtons();
}

bool OptionalDateEdit::isValidOrEmpty() const
{
    const QString trimmed = text().trimmed();
    if (trimmed.isEmpty()) {
        return true;
    }

    if (m_mode == Mode::Date) {
        return parseFlexibleDate(trimmed).isValid();
    }
    return parseFlexibleDateTime(trimmed).isValid();
}

QDate OptionalDateEdit::parsedDate() const
{
    return parseFlexibleDate(text());
}

QDateTime OptionalDateEdit::parsedDateTime() const
{
    return parseFlexibleDateTime(text());
}

void OptionalDateEdit::setDateText(const QString& value)
{
    setText(value.trimmed());
    updateActionButtons();
    updateValidityProperty();
}

QString OptionalDateEdit::dateText() const
{
    return text().trimmed();
}

void OptionalDateEdit::focusOutEvent(QFocusEvent* event)
{
    TrailingWidgetLineEdit::focusOutEvent(event);
    normalizeCurrentText();
}

QDate OptionalDateEdit::parseFlexibleDate(QString value)
{
    value = value.trimmed();
    if (value.isEmpty()) {
        return {};
    }

    const int timeSep = value.indexOf(QChar('T'));
    if (timeSep > 0) {
        value = value.left(timeSep);
    }

    static const QStringList formats = {
        QStringLiteral("yyyy-MM-dd"),
        QStringLiteral("yyyy/MM/dd"),
        QStringLiteral("yyyy.MM.dd"),
        QStringLiteral("yyyy-M-d"),
        QStringLiteral("yyyy/M/d")
    };
    for (const QString& fmt : formats) {
        const QDate parsed = QDate::fromString(value, fmt);
        if (parsed.isValid()) {
            return parsed;
        }
    }

    return {};
}

QDateTime OptionalDateEdit::parseFlexibleDateTime(QString value)
{
    value = value.trimmed();
    if (value.isEmpty()) {
        return {};
    }

    static const QStringList formats = {
        QStringLiteral("yyyy-MM-dd HH:mm:ss"),
        QStringLiteral("yyyy-MM-dd HH:mm"),
        QStringLiteral("yyyy/MM/dd HH:mm:ss"),
        QStringLiteral("yyyy/MM/dd HH:mm"),
        QStringLiteral("yyyy-MM-ddTHH:mm:ss"),
        QStringLiteral("yyyy-MM-ddTHH:mm")
    };
    for (const QString& fmt : formats) {
        const QDateTime parsed = QDateTime::fromString(value, fmt);
        if (parsed.isValid()) {
            return parsed;
        }
    }

    QDateTime iso = QDateTime::fromString(value, Qt::ISODateWithMs);
    if (!iso.isValid()) {
        iso = QDateTime::fromString(value, Qt::ISODate);
    }
    if (iso.isValid()) {
        return iso;
    }

    const QDate dateOnly = parseFlexibleDate(value);
    if (dateOnly.isValid()) {
        return QDateTime(dateOnly, QTime(0, 0, 0));
    }

    return {};
}

void OptionalDateEdit::updateActionButtons()
{
    if (m_clearButton) {
        m_clearButton->setVisible(!text().isEmpty() && !isReadOnly());
    }
    if (m_pickerButton) {
        m_pickerButton->setVisible(!isReadOnly());
    }
}

void OptionalDateEdit::updateValidityProperty()
{
    const bool isInvalid = !isValidOrEmpty();
    if (property("invalid").toBool() == isInvalid) {
        return;
    }

    setProperty("invalid", isInvalid);
    style()->unpolish(this);
    style()->polish(this);
    update();
}

void OptionalDateEdit::normalizeCurrentText()
{
    const QString trimmed = text().trimmed();
    if (trimmed.isEmpty()) {
        if (!text().isEmpty()) {
            clear();
        }
        return;
    }

    if (m_mode == Mode::Date) {
        const QDate parsed = parseFlexibleDate(trimmed);
        if (parsed.isValid()) {
            const QString formatted = parsed.toString(QStringLiteral("yyyy-MM-dd"));
            if (text() != formatted) {
                setText(formatted);
            }
        }
    } else {
        const QDateTime parsed = parseFlexibleDateTime(trimmed);
        if (parsed.isValid()) {
            const QString formatted =
                parsed.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss"));
            if (text() != formatted) {
                setText(formatted);
            }
        }
    }
    updateValidityProperty();
}

void OptionalDateEdit::openCalendarPopup()
{
    if (m_popup && m_popup->isVisible()) {
        closeCalendarPopup();
        return;
    }

    closeCalendarPopup();

    auto* popup = new QFrame(this, Qt::Popup | Qt::FramelessWindowHint);
    popup->setObjectName(QStringLiteral("OptionalDatePopup"));
    popup->setAttribute(Qt::WA_DeleteOnClose);
    popup->setAttribute(Qt::WA_StyledBackground, true);
    popup->setFrameShape(QFrame::NoFrame);
    m_popup = popup;

    auto* layout = new QVBoxLayout(popup);
    layout->setContentsMargins(10, 10, 10, 10);
    layout->setSpacing(8);

    auto* calendar = new QCalendarWidget(popup);
    calendar->setObjectName(QStringLiteral("OptionalDateCalendar"));
    calendar->setVerticalHeaderFormat(QCalendarWidget::NoVerticalHeader);
    calendar->setHorizontalHeaderFormat(QCalendarWidget::ShortDayNames);
    calendar->setGridVisible(false);
    calendar->setNavigationBarVisible(true);
    calendar->setMinimumSize(276, 220);

    const QTextCharFormat defaultWeekdayFormat;
    calendar->setWeekdayTextFormat(Qt::Saturday, defaultWeekdayFormat);
    calendar->setWeekdayTextFormat(Qt::Sunday, defaultWeekdayFormat);

    if (auto* prevBtn = calendar->findChild<QToolButton*>(
            QStringLiteral("qt_calendar_prevmonth"))) {
        prevBtn->setIcon(QIcon());
        prevBtn->setText(QStringLiteral("\u2039"));
    }
    if (auto* nextBtn = calendar->findChild<QToolButton*>(
            QStringLiteral("qt_calendar_nextmonth"))) {
        nextBtn->setIcon(QIcon());
        nextBtn->setText(QStringLiteral("\u203A"));
    }

    const QDateTime initialDateTime =
        m_mode == Mode::DateTime && parsedDateTime().isValid()
            ? parsedDateTime()
            : QDateTime::currentDateTime();
    const QDate initialDate =
        m_mode == Mode::Date && parsedDate().isValid()
            ? parsedDate()
            : initialDateTime.date();
    calendar->setSelectedDate(initialDate);
    layout->addWidget(calendar);

    ZeroPaddedTimeSpinBox* hourSpin = nullptr;
    ZeroPaddedTimeSpinBox* minuteSpin = nullptr;
    ZeroPaddedTimeSpinBox* secondSpin = nullptr;

    if (m_mode == Mode::DateTime) {
        auto* timeRow = new QHBoxLayout();
        timeRow->setContentsMargins(2, 2, 2, 0);
        timeRow->setSpacing(6);

        auto* timeLabel = new QLabel(tr("Time"), popup);
        timeLabel->setObjectName(QStringLiteral("OptionalDatePopupLabel"));
        timeRow->addWidget(timeLabel);
        timeRow->addStretch(1);

        hourSpin = new ZeroPaddedTimeSpinBox(23, popup);
        minuteSpin = new ZeroPaddedTimeSpinBox(59, popup);
        secondSpin = new ZeroPaddedTimeSpinBox(59, popup);

        const QTime initialTime = initialDateTime.time();
        hourSpin->setValue(initialTime.hour());
        minuteSpin->setValue(initialTime.minute());
        secondSpin->setValue(initialTime.second());

        auto* sep1 = new QLabel(QStringLiteral(":"), popup);
        sep1->setObjectName(QStringLiteral("OptionalDateTimeSep"));
        auto* sep2 = new QLabel(QStringLiteral(":"), popup);
        sep2->setObjectName(QStringLiteral("OptionalDateTimeSep"));

        timeRow->addWidget(hourSpin);
        timeRow->addWidget(sep1);
        timeRow->addWidget(minuteSpin);
        timeRow->addWidget(sep2);
        timeRow->addWidget(secondSpin);
        layout->addLayout(timeRow);
    }

    auto* footerLayout = new QHBoxLayout();
    footerLayout->setContentsMargins(0, 2, 0, 0);
    footerLayout->setSpacing(6);

    auto* nowButton = new QPushButton(
        m_mode == Mode::Date ? tr("Today") : tr("Now"), popup);
    nowButton->setObjectName(QStringLiteral("OptionalDatePopupActionBtn"));
    nowButton->setCursor(Qt::PointingHandCursor);
    footerLayout->addWidget(nowButton);

    auto* clearButton = new QPushButton(tr("Clear"), popup);
    clearButton->setObjectName(QStringLiteral("OptionalDatePopupActionBtn"));
    clearButton->setCursor(Qt::PointingHandCursor);
    footerLayout->addWidget(clearButton);

    footerLayout->addStretch(1);

    if (m_mode == Mode::DateTime) {
        auto* applyButton = new QPushButton(tr("Apply"), popup);
        applyButton->setObjectName(QStringLiteral("OptionalDatePopupPrimaryBtn"));
        applyButton->setCursor(Qt::PointingHandCursor);
        footerLayout->addWidget(applyButton);

        connect(applyButton, &QPushButton::clicked, popup,
                [this, calendar, hourSpin, minuteSpin, secondSpin]() {
            const QDateTime selected(
                calendar->selectedDate(),
                QTime(hourSpin->value(), minuteSpin->value(), secondSpin->value()));
            setDateText(selected.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
            closeCalendarPopup();
        });
    }

    layout->addLayout(footerLayout);

    if (m_mode == Mode::Date) {
        connect(calendar, &QCalendarWidget::clicked, popup,
                [this](const QDate& date) {
            if (date.isValid()) {
                setDateText(date.toString(QStringLiteral("yyyy-MM-dd")));
            }
            closeCalendarPopup();
        });
    }

    connect(nowButton, &QPushButton::clicked, popup,
            [this, calendar, hourSpin, minuteSpin, secondSpin]() {
        const QDateTime current = QDateTime::currentDateTime();
        if (m_mode == Mode::Date) {
            setDateText(current.date().toString(QStringLiteral("yyyy-MM-dd")));
            closeCalendarPopup();
            return;
        }
        calendar->setSelectedDate(current.date());
        if (hourSpin && minuteSpin && secondSpin) {
            hourSpin->setValue(current.time().hour());
            minuteSpin->setValue(current.time().minute());
            secondSpin->setValue(current.time().second());
        }
        setDateText(current.toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")));
        closeCalendarPopup();
    });

    connect(clearButton, &QPushButton::clicked, popup, [this]() {
        clear();
        closeCalendarPopup();
    });

    popup->ensurePolished();
    popup->adjustSize();

    const QSize popupSize = popup->sizeHint();
    QPoint targetPos = mapToGlobal(QPoint(width() - popupSize.width(), height() + 4));
    if (const QScreen* currentScreen = screen()) {
        const QRect avail = currentScreen->availableGeometry();
        if (targetPos.y() + popupSize.height() > avail.bottom()) {
            targetPos.setY(mapToGlobal(QPoint(0, 0)).y() - popupSize.height() - 4);
        }
        targetPos.setX(qBound(avail.left() + 6, targetPos.x(),
                              avail.right() - popupSize.width() - 6));
        targetPos.setY(qBound(avail.top() + 6, targetPos.y(),
                              avail.bottom() - popupSize.height() - 6));
    }

    popup->move(targetPos);
    popup->show();
}

void OptionalDateEdit::closeCalendarPopup()
{
    if (m_popup) {
        m_popup->close();
        m_popup.clear();
    }
}
