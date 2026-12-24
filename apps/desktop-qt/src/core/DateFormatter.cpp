#include "DateFormatter.h"

#include <QDateTime>

static QString qtDatePattern(const QString &fmt) {
    if (fmt == QStringLiteral("DD/MM/YYYY")) return QStringLiteral("dd/MM/yyyy");
    if (fmt == QStringLiteral("MM/DD/YYYY")) return QStringLiteral("MM/dd/yyyy");
    if (fmt == QStringLiteral("DD.MM.YYYY")) return QStringLiteral("dd.MM.yyyy");
    if (fmt == QStringLiteral("YYYY-MM-DD")) return QStringLiteral("yyyy-MM-dd");
    return QStringLiteral("yyyy/MM/dd");
}

static QString qtTimePattern(const QString &fmt) {
    if (fmt == QStringLiteral("hh:mm A") || fmt == QStringLiteral("12h")) {
        return QStringLiteral("hh:mm AP");
    }
    return QStringLiteral("HH:mm");
}

QString DateFormatter::formatDate(qint64 msSinceEpoch, const QString &dateFormat) {
    if (msSinceEpoch <= 0) return {};
    return QDateTime::fromMSecsSinceEpoch(msSinceEpoch).toString(qtDatePattern(dateFormat));
}

QString DateFormatter::formatDateTime(
    qint64 msSinceEpoch,
    const QString &dateFormat,
    const QString &timeFormat
) {
    if (msSinceEpoch <= 0) return {};
    const QString pat = qtDatePattern(dateFormat) + QLatin1Char(' ') + qtTimePattern(timeFormat);
    return QDateTime::fromMSecsSinceEpoch(msSinceEpoch).toString(pat);
}

QString DateFormatter::formatNow(const QString &dateFormat, const QString &timeFormat) {
    return formatDateTime(QDateTime::currentMSecsSinceEpoch(), dateFormat, timeFormat);
}
