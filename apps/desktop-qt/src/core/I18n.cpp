#include "I18n.h"

I18n &I18n::instance() {
    static I18n inst;
    return inst;
}

void I18n::setLocale(const QString &locale) {
    if (locale.startsWith(QStringLiteral("en"), Qt::CaseInsensitive)) {
        m_locale = QStringLiteral("en-US");
    } else {
        m_locale = QStringLiteral("zh-CN");
    }
}

QString I18n::tr(const QString &zh, const QString &en) {
    return instance().isEnglish() ? en : zh;
}
