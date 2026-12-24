#pragma once

#include <QColor>
#include <QIcon>
#include <QString>

class IconProvider {
public:
    static QIcon icon(const QString &name, const QColor &color, int sizePx = 15);
    static QIcon icon(const QString &name, const QString &hexColor, int sizePx = 15);
    static void clearCache();
};
