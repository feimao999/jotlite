#pragma once

#include <QList>
#include <QMenu>
#include <QToolButton>
#include <QWidget>

class QHBoxLayout;

class EditorToolbar : public QWidget {
    Q_OBJECT
public:
    explicit EditorToolbar(QWidget *parent = nullptr);

    void setHistoryEnabled(bool canBack, bool canForward);
    void setExternalEditingActive(bool active);
    void setWysiwygMode(bool wysiwyg);

signals:
    void formatAction(const QString &action);
    void attachFileRequested();
    void findRequested();
    void backRequested();
    void forwardRequested();
    void externalEditorRequested();
    void browserPreviewRequested();
    void editorModeToggled(bool wysiwyg);

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    struct MiddleItem {
        QString id;
        QString label;
        QString tooltip;
        QToolButton *button = nullptr;
        QMenu *submenu = nullptr;
    };

    void updateOverflow();
    void showOverflowMenu();

    QToolButton *m_backBtn = nullptr;
    QToolButton *m_fwdBtn = nullptr;
    QToolButton *m_extEditBtn = nullptr;

    QWidget *m_leftPinned = nullptr;
    QWidget *m_middleContainer = nullptr;
    QHBoxLayout *m_middleLayout = nullptr;
    QToolButton *m_overflowBtn = nullptr;
    QWidget *m_rightPinned = nullptr;

    QToolButton *m_browserPreviewBtn = nullptr;
    QToolButton *m_mdModeBtn = nullptr;
    QToolButton *m_rtModeBtn = nullptr;

    QList<MiddleItem> m_middleItems;
    int m_visibleCount = 0;
};
