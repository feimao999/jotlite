#pragma once

#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QWidget>

#include "core/ThemeManager.h"

class QHBoxLayout;
class QCompleter;
class QStringListModel;

class TagStatusBar : public QWidget {
    Q_OBJECT
public:
    explicit TagStatusBar(QWidget *parent = nullptr);

    void setTheme(const ThemePalette &palette);
    void setNoteTags(const QJsonArray &tags);
    void setAllTagSuggestions(const QStringList &allTags);
    void setTextStats(const QString &markdown);
    void setSaveState(const QString &stateText, bool isError = false);
    void setExternalEditing(bool active);

signals:
    void addTagRequested(const QString &tagTitle);
    void removeTagRequested(const QString &tagId);
    void stopExternalEditingRequested();

private:
    QLabel *m_tagIconLabel = nullptr;
    QWidget *m_pillsContainer = nullptr;
    QHBoxLayout *m_pillsLayout = nullptr;
    QLineEdit *m_tagInput = nullptr;
    QStringListModel *m_tagModel = nullptr;
    QCompleter *m_tagCompleter = nullptr;
    QLabel *m_extBadge = nullptr;
    QLabel *m_statsLabel = nullptr;
    QLabel *m_saveDot = nullptr;
    QLabel *m_saveLabel = nullptr;
};
