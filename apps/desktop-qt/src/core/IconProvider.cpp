#include "IconProvider.h"

#include <QHash>
#include <QPainter>
#include <QPixmap>
#include <QSvgRenderer>

namespace {

QHash<QString, QIcon> &iconCache() {
    static QHash<QString, QIcon> cache;
    return cache;
}

const char *svgBodyFor(const QString &name) {
    if (name == "all-notes") {
        return R"(<path d="M14 2H6a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V8z"/>)"
               R"(<polyline points="14 2 14 8 20 8"/>)"
               R"(<line x1="8" y1="13" x2="16" y2="13"/>)"
               R"(<line x1="8" y1="17" x2="13" y2="17"/>)";
    }
    if (name == "book") {
        return R"(<path d="M4 19.5A2.5 2.5 0 0 1 6.5 17H20"/>)"
               R"(<path d="M6.5 2H20v20H6.5A2.5 2.5 0 0 1 4 19.5v-15A2.5 2.5 0 0 1 6.5 2z"/>)";
    }
    if (name == "folder") {
        return R"(<path d="M3 7a2 2 0 0 1 2-2h4l2 2h8a2 2 0 0 1 2 2v8a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2z"/>)";
    }
    if (name == "tag") {
        return R"(<path d="M20.59 13.41l-7.17 7.17a2 2 0 0 1-2.83 0L2 12V2h10l8.59 8.59a2 2 0 0 1 0 2.82z"/>)"
               R"(<circle cx="7" cy="7" r="1.4" fill="currentColor" stroke="none"/>)";
    }
    if (name == "trash") {
        return R"(<polyline points="3 6 5 6 21 6"/>)"
               R"(<path d="M19 6l-1 14a2 2 0 0 1-2 2H8a2 2 0 0 1-2-2L5 6"/>)"
               R"(<line x1="10" y1="11" x2="10" y2="17"/>)"
               R"(<line x1="14" y1="11" x2="14" y2="17"/>)"
               R"(<path d="M9 6V4a1 1 0 0 1 1-1h4a1 1 0 0 1 1 1v2"/>)";
    }
    if (name == "todo" || name == "checkbox") {
        return R"(<rect x="3" y="3" width="18" height="18" rx="2.5"/>)"
               R"(<polyline points="8.5 12.2 11 14.8 16 9.2"/>)";
    }
    if (name == "conflict" || name == "alert") {
        return R"(<path d="M10.29 3.86L1.82 18a2 2 0 0 0 1.71 3h16.94a2 2 0 0 0 1.71-3L13.71 3.86a2 2 0 0 0-3.42 0z"/>)"
               R"(<line x1="12" y1="9" x2="12" y2="13"/>)"
               R"(<circle cx="12" cy="17" r="1.0" fill="currentColor" stroke="none"/>)";
    }
    if (name == "sync") {
        return R"(<path d="M21 12a9 9 0 0 0-15.5-6.36L3 8"/>)"
               R"(<polyline points="3 3 3 8 8 8"/>)"
               R"(<path d="M3 12a9 9 0 0 0 15.5 6.36L21 16"/>)"
               R"(<polyline points="21 21 21 16 16 16"/>)";
    }
    if (name == "settings") {
        return R"(<circle cx="12" cy="12" r="3"/>)"
               R"(<path d="M19.4 15a1.65 1.65 0 0 0 .33 1.82l.06.06a2 2 0 1 1-2.83 2.83l-.06-.06a1.65 1.65 0 0 0-1.82-.33 1.65 1.65 0 0 0-1 1.51V21a2 2 0 1 1-4 0v-.09a1.65 1.65 0 0 0-1-1.51 1.65 1.65 0 0 0-1.82.33l-.06.06a2 2 0 1 1-2.83-2.83l.06-.06a1.65 1.65 0 0 0 .33-1.82 1.65 1.65 0 0 0-1.51-1H3a2 2 0 1 1 0-4h.09a1.65 1.65 0 0 0 1.51-1 1.65 1.65 0 0 0-.33-1.82l-.06-.06a2 2 0 1 1 2.83-2.83l.06.06a1.65 1.65 0 0 0 1.82.33h.08a1.65 1.65 0 0 0 1-1.51V3a2 2 0 1 1 4 0v.09a1.65 1.65 0 0 0 1 1.51 1.65 1.65 0 0 0 1.82-.33l.06-.06a2 2 0 1 1 2.83 2.83l-.06.06a1.65 1.65 0 0 0-.33 1.82v.08a1.65 1.65 0 0 0 1.51 1H21a2 2 0 1 1 0 4h-.09a1.65 1.65 0 0 0-1.51 1z"/>)";
    }
    if (name == "plus") {
        return R"(<line x1="12" y1="5" x2="12" y2="19"/><line x1="5" y1="12" x2="19" y2="12"/>)";
    }
    if (name == "plus-bold") {
        return R"(<line x1="12" y1="3.5" x2="12" y2="20.5" stroke-width="3.6"/><line x1="3.5" y1="12" x2="20.5" y2="12" stroke-width="3.6"/>)";
    }
    if (name == "collapse-all") {
        return R"(<rect x="3.5" y="3.5" width="17" height="17" rx="2.5"/>)"
               R"(<polyline points="8.5 10 12 13.8 15.5 10"/>)";
    }
    if (name == "search") {
        return R"(<circle cx="11" cy="11" r="7"/><line x1="21" y1="21" x2="16.65" y2="16.65"/>)";
    }
    if (name == "chevron-down") {
        return R"(<polyline points="6 9 12 15 18 9"/>)";
    }
    if (name == "chevron-right") {
        return R"(<polyline points="9 6 15 12 9 18"/>)";
    }
    if (name == "triangle-down") {
        return R"(<polygon points="6,8 18,8 12,16" fill="currentColor" stroke="none"/>)";
    }
    if (name == "triangle-right") {
        return R"(<polygon points="8,6 16,12 8,18" fill="currentColor" stroke="none"/>)";
    }
    if (name == "sort-updated" || name == "calendar") {
        return R"(<rect x="3" y="4" width="18" height="17" rx="2"/>)"
               R"(<line x1="16" y1="2" x2="16" y2="6"/>)"
               R"(<line x1="8" y1="2" x2="8" y2="6"/>)"
               R"(<line x1="3" y1="10" x2="21" y2="10"/>)";
    }
    if (name == "sort-created") {
        return R"(<rect x="3" y="4" width="18" height="17" rx="2"/>)"
               R"(<line x1="16" y1="2" x2="16" y2="6"/>)"
               R"(<line x1="8" y1="2" x2="8" y2="6"/>)"
               R"(<line x1="3" y1="10" x2="21" y2="10"/>)"
               R"(<line x1="12" y1="13" x2="12" y2="18"/>)"
               R"(<line x1="9.5" y1="15.5" x2="14.5" y2="15.5"/>)";
    }
    if (name == "sort-title") {
        // Bold FontAwesome `fa-font` serif 'A' icon matching Joplin NoteListControls
        return R"(<path d="M12 2.4L4.2 20.6h3.8l1.5-3.9h5.0l1.5 3.9h3.8L12 2.4zm-1.6 10.9L12 8.7l1.6 4.6h-3.2z" fill="currentColor" stroke="none"/>)"
               R"(<rect x="3.2" y="19.3" width="6.2" height="2.1" rx="0.6" fill="currentColor" stroke="none"/>)"
               R"(<rect x="14.6" y="19.3" width="6.2" height="2.1" rx="0.6" fill="currentColor" stroke="none"/>)";
    }
    if (name == "sort-custom") {
        return R"(<line x1="4" y1="6" x2="14" y2="6" stroke-width="2.2"/>)"
               R"(<line x1="4" y1="12" x2="14" y2="12" stroke-width="2.2"/>)"
               R"(<line x1="4" y1="18" x2="14" y2="18" stroke-width="2.2"/>)"
               R"(<polyline points="16.5 9 19 6.5 21.5 9"/>)"
               R"(<line x1="19" y1="6.5" x2="19" y2="17.5"/>)"
               R"(<polyline points="16.5 15 19 17.5 21.5 15"/>)";
    }
    if (name == "help-circle") {
        return R"(<circle cx="12" cy="12" r="9.5"/>)"
               R"(<path d="M9.2 9.2a2.9 2.9 0 0 1 5.6 1c0 1.9-2.8 2.4-2.8 4.1"/>)"
               R"(<circle cx="12" cy="17.3" r="0.9" fill="currentColor" stroke="none"/>)";
    }
    if (name == "filter") {
        return R"(<polygon points="22 3 2 3 10 12.46 10 19 14 21 14 12.46 22 3"/>)";
    }
    if (name == "arrow-up") {
        return R"(<line x1="12" y1="20" x2="12" y2="4.5" stroke-width="3.2"/><polyline points="6.2 10.2 12 4.2 17.8 10.2" stroke-width="3.2"/>)";
    }
    if (name == "arrow-down") {
        return R"(<line x1="12" y1="4" x2="12" y2="19.5" stroke-width="3.2"/><polyline points="17.8 13.8 12 19.8 6.2 13.8" stroke-width="3.2"/>)";
    }
    if (name == "sidebar") {
        return R"(<rect x="3" y="3" width="18" height="18" rx="2"/><line x1="9" y1="3" x2="9" y2="21"/>)";
    }
    if (name == "list") {
        return R"(<rect x="3" y="3" width="18" height="18" rx="2"/>)"
               R"(<line x1="8" y1="8" x2="16" y2="8"/>)"
               R"(<line x1="8" y1="12" x2="16" y2="12"/>)"
               R"(<line x1="8" y1="16" x2="13" y2="16"/>)";
    }
    if (name == "layout-split") {
        return R"(<rect x="3" y="3" width="18" height="18" rx="2"/><line x1="12" y1="3" x2="12" y2="21"/>)";
    }
    if (name == "layout-edit") {
        return R"(<rect x="3" y="3" width="18" height="18" rx="2"/>)"
               R"(<line x1="7" y1="9" x2="15" y2="9"/>)"
               R"(<line x1="7" y1="13" x2="17" y2="13"/>)"
               R"(<line x1="7" y1="17" x2="12" y2="17"/>)";
    }
    if (name == "layout-preview") {
        return R"(<path d="M1 12s4-7 11-7 11 7 11 7-4 7-11 7-11-7-11-7z"/><circle cx="12" cy="12" r="3"/>)";
    }
    if (name == "bold") {
        return R"(<path d="M6 4h8a4 4 0 0 1 4 4 4 4 0 0 1-4 4H6z" stroke-width="3.0"/><path d="M6 12h9a4 4 0 0 1 4 4 4 4 0 0 1-4 4H6z" stroke-width="3.0"/>)";
    }
    if (name == "italic") {
        return R"(<line x1="19" y1="4" x2="10" y2="4" stroke-width="2.4"/><line x1="14" y1="20" x2="5" y2="20" stroke-width="2.4"/><line x1="15" y1="4" x2="9" y2="20" stroke-width="2.4"/>)";
    }
    if (name == "underline") {
        return R"(<path d="M6 4v6a6 6 0 0 0 12 0V4"/><line x1="4" y1="20" x2="20" y2="20"/>)";
    }
    if (name == "strike") {
        return R"(<line x1="4" y1="12" x2="20" y2="12"/>)"
               R"(<path d="M17.5 7.5C17.5 5.2 15.2 4 12 4S6.5 5.2 6.5 7.5c0 2 1.8 3 4.5 3.6"/>)"
               R"(<path d="M6.5 16.5C6.5 18.8 8.8 20 12 20s5.5-1.2 5.5-3.5c0-1.2-.6-2.1-1.7-2.7"/>)";
    }
    if (name == "highlight") {
        return R"(<path d="M9 11l-6 6v3h9l3-3"/>)"
               R"(<path d="M22 12l-4.6 4.6a2 2 0 0 1-2.8 0l-5.2-5.2a2 2 0 0 1 0-2.8L14 4"/>)";
    }
    if (name == "superscript") {
        return R"(<path d="M4 19l8-8"/><path d="M12 19l-8-8"/>)"
               R"(<path d="M20 9h-4c0-1.5.44-2 1.5-2.5S20 5.33 20 4a2 2 0 0 0-3.5-1.3"/>)";
    }
    if (name == "subscript") {
        return R"(<path d="M4 5l8 8"/><path d="M12 5l-8 8"/>)"
               R"(<path d="M20 19h-4c0-1.5.44-2 1.5-2.5S20 15.33 20 14a2 2 0 0 0-3.5-1.3"/>)";
    }
    if (name == "link") {
        return R"(<path d="M10 13a5 5 0 0 0 7.54.54l3-3a5 5 0 0 0-7.07-7.07l-1.72 1.71"/>)"
               R"(<path d="M14 11a5 5 0 0 0-7.54-.54l-3 3a5 5 0 0 0 7.07 7.07l1.71-1.71"/>)";
    }
    if (name == "link-note") {
        // Authentic Joplin `linkToNote` file-with-right-arrow icon
        return R"(<path d="M14 2H6a2 2 0 0 0-2 2v16a2 2 0 0 0 2 2h12a2 2 0 0 0 2-2V8z"/>)"
               R"(<polyline points="14 2 14 8 20 8"/>)"
               R"(<line x1="8.5" y1="14" x2="15.5" y2="14"/>)"
               R"(<polyline points="12.5 11 15.5 14 12.5 17"/>)";
    }
    if (name == "todo-list") {
        // Authentic Joplin `icon-to-do-list`: 3 stacked checkmarks + 3 horizontal lines
        return R"(<line x1="10" y1="6" x2="20" y2="6"/><line x1="10" y1="12" x2="20" y2="12"/><line x1="10" y1="18" x2="20" y2="18"/>)"
               R"(<polyline points="3.5 6.2 4.8 7.5 7.2 4.8"/>)"
               R"(<polyline points="3.5 12.2 4.8 13.5 7.2 10.8"/>)"
               R"(<polyline points="3.5 18.2 4.8 19.5 7.2 16.8"/>)";
    }
    if (name == "hr-dots") {
        // Authentic Joplin `fas fa-ellipsis-h` horizontal rule button icon (`•••`)
        return R"(<circle cx="5" cy="12" r="2.1" fill="currentColor" stroke="none"/>)"
               R"(<circle cx="12" cy="12" r="2.1" fill="currentColor" stroke="none"/>)"
               R"(<circle cx="19" cy="12" r="2.1" fill="currentColor" stroke="none"/>)";
    }
    if (name == "calendar-plus") {
        // Authentic Joplin `icon-add-date` calendar with `+` inside
        return R"(<rect x="3" y="4" width="18" height="17" rx="2"/>)"
               R"(<line x1="16" y1="2" x2="16" y2="6"/>)"
               R"(<line x1="8" y1="2" x2="8" y2="6"/>)"
               R"(<line x1="3" y1="9.5" x2="21" y2="9.5"/>)"
               R"(<line x1="12" y1="12.5" x2="12" y2="18"/>)"
               R"(<line x1="9.2" y1="15.25" x2="14.8" y2="15.25"/>)";
    }
    if (name == "code") {
        return R"(<polyline points="16 18 22 12 16 6"/><polyline points="8 6 2 12 8 18"/>)";
    }
    if (name == "code-block" || name == "code-braces") {
        return R"(<path d="M8 4H6a2 2 0 0 0-2 2v4a2 2 0 0 1-2 2 2 2 0 0 1 2 2v4a2 2 0 0 0 2 2h2"/>)"
               R"(<path d="M16 4h2a2 2 0 0 1 2 2v4a2 2 0 0 0 2 2 2 2 0 0 0-2 2v4a2 2 0 0 1-2 2h-2"/>)";
    }
    if (name == "attach") {
        return R"(<path d="M21.44 11.05l-9.19 9.19a6 6 0 0 1-8.49-8.49l9.19-9.19a4 4 0 0 1 5.66 5.66l-9.2 9.19a2 2 0 0 1-2.83-2.83l8.49-8.48"/>)";
    }
    if (name == "list-ul") {
        return R"(<line x1="9" y1="6" x2="20" y2="6"/><line x1="9" y1="12" x2="20" y2="12"/><line x1="9" y1="18" x2="20" y2="18"/>)"
               R"(<circle cx="4.5" cy="6" r="1.3" fill="currentColor" stroke="none"/>)"
               R"(<circle cx="4.5" cy="12" r="1.3" fill="currentColor" stroke="none"/>)"
               R"(<circle cx="4.5" cy="18" r="1.3" fill="currentColor" stroke="none"/>)";
    }
    if (name == "list-ol") {
        return R"(<line x1="10" y1="6" x2="20" y2="6"/><line x1="10" y1="12" x2="20" y2="12"/><line x1="10" y1="18" x2="20" y2="18"/>)"
               R"(<path d="M4 6h1.5v4"/><path d="M4 10h3"/><path d="M6 18H4c0-1 2-2 2-3s-1-1.5-2-1"/>)";
    }
    if (name == "heading") {
        return R"(<path d="M6 4v16"/><path d="M18 4v16"/><path d="M6 12h12"/>)";
    }
    if (name == "h1") {
        return R"(<path d="M4 6v12"/><path d="M12 6v12"/><path d="M4 12h8"/>)"
               R"(<path d="M16.5 9.5L19 7v11"/><line x1="16.5" y1="18" x2="21" y2="18"/>)";
    }
    if (name == "h2") {
        return R"(<path d="M4 6v12"/><path d="M12 6v12"/><path d="M4 12h8"/>)"
               R"(<path d="M16 9.5a2.4 2.4 0 0 1 4.5 1.1c0 2-4.5 4.2-4.5 7.4h5"/>)";
    }
    if (name == "h3") {
        return R"(<path d="M4 6v12"/><path d="M12 6v12"/><path d="M4 12h8"/>)"
               R"(<path d="M16 8.5a2.3 2.3 0 0 1 4.2 1.2c0 1.4-1.2 2.2-2.6 2.3 1.6.1 2.9 1.1 2.9 2.7a2.6 2.6 0 0 1-4.7 1.5"/>)";
    }
    if (name == "forecolor") {
        return R"(<path d="M6.5 16L12 4l5.5 12"/><line x1="8.3" y1="12.5" x2="15.7" y2="12.5"/>)"
               R"(<line x1="4" y1="20" x2="20" y2="20" stroke="#2d5be5" stroke-width="2.6"/>)";
    }
    if (name == "clear-format") {
        return R"(<path d="M17 3a2.8 2.8 0 0 1 4 4L9 19l-5 1 1-5z"/>)";
    }
    if (name == "hr") {
        return R"(<line x1="3" y1="12" x2="21" y2="12"/>)";
    }
    if (name == "quote") {
        return R"(<path d="M3 21c3 0 7-1 7-8V5H4v6h3c0 4-1 6-4 7"/>)"
               R"(<path d="M14 21c3 0 7-1 7-8V5h-6v6h3c0 4-1 6-4 7"/>)";
    }
    if (name == "table") {
        return R"(<rect x="3" y="4" width="18" height="16" rx="2"/>)"
               R"(<line x1="3" y1="10" x2="21" y2="10"/><line x1="3" y1="15" x2="21" y2="15"/><line x1="10" y1="4" x2="10" y2="20"/>)";
    }
    if (name == "math") {
        return R"(<path d="M18 5H6l6 7-6 7h12"/>)";
    }
    if (name == "toc" || name == "outline") {
        return R"(<line x1="4" y1="6" x2="15" y2="6"/><line x1="8" y1="12" x2="20" y2="12"/><line x1="8" y1="18" x2="18" y2="18"/>)"
               R"(<circle cx="4.2" cy="12" r="1.0" fill="currentColor" stroke="none"/><circle cx="4.2" cy="18" r="1.0" fill="currentColor" stroke="none"/>)";
    }
    if (name == "pin") {
        return R"(<path d="M12 17v5"/><path d="M9 10.76a2 2 0 0 1-1.11 1.79l-1.78.9A2 2 0 0 0 5 15.24V16h14v-.76a2 2 0 0 0-1.11-1.79l-1.78-.9A2 2 0 0 1 15 10.76V7a1 1 0 0 1 1-1 2 2 0 0 0 0-4H8a2 2 0 0 0 0 4 1 1 0 0 1 1 1z"/>)";
    }
    if (name == "close") {
        return R"(<line x1="18" y1="6" x2="6" y2="18"/><line x1="6" y1="6" x2="18" y2="18"/>)";
    }
    if (name == "copy") {
        return R"(<rect x="9" y="9" width="13" height="13" rx="2"/><path d="M5 15H4a2 2 0 0 1-2-2V4a2 2 0 0 1 2-2h9a2 2 0 0 1 2 2v1"/>)";
    }
    if (name == "history") {
        return R"(<circle cx="12" cy="12" r="9"/><polyline points="12 7 12 12 15.5 14"/>)";
    }
    if (name == "share") {
        return R"(<circle cx="18" cy="5" r="3"/><circle cx="6" cy="12" r="3"/><circle cx="18" cy="19" r="3"/>)"
               R"(<line x1="8.59" y1="13.51" x2="15.42" y2="17.49"/><line x1="15.41" y1="6.51" x2="8.59" y2="10.49"/>)";
    }
    if (name == "export") {
        return R"(<path d="M21 15v4a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2v-4"/>)"
               R"(<polyline points="17 8 12 3 7 8"/><line x1="12" y1="3" x2="12" y2="15"/>)";
    }
    if (name == "markdown") {
        return R"(<rect x="2" y="5" width="20" height="14" rx="2"/>)"
               R"(<path d="M5.5 15V9l2.7 3.2L10.9 9v6"/><path d="M16.5 9v6"/><polyline points="14.2 12.8 16.5 15.2 18.8 12.8"/>)";
    }
    if (name == "wysiwyg" || name == "edit") {
        return R"(<path d="M11 4H4a2 2 0 0 0-2 2v14a2 2 0 0 0 2 2h14a2 2 0 0 0 2-2v-7"/>)"
               R"(<path d="M18.5 2.5a2.121 2.121 0 0 1 3 3L12 15l-4 1 1-4 9.5-9.5z"/>)";
    }
    if (name == "back") {
        return R"(<polyline points="15 18 9 12 15 6"/>)";
    }
    if (name == "forward") {
        return R"(<polyline points="9 18 15 12 9 6"/>)";
    }
    if (name == "undo") {
        return R"(<polyline points="9 14 4 9 9 4"/><path d="M20 20v-7a4 4 0 0 0-4-4H4"/>)";
    }
    if (name == "redo") {
        return R"(<polyline points="15 14 20 9 15 4"/><path d="M4 20v-7a4 4 0 0 1 4-4h12"/>)";
    }
    if (name == "external") {
        return R"(<path d="M18 13v6a2 2 0 0 1-2 2H5a2 2 0 0 1-2-2V8a2 2 0 0 1 2-2h6"/>)"
               R"(<polyline points="15 3 21 3 21 9"/><line x1="10" y1="14" x2="21" y2="3"/>)";
    }
    if (name == "info") {
        return R"(<circle cx="12" cy="12" r="9"/><line x1="12" y1="16" x2="12" y2="12"/>)"
               R"(<circle cx="12" cy="8" r="1.0" fill="currentColor" stroke="none"/>)";
    }
    if (name == "more-h") {
        return R"(<circle cx="5" cy="12" r="1.5" fill="currentColor" stroke="none"/>)"
               R"(<circle cx="12" cy="12" r="1.5" fill="currentColor" stroke="none"/>)"
               R"(<circle cx="19" cy="12" r="1.5" fill="currentColor" stroke="none"/>)";
    }
    if (name == "globe") {
        return R"(<circle cx="12" cy="12" r="9"/><line x1="3" y1="12" x2="21" y2="12"/>)"
               R"(<path d="M12 3a14 14 0 0 1 0 18a14 14 0 0 1 0-18z"/>)";
    }
    if (name == "palette") {
        return R"(<circle cx="12" cy="12" r="9"/>)"
               R"(<circle cx="9" cy="10" r="1.2" fill="currentColor" stroke="none"/>)"
               R"(<circle cx="14" cy="9" r="1.2" fill="currentColor" stroke="none"/>)"
               R"(<circle cx="15.5" cy="13.5" r="1.2" fill="currentColor" stroke="none"/>)"
               R"(<circle cx="10" cy="15" r="1.2" fill="currentColor" stroke="none"/>)";
    }
    if (name == "lock") {
        return R"(<rect x="3" y="11" width="18" height="11" rx="2"/>)"
               R"(<path d="M7 11V7a5 5 0 0 1 10 0v4"/>)";
    }
    if (name == "clipper") {
        return R"(<path d="M16 4h2a2 2 0 0 1 2 2v14a2 2 0 0 1-2 2H6a2 2 0 0 1-2-2V6a2 2 0 0 1 2-2h2"/>)"
               R"(<rect x="8" y="2" width="8" height="4" rx="1"/>)";
    }
    if (name == "keyboard") {
        return R"(<rect x="2" y="5" width="20" height="14" rx="2"/>)"
               R"(<line x1="6" y1="9" x2="6.01" y2="9"/><line x1="10" y1="9" x2="10.01" y2="9"/>)"
               R"(<line x1="14" y1="9" x2="14.01" y2="9"/><line x1="18" y1="9" x2="18.01" y2="9"/>)"
               R"(<line x1="7" y1="15" x2="17" y2="15"/>)";
    }
    if (name == "database") {
        return R"(<ellipse cx="12" cy="5" rx="9" ry="3"/>)"
               R"(<path d="M21 12c0 1.66-4 3-9 3s-9-1.34-9-3"/>)"
               R"(<path d="M3 5v14c0 1.66 4 3 9 3s9-1.34 9-3V5"/>)";
    }
    return R"(<circle cx="12" cy="12" r="6"/>)";
}

QPixmap renderSvgPixmap(const QString &name, const QColor &color, int sizePx, qreal opacity = 1.0) {
    const int dpr = 2;
    const int px = sizePx * dpr;
    QString body = QString::fromUtf8(svgBodyFor(name));
    const QString colHex = color.name(QColor::HexRgb);
    body.replace(QStringLiteral("currentColor"), colHex);

    const QString svg = QStringLiteral(
        "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"%1\" height=\"%1\" viewBox=\"0 0 24 24\" "
        "fill=\"none\" stroke=\"%2\" stroke-width=\"2.15\" stroke-linecap=\"round\" stroke-linejoin=\"round\">"
        "%3</svg>"
    ).arg(px).arg(colHex, body);

    QPixmap pm(px, px);
    pm.fill(Qt::transparent);
    QSvgRenderer renderer(svg.toUtf8());
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setOpacity(opacity);
    renderer.render(&p, QRectF(0, 0, px, px));
    p.end();
    pm.setDevicePixelRatio(dpr);
    return pm;
}

} // namespace

QIcon IconProvider::icon(const QString &name, const QColor &color, int sizePx) {
    const QString key = QStringLiteral("%1|%2|%3").arg(name, color.name(QColor::HexArgb)).arg(sizePx);
    auto &cache = iconCache();
    if (auto it = cache.constFind(key); it != cache.constEnd()) {
        return it.value();
    }
    QIcon ic;
    ic.addPixmap(renderSvgPixmap(name, color, sizePx, 1.0), QIcon::Normal, QIcon::Off);
    ic.addPixmap(renderSvgPixmap(name, color, sizePx, 1.0), QIcon::Normal, QIcon::On);
    ic.addPixmap(renderSvgPixmap(name, color, sizePx, 0.35), QIcon::Disabled, QIcon::Off);
    cache.insert(key, ic);
    return ic;
}

QIcon IconProvider::icon(const QString &name, const QString &hexColor, int sizePx) {
    return icon(name, QColor(hexColor), sizePx);
}

void IconProvider::clearCache() {
    iconCache().clear();
}
