#pragma once

#include <QDialog>
#include <QListWidget>
#include <QPlainTextEdit>

class JotClient;

class HistoryDialog : public QDialog {
    Q_OBJECT
public:
    explicit HistoryDialog(JotClient *client, const QString &noteId, QWidget *parent = nullptr);

signals:
    void revisionRestored();

private:
    void reload();
    void showSelectedRevision();

    JotClient *m_client = nullptr;
    QString m_noteId;
    QListWidget *m_list = nullptr;
    QPlainTextEdit *m_preview = nullptr;
};
