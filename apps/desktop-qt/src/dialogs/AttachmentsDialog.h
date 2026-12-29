#pragma once

#include <QCheckBox>
#include <QDialog>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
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
    void handleDeleteAllUnused();

    JotClient *m_client = nullptr;
    QLabel *m_summaryLabel = nullptr;
    QLineEdit *m_filterEdit = nullptr;
    QCheckBox *m_onlyUnusedCheck = nullptr;
    QPushButton *m_cleanUnusedBtn = nullptr;
    QTableWidget *m_table = nullptr;
    int m_unusedCount = 0;
    qint64 m_unusedBytes = 0;
};
