#pragma once

#include <QList>
#include <QMenu>
#include <QToolButton>
#include <QWidget>

#include "core/ThemeManager.h"

class QHBoxLayout;

class EditorToolbar : public QWidget {
    Q_OBJECT
public:
    explicit EditorToolbar(QWidget *parent = nullptr);

    void setTheme(const ThemePalette &palette);
    void setHistoryEnabled(bool canBack, bool canForward);
    void setExternalEditingActive(bool active);
    void setWysiwygMode(bool wysiwyg);

signals:
    void formatAction(const QString &action);
    void attachFileRequested();
    void linkToNoteRequested();
    void findRequested();
    void backRequested();
    void forwardRequested();
    void externalEditorRequested();
    void browserPreviewRequested();
    void editorModeToggled(bool wysiwyg);

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    struct ToolbarItem {
        QString id;
        QString iconName;
        QString tooltip;
        QToolButton *button = nullptr;
        QMenu *submenu = nullptr;
        bool hasLeadingSep = false;
        QWidget *sepWidget = nullptr;
    };

    QList<ToolbarItem> &activeItems();
    const QList<ToolbarItem> &activeItems() const;
    void refreshIcons();
    void updateOverflow();
    void showOverflowMenu();

    ThemePalette m_palette;

    QToolButton *m_backBtn = nullptr;
    QToolButton *m_fwdBtn = nullptr;
    QToolButton *m_extEditBtn = nullptr;

    QWidget *m_leftPinned = nullptr;
    QWidget *m_middleContainer = nullptr;
    QHBoxLayout *m_middleLayout = nullptr;
    QToolButton *m_overflowBtn = nullptr;
    QWidget *m_rightPinned = nullptr;

    QToolButton *m_mdModeBtn = nullptr;
    QToolButton *m_rtModeBtn = nullptr;

    QList<ToolbarItem> m_mdItems;
    QList<ToolbarItem> m_rtItems;
    int m_visibleCount = 0;
    bool m_isWysiwyg = false;
};
