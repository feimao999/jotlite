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
    void setStatus(const QString &msg);

signals:
    void findNextRequested(const QString &query, bool caseSensitive);
    void findPrevRequested(const QString &query, bool caseSensitive);
    void replaceOneRequested(const QString &query, const QString &replacement, bool caseSensitive);
    void replaceAllRequested(const QString &query, const QString &replacement, bool caseSensitive);
    void closed();

protected:
    void keyPressEvent(QKeyEvent *event) override;

private:
    QLineEdit *m_findInput = nullptr;
    QLineEdit *m_replaceInput = nullptr;
    QWidget *m_replaceRow = nullptr;
    QCheckBox *m_caseCheck = nullptr;
    QLabel *m_statusLabel = nullptr;
    QToolButton *m_prevBtn = nullptr;
    QToolButton *m_nextBtn = nullptr;
    QToolButton *m_closeBtn = nullptr;
};
