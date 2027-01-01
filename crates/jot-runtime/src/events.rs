//! UI-agnostic runtime events emitted from background sync, Web Clipper, and external editors.

use jot_core::SyncProgress;
use jot_model::Note;
use serde::{Deserialize, Serialize};

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ExternalEditorUpdateEvent {
    pub note_id: String,
    pub body: String,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct ClipperAuthRequestEvent {
    pub auth_token: String,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
#[serde(tag = "event", content = "payload")]
pub enum RuntimeEvent {
    #[serde(rename = "sync-progress")]
    SyncProgress(SyncProgress),
    #[serde(rename = "clipper-note-created")]
    ClipperNoteCreated(Box<Note>),
    #[serde(rename = "clipper-auth-requested")]
    ClipperAuthRequested(ClipperAuthRequestEvent),
    #[serde(rename = "external-editor-updated")]
    ExternalEditorUpdated(ExternalEditorUpdateEvent),
}

pub trait EventSink: Send + Sync + 'static {
    fn emit(&self, event: RuntimeEvent);
}

#[derive(Default)]
pub struct NoopEventSink;

impl EventSink for NoopEventSink {
    fn emit(&self, _event: RuntimeEvent) {}
}
