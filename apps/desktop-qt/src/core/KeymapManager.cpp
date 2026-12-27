#include "KeymapManager.h"

#include <QJsonDocument>
#include <QJsonObject>

QList<ShortcutEntry> KeymapManager::defaults() {
    return {
        {"newNote", "新建笔记", "New Note", "Ctrl+N"},
        {"newTodo", "新建待办", "New To-Do", "Ctrl+T"},
        {"newNotebook", "新建笔记本", "New Notebook", "Ctrl+Shift+N"},
        {"syncNow", "立即同步", "Synchronize", "Ctrl+S"},
        {"toggleSidebar", "切换侧边栏", "Toggle Sidebar", "F10"},
        {"toggleNoteList", "切换笔记列表", "Toggle Note List", "F11"},
        {"cycleLayout", "切换编辑器布局", "Toggle Editor Layout", "Ctrl+L"},
        {"gotoAnything", "快速跳转 (Goto Anything)", "Goto Anything", "Ctrl+P"},
        {"searchAllNotes", "全局搜索笔记", "Search All Notes", "Ctrl+Shift+F"},
        {"findInNote", "笔记内查找", "Find in Note", "Ctrl+F"},
        {"replaceInNote", "笔记内替换", "Replace in Note", "Ctrl+H"},
        {"pasteAsText", "粘贴为纯文本", "Paste as Text", "Ctrl+Shift+V"},
        {"openInNewWindow", "在新窗口中打开笔记", "Open Note in New Window", "Ctrl+Shift+O"},
        {"externalEditor", "在外部编辑器中打开", "Toggle External Editing", "Ctrl+E"},
        {"noteProperties", "笔记属性", "Note Properties", "Ctrl+Shift+I"},
        {"noteHistory", "笔记历史版本", "Note History", "Ctrl+Shift+H"},
        {"shareNote", "公开分享笔记", "Publish / Share Note", ""},
        {"printPdf", "打印 / 导出 PDF", "Print / Export PDF", "Ctrl+Shift+P"},
        {"openSettings", "打开选项", "Options", "Ctrl+,"},
        {"openAttachments", "笔记附件管理", "Note Attachments", ""},
        {"openSyncStatus", "同步状态", "Synchronisation Status", ""},
        {"toggleWysiwyg", "切换 Markdown / 富文本", "Toggle Markdown / Rich Text", "Ctrl+Shift+M"},
    };
}

void KeymapManager::loadOverridesJson(const QString &jsonStr) {
    m_overrides.clear();
    if (jsonStr.trimmed().isEmpty()) {
        return;
    }
    const QJsonDocument doc = QJsonDocument::fromJson(jsonStr.toUtf8());
    if (!doc.isObject()) {
        return;
    }
    const QJsonObject obj = doc.object();
    for (auto it = obj.constBegin(); it != obj.constEnd(); ++it) {
        if (it.value().isString()) {
            m_overrides.insert(it.key(), it.value().toString().trimmed());
        }
    }
}

QString KeymapManager::exportOverridesJson() const {
    QJsonObject obj;
    for (auto it = m_overrides.constBegin(); it != m_overrides.constEnd(); ++it) {
        obj.insert(it.key(), it.value());
    }
    return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
}

QString KeymapManager::acceleratorFor(const QString &commandId) const {
    if (m_overrides.contains(commandId)) {
        return m_overrides.value(commandId);
    }
    for (const auto &entry : defaults()) {
        if (entry.id == commandId) {
            return entry.defaultAccel;
        }
    }
    return {};
}

QKeySequence KeymapManager::keySequenceFor(const QString &commandId) const {
    const QString acc = acceleratorFor(commandId);
    return acc.isEmpty() ? QKeySequence() : QKeySequence(acc);
}

QString KeymapManager::findConflict(const QString &commandId, const QString &accel) const {
    const QString norm = QKeySequence(accel).toString(QKeySequence::PortableText);
    if (norm.isEmpty()) {
        return {};
    }
    for (const auto &entry : defaults()) {
        if (entry.id == commandId) continue;
        const QString other = QKeySequence(acceleratorFor(entry.id)).toString(QKeySequence::PortableText);
        if (!other.isEmpty() && other.compare(norm, Qt::CaseInsensitive) == 0) {
            return entry.id;
        }
    }
    return {};
}

void KeymapManager::setOverride(const QString &commandId, const QString &accel) {
    const QString trimmed = accel.trimmed();
    for (const auto &entry : defaults()) {
        if (entry.id == commandId && entry.defaultAccel.compare(trimmed, Qt::CaseInsensitive) == 0) {
            m_overrides.remove(commandId);
            return;
        }
    }
    m_overrides.insert(commandId, trimmed);
}

void KeymapManager::resetAll() {
    m_overrides.clear();
}
