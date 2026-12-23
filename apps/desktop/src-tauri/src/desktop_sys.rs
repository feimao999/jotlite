//! Desktop-only OS integrations: system tray icon, minimize-to-tray, and global show/hide hotkey.

use std::sync::atomic::{AtomicBool, Ordering};

use tauri::menu::{MenuBuilder, MenuItemBuilder};
use tauri::tray::{MouseButton, MouseButtonState, TrayIconBuilder, TrayIconEvent};
use tauri::{AppHandle, Emitter, Manager};
use tauri_plugin_global_shortcut::{GlobalShortcutExt, ShortcutState};
use tracing::warn;

const TRAY_ID: &str = "jotlite-tray";
static FORCE_QUIT: AtomicBool = AtomicBool::new(false);

pub fn is_force_quit() -> bool {
    FORCE_QUIT.load(Ordering::SeqCst)
}

pub fn toggle_main_window(app: &AppHandle) {
    if let Some(win) = app.get_webview_window("main") {
        let visible = win.is_visible().unwrap_or(true);
        let minimized = win.is_minimized().unwrap_or(false);
        if visible && !minimized {
            let _ = win.hide();
        } else {
            let _ = win.unminimize();
            let _ = win.show();
            let _ = win.set_focus();
        }
    }
}

pub fn show_main_window(app: &AppHandle) {
    if let Some(win) = app.get_webview_window("main") {
        let _ = win.unminimize();
        let _ = win.show();
        let _ = win.set_focus();
    }
}

/// Creates or toggles visibility of the desktop system tray icon.
pub fn configure_tray(app: &AppHandle, show: bool) {
    if let Some(existing) = app.tray_by_id(TRAY_ID) {
        let _ = existing.set_visible(show);
        return;
    }
    if !show {
        return;
    }

    let Ok(show_item) = MenuItemBuilder::with_id("tray-toggle", "显示 / 隐藏 JotLite").build(app)
    else {
        return;
    };
    let Ok(new_note_item) = MenuItemBuilder::with_id("tray-new-note", "新建笔记").build(app)
    else {
        return;
    };
    let Ok(sync_item) = MenuItemBuilder::with_id("tray-sync", "立即同步").build(app) else {
        return;
    };
    let Ok(quit_item) = MenuItemBuilder::with_id("tray-quit", "退出 JotLite").build(app) else {
        return;
    };

    let Ok(menu) = MenuBuilder::new(app)
        .item(&show_item)
        .separator()
        .item(&new_note_item)
        .item(&sync_item)
        .separator()
        .item(&quit_item)
        .build()
    else {
        return;
    };

    let mut builder = TrayIconBuilder::with_id(TRAY_ID)
        .tooltip("JotLite")
        .menu(&menu)
        .show_menu_on_left_click(false)
        .on_menu_event(|app, event| match event.id().as_ref() {
            "tray-toggle" => toggle_main_window(app),
            "tray-new-note" => {
                show_main_window(app);
                let _ = app.emit("tray-action", "new-note");
            }
            "tray-sync" => {
                let _ = app.emit("tray-action", "sync-now");
            }
            "tray-quit" => {
                FORCE_QUIT.store(true, Ordering::SeqCst);
                app.exit(0);
            }
            _ => {}
        })
        .on_tray_icon_event(|tray, event| {
            if let TrayIconEvent::Click {
                button: MouseButton::Left,
                button_state: MouseButtonState::Up,
                ..
            } = event
            {
                toggle_main_window(tray.app_handle());
            }
        });

    if let Some(icon) = app.default_window_icon() {
        builder = builder.icon(icon.clone());
    }

    if let Err(err) = builder.build(app) {
        warn!(error = %err, "failed to create system tray icon");
    }
}

/// Replaces any registered global show/hide hotkey with `hotkey` (empty string disables it).
pub fn apply_global_hotkey(app: &AppHandle, hotkey: &str) -> Result<(), String> {
    let gs = app.global_shortcut();
    let _ = gs.unregister_all();
    let trimmed = hotkey.trim();
    if trimmed.is_empty() {
        return Ok(());
    }
    gs.on_shortcut(trimmed, |app, _shortcut, event| {
        if event.state == ShortcutState::Pressed {
            toggle_main_window(app);
        }
    })
    .map_err(|e| format!("注册全局快捷键 \"{trimmed}\" 失败: {e}"))?;
    Ok(())
}
