//! JotLite sync server library exports (shared by binary CLI and integration tests).

pub mod api;
pub mod config;
pub mod db;

pub use api::{build_router, AppState};
pub use config::Config;
pub use db::ServerStore;
