#pragma once

#include <QCheckBox>
#include <QComboBox>
#include <QDateTimeEdit>
#include <QDialog>
#include <QJsonArray>
#include <QJsonObject>
#include <QLineEdit>

class JotClient;

class NotePropertiesDialog : public QDialog {
    Q_OBJECT
public:
    explicit NotePropertiesDialog(
        const QJsonObject &note,
        const QJsonArray &folders,
        const QString &dateFmt,
        const QString &timeFmt,
        JotClient *client = nullptr,
        QWidget *parent = nullptr
    );

    QString selectedFolderId() const;
    bool isTodoChecked() const;
    QString sourceUrl() const;
    qint64 userCreatedTimeMs() const;
    qint64 userUpdatedTimeMs() const;
    bool createdTimeChanged() const { return m_createdChanged; }
    bool updatedTimeChanged() const { return m_updatedChanged; }

private:
    QComboBox *m_folderCombo = nullptr;
    QCheckBox *m_todoCheck = nullptr;
    QLineEdit *m_sourceUrlEdit = nullptr;
    QDateTimeEdit *m_createdEdit = nullptr;
    QDateTimeEdit *m_updatedEdit = nullptr;
    bool m_createdChanged = false;
    bool m_updatedChanged = false;
};
