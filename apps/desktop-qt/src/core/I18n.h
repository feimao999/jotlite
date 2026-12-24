#pragma once

#include <QHash>
#include <QString>

class I18n {
public:
    static I18n &instance();

    void setLocale(const QString &locale);
    QString locale() const { return m_locale; }
    bool isEnglish() const { return m_locale.startsWith(QStringLiteral("en")); }

    // Inline bilingual helper: returns Chinese by default or English when locale is en-US.
    static QString tr(const QString &zh, const QString &en);

private:
    I18n() = default;
    QString m_locale = QStringLiteral("zh-CN");
};

inline QString L(const char *zh, const char *en) {
    return I18n::tr(QString::fromUtf8(zh), QString::fromUtf8(en));
}
