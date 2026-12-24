#pragma once

#include <QComboBox>
#include <QDialog>
#include <QLabel>
#include <QListWidget>

class JotClient;

class ShareDialog : public QDialog {
    Q_OBJECT
public:
    explicit ShareDialog(JotClient *client, const QString &noteId, const QString &noteTitle, QWidget *parent = nullptr);

private:
    void reload();

    JotClient *m_client = nullptr;
    QString m_noteId;
    QComboBox *m_expiryCombo = nullptr;
    QListWidget *m_list = nullptr;
    QLabel *m_statusLabel = nullptr;
};
