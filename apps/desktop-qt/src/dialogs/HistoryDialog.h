#pragma once

#include <QDialog>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QTextBrowser>

class JotClient;

class HistoryDialog : public QDialog {
    Q_OBJECT
public:
    explicit HistoryDialog(JotClient *client, const QString &noteId, QWidget *parent = nullptr);

    static QString buildLineDiffHtml(
        const QString &oldText,
        const QString &newText,
        const QString &identicalMsg = QString()
    );

signals:
    void revisionRestored();

private:
    void reload();
    void showSelectedRevision();
    QString buildDiffHtml(const QString &oldText, const QString &newText) const;

    JotClient *m_client = nullptr;
    QString m_noteId;
    QString m_currentTitle;
    QString m_currentBody;
    bool m_diffMode = true;

    QListWidget *m_list = nullptr;
    QPushButton *m_diffBtn = nullptr;
    QPushButton *m_rawBtn = nullptr;
    QLabel *m_legendLabel = nullptr;
    QTextBrowser *m_preview = nullptr;
};
