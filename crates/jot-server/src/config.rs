//! Server configuration loaded from optional TOML file and environment variables.

use std::path::{Path, PathBuf};

use anyhow::Context;
use serde::{Deserialize, Serialize};

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct Config {
    #[serde(default = "default_listen")]
    pub listen: String,
    #[serde(default = "default_data_dir")]
    pub data_dir: PathBuf,
    #[serde(default = "default_session_ttl_days")]
    pub session_ttl_days: u64,
    #[serde(default = "default_max_body_mb")]
    pub max_body_mb: usize,
    #[serde(default)]
    pub cors_origin: Option<String>,
}

fn default_listen() -> String {
    "0.0.0.0:22300".to_string()
}

fn default_data_dir() -> PathBuf {
    PathBuf::from("./data")
}

fn default_session_ttl_days() -> u64 {
    90
}

fn default_max_body_mb() -> usize {
    50
}

impl Default for Config {
    fn default() -> Self {
        Self {
            listen: default_listen(),
            data_dir: default_data_dir(),
            session_ttl_days: default_session_ttl_days(),
            max_body_mb: default_max_body_mb(),
            cors_origin: None,
        }
    }
}

impl Config {
    pub fn load(config_path: Option<&Path>) -> anyhow::Result<Self> {
        let mut cfg = if let Some(path) = config_path {
            let content = std::fs::read_to_string(path)
                .with_context(|| format!("failed to read config file {}", path.display()))?;
            toml::from_str::<Config>(&content)
                .with_context(|| format!("failed to parse TOML config {}", path.display()))?
        } else if let Ok(env_path) = std::env::var("JOT_CONFIG") {
            let path = PathBuf::from(env_path);
            let content = std::fs::read_to_string(&path)
                .with_context(|| format!("failed to read config file {}", path.display()))?;
            toml::from_str::<Config>(&content)
                .with_context(|| format!("failed to parse TOML config {}", path.display()))?
        } else {
            Config::default()
        };

        if let Ok(listen) = std::env::var("JOT_LISTEN") {
            if !listen.trim().is_empty() {
                cfg.listen = listen;
            }
        }
        if let Ok(data_dir) = std::env::var("JOT_DATA_DIR") {
            if !data_dir.trim().is_empty() {
                cfg.data_dir = PathBuf::from(data_dir);
            }
        }
        if let Ok(ttl) = std::env::var("JOT_SESSION_TTL_DAYS") {
            if let Ok(parsed) = ttl.parse::<u64>() {
                cfg.session_ttl_days = parsed.max(1);
            }
        }
        if let Ok(max_mb) = std::env::var("JOT_MAX_BODY_MB") {
            if let Ok(parsed) = max_mb.parse::<usize>() {
                cfg.max_body_mb = parsed.max(1);
            }
        }
        if let Ok(cors) = std::env::var("JOT_CORS_ORIGIN") {
            if !cors.trim().is_empty() {
                cfg.cors_origin = Some(cors);
            }
        }

        Ok(cfg)
    }

    pub fn db_path(&self) -> PathBuf {
        self.data_dir.join("jot-server.db")
    }

    pub fn blobs_dir(&self) -> PathBuf {
        self.data_dir.join("blobs")
    }
}
