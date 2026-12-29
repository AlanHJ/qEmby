#ifndef NETWORKREQUESTERROR_H
#define NETWORKREQUESTERROR_H

#include "../qEmbyCore_global.h"
#include <QByteArray>
#include <QDateTime>
#include <QString>
#include <algorithm>
#include <limits>
#include <stdexcept>



class QEMBYCORE_EXPORT NetworkRequestError : public std::runtime_error
{
public:
    NetworkRequestError(const QString& message, int httpStatus,
                        const QByteArray& responseBody, const QByteArray& retryAfter = {})
        : std::runtime_error(message.toStdString()),
          m_httpStatus(httpStatus),
          m_responseBody(responseBody.left(4096)),
          m_retryAfter(retryAfter.trimmed().left(128))
    {
    }

    int httpStatus() const noexcept { return m_httpStatus; }
    const QByteArray& responseBody() const noexcept { return m_responseBody; }


    int retryAfterSeconds(int fallback) const
    {
        bool valid = false;
        const int seconds = m_retryAfter.toInt(&valid);
        if (valid && seconds >= 0) return seconds;
        QString date = QString::fromLatin1(m_retryAfter);
        if (date.endsWith(QLatin1String(" GMT"))) date.replace(date.size() - 3, 3, QStringLiteral("+0000"));
        const auto until = QDateTime::fromString(date, Qt::RFC2822Date);
        if (!until.isValid()) return fallback;
        const auto delayMs = QDateTime::currentDateTimeUtc().msecsTo(until);
        return int(std::clamp<qint64>((delayMs + 999) / 1000, 0, std::numeric_limits<int>::max()));
    }

private:
    int m_httpStatus;
    QByteArray m_responseBody;
    QByteArray m_retryAfter;
};

#endif 
