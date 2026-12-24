#pragma once

#include <QDialog>
#include <QLineEdit>
#include <QTableWidget>

class JotClient;

class AttachmentsDialog : public QDialog {
    Q_OBJECT
public:
    explicit AttachmentsDialog(JotClient *client, QWidget *parent = nullptr);

signals:
    void jumpToNoteRequested(const QString &noteId);

private:
    void reload();
    void applyFilter();

    JotClient *m_client = nullptr;
    QLineEdit *m_filterEdit = nullptr;
    QTableWidget *m_table = nullptr;
};
