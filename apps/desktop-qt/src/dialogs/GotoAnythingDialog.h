#pragma once

#include <QDialog>
#include <QJsonArray>
#include <QLineEdit>
#include <QListWidget>
#include <QTimer>

#include "core/ThemeManager.h"

class JotClient;

class GotoAnythingDialog : public QDialog {
    Q_OBJECT
public:
    enum TargetKind { Note, Folder, Tag };

    explicit GotoAnythingDialog(
        JotClient *client,
        const QJsonArray &folders,
        const QJsonArray &tags,
        const ThemePalette &palette,
        QWidget *parent = nullptr
    );

    TargetKind selectedKind() const { return m_kind; }
    QString selectedId() const { return m_selectedId; }
    QString selectedLabel() const { return m_selectedLabel; }

protected:
    bool eventFilter(QObject *obj, QEvent *event) override;

private:
    void refreshResults();
    void acceptCurrent();

    JotClient *m_client = nullptr;
    QJsonArray m_folders;
    QJsonArray m_tags;
    QJsonArray m_allNotes;
    ThemePalette m_palette;

    QLineEdit *m_input = nullptr;
    QListWidget *m_list = nullptr;
    QTimer *m_debounce = nullptr;

    TargetKind m_kind = Note;
    QString m_selectedId;
    QString m_selectedLabel;
};
