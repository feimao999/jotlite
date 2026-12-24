#pragma once

#include <QString>

class DateFormatter {
public:
    static QString formatDate(qint64 msSinceEpoch, const QString &dateFormat);
    static QString formatDateTime(qint64 msSinceEpoch, const QString &dateFormat, const QString &timeFormat);
    static QString formatNow(const QString &dateFormat, const QString &timeFormat);
};
