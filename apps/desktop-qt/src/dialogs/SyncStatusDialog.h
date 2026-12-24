#pragma once

#include <QDialog>
#include <QLabel>
#include <QTextEdit>

class JotClient;

class SyncStatusDialog : public QDialog {
    Q_OBJECT
public:
    explicit SyncStatusDialog(JotClient *client, QWidget *parent = nullptr);

private:
    void reload();

    JotClient *m_client = nullptr;
    QTextEdit *m_summary = nullptr;
    QLabel *m_statusLabel = nullptr;
};
