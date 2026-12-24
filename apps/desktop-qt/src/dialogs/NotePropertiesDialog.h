#pragma once

#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QJsonArray>
#include <QJsonObject>

class NotePropertiesDialog : public QDialog {
    Q_OBJECT
public:
    explicit NotePropertiesDialog(
        const QJsonObject &note,
        const QJsonArray &folders,
        const QString &dateFmt,
        const QString &timeFmt,
        QWidget *parent = nullptr
    );

    QString selectedFolderId() const;
    bool isTodoChecked() const;

private:
    QComboBox *m_folderCombo = nullptr;
    QCheckBox *m_todoCheck = nullptr;
};
