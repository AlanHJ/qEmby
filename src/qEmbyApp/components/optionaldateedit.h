#ifndef OPTIONALDATEEDIT_H
#define OPTIONALDATEEDIT_H

#include "trailingwidgetlineedit.h"

#include <QDate>
#include <QDateTime>
#include <QPointer>

class QFocusEvent;
class QFrame;
class QToolButton;


class OptionalDateEdit : public TrailingWidgetLineEdit
{
    Q_OBJECT
public:
    enum class Mode {
        Date,
        DateTime
    };

    explicit OptionalDateEdit(Mode mode = Mode::Date,
                              QWidget* parent = nullptr);

    Mode mode() const { return m_mode; }
    bool isValidOrEmpty() const;
    QDate parsedDate() const;
    QDateTime parsedDateTime() const;

    void setDateText(const QString& text);
    QString dateText() const;

protected:
    void focusOutEvent(QFocusEvent* event) override;

private:
    static QDate parseFlexibleDate(QString value);
    static QDateTime parseFlexibleDateTime(QString value);

    void updateActionButtons();
    void updateValidityProperty();
    void normalizeCurrentText();
    void openCalendarPopup();
    void closeCalendarPopup();

    Mode m_mode = Mode::Date;
    QToolButton* m_clearButton = nullptr;
    QToolButton* m_pickerButton = nullptr;
    QPointer<QFrame> m_popup;
};

#endif
