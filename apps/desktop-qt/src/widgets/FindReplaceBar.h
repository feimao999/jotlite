#pragma once

#include <QCheckBox>
#include <QLabel>
#include <QLineEdit>
#include <QToolButton>
#include <QWidget>

#include "core/ThemeManager.h"

class FindReplaceBar : public QWidget {
    Q_OBJECT
public:
    explicit FindReplaceBar(QWidget *parent = nullptr);

    void setTheme(const ThemePalette &palette);
    void openFind(bool withReplace);
    QString query() const { return m_findInput->text(); }
    QString replacement() const { return m_replaceInput->text(); }
    bool caseSensitive() const { return m_caseCheck->isChecked(); }
    bool wholeWord() const { return m_wholeWordCheck->isChecked(); }
    bool useRegex() const { return m_regexCheck->isChecked(); }
    void setStatus(const QString &msg);
    void setMatchCount(int currentOneBased, int total);

signals:
    void queryOptionsChanged(const QString &query, bool caseSensitive, bool wholeWord, bool useRegex);
    void findNextRequested(const QString &query, bool caseSensitive, bool wholeWord, bool useRegex);
    void findPrevRequested(const QString &query, bool caseSensitive, bool wholeWord, bool useRegex);
    void replaceOneRequested(const QString &query, const QString &replacement, bool caseSensitive, bool wholeWord, bool useRegex);
    void replaceAllRequested(const QString &query, const QString &replacement, bool caseSensitive, bool wholeWord, bool useRegex);
    void closed();

protected:
    void keyPressEvent(QKeyEvent *event) override;

private:
    QLineEdit *m_findInput = nullptr;
    QLineEdit *m_replaceInput = nullptr;
    QWidget *m_replaceRow = nullptr;
    QCheckBox *m_caseCheck = nullptr;
    QCheckBox *m_wholeWordCheck = nullptr;
    QCheckBox *m_regexCheck = nullptr;
    QLabel *m_statusLabel = nullptr;
    QToolButton *m_prevBtn = nullptr;
    QToolButton *m_nextBtn = nullptr;
    QToolButton *m_closeBtn = nullptr;
};
