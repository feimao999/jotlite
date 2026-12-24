#pragma once

#include <QHash>
#include <QKeySequence>
#include <QList>
#include <QString>

struct ShortcutEntry {
    QString id;
    QString labelZh;
    QString labelEn;
    QString defaultAccel;
};

class KeymapManager {
public:
    static QList<ShortcutEntry> defaults();

    void loadOverridesJson(const QString &jsonStr);
    QString exportOverridesJson() const;

    QString acceleratorFor(const QString &commandId) const;
    QKeySequence keySequenceFor(const QString &commandId) const;

    // Returns conflicting command id if already bound to another command, else empty.
    QString findConflict(const QString &commandId, const QString &accel) const;

    void setOverride(const QString &commandId, const QString &accel);
    void resetAll();

private:
    QHash<QString, QString> m_overrides;
};
