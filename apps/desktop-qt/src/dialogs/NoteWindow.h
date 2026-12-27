#pragma once

#include <QJsonObject>
#include <QLineEdit>
#include <QMainWindow>
#include <QSplitter>
#include <QStackedWidget>
#include <QTimer>
#include <QToolButton>

#include "core/ThemeManager.h"

class JotClient;
class EditorToolbar;
class MarkdownCodeEditor;
class MarkdownPreview;
class WysiwygEditor;

class NoteWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit NoteWindow(
        JotClient *client,
        const QString &noteId,
        const QJsonObject &settings,
        const ThemePalette &palette,
        const QString &customStyleCss,
        QWidget *parent = nullptr
    );

    QString noteId() const { return m_noteId; }
    void reloadFromStore();

signals:
    void noteSaved(const QString &noteId);

protected:
    void closeEvent(QCloseEvent *event) override;

private:
    void flushSave();
    void updatePreview();
    void setWysiwygMode(bool enable);
    void toggleSplitPreview();

    JotClient *m_client = nullptr;
    QString m_noteId;
    QJsonObject m_settings;
    ThemePalette m_palette;
    QString m_currentMarkdown;
    bool m_loading = false;
    bool m_dirty = false;
    bool m_isWysiwyg = false;
    bool m_previewOnly = false;

    QLineEdit *m_titleEdit = nullptr;
    QToolButton *m_layoutBtn = nullptr;
    EditorToolbar *m_toolbar = nullptr;
    QStackedWidget *m_stack = nullptr;
    QSplitter *m_split = nullptr;
    MarkdownCodeEditor *m_codeEditor = nullptr;
    MarkdownPreview *m_preview = nullptr;
    WysiwygEditor *m_wysiwyg = nullptr;
    QTimer *m_saveTimer = nullptr;
    QTimer *m_previewTimer = nullptr;
};
