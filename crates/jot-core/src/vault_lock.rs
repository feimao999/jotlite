//! Pure-Rust local vault at-rest encryption & startup unlock gate (`jotlite.db.enc`).
//!
//! Uses Argon2id + AES-256-GCM (zero external C/OpenSSL dependencies) to encrypt the local
//! SQLite database file cleanly on exit/lock and atomically decrypt it on startup unlock.

use std::path::{Path, PathBuf};

use aes_gcm::aead::{Aead, KeyInit, Payload};
use aes_gcm::{Aes256Gcm, Key, Nonce};
use argon2::{Algorithm, Argon2, Params, Version};
use base64::engine::general_purpose::STANDARD as B64;
use base64::Engine;
use rand::rngs::OsRng;
use rand::RngCore;
use serde::{Deserialize, Serialize};
use zeroize::Zeroizing;

use crate::{CoreError, CoreResult};

const LOCK_META_FILE: &str = "vault_lock.json";
const DB_PLAIN_FILE: &str = "jotlite.db";
const DB_ENC_FILE: &str = "jotlite.db.enc";
const VAULT_VERIFIER_PLAIN: &[u8] = b"jotlite:vault-lock:v1:ok";
const VAULT_DB_AAD: &[u8] = b"jotlite:vault-db:v1";

const DEFAULT_M_COST_KIB: u32 = 32_768;
const DEFAULT_T_COST: u32 = 3;
const DEFAULT_P_COST: u32 = 1;

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct VaultLockMeta {
    pub enabled: bool,
    pub m_cost: u32,
    pub t_cost: u32,
    pub p_cost: u32,
    pub salt: String,
    pub verifier_nonce: String,
    pub verifier_ct: String,
}

#[derive(Debug, Clone, Serialize, Deserialize)]
pub struct VaultLockStatus {
    pub enabled: bool,
    pub locked: bool,
}

fn meta_path(data_dir: &Path) -> PathBuf {
    data_dir.join(LOCK_META_FILE)
}

fn plain_db_path(data_dir: &Path) -> PathBuf {
    data_dir.join(DB_PLAIN_FILE)
}

fn enc_db_path(data_dir: &Path) -> PathBuf {
    data_dir.join(DB_ENC_FILE)
}

fn derive_vault_key(
    passphrase: &str,
    salt: &[u8],
    m_cost: u32,
    t_cost: u32,
    p_cost: u32,
) -> CoreResult<Zeroizing<[u8; 32]>> {
    let params = Params::new(m_cost, t_cost, p_cost, Some(32))
        .map_err(|e| CoreError::Crypto(format!("invalid vault KDF params: {e}")))?;
    let argon = Argon2::new(Algorithm::Argon2id, Version::V0x13, params);
    let mut out = Zeroizing::new([0u8; 32]);
    argon
        .hash_password_into(passphrase.as_bytes(), salt, &mut *out)
        .map_err(|e| CoreError::Crypto(format!("vault KDF failed: {e}")))?;
    Ok(out)
}

pub fn load_vault_meta(data_dir: &Path) -> Option<VaultLockMeta> {
    let raw = std::fs::read_to_string(meta_path(data_dir)).ok()?;
    serde_json::from_str(&raw).ok()
}

/// Returns whether local startup unlock is required for `data_dir`.
pub fn vault_lock_status(data_dir: &Path) -> VaultLockStatus {
    let Some(meta) = load_vault_meta(data_dir) else {
        return VaultLockStatus {
            enabled: false,
            locked: false,
        };
    };
    if !meta.enabled {
        return VaultLockStatus {
            enabled: false,
            locked: false,
        };
    }
    let locked = enc_db_path(data_dir).exists() || !plain_db_path(data_dir).exists();
    VaultLockStatus {
        enabled: true,
        locked,
    }
}

/// Enables local startup password lock and returns the derived 256-bit key for locking on exit.
pub fn enable_vault_lock(data_dir: &Path, passphrase: &str) -> CoreResult<Zeroizing<[u8; 32]>> {
    if passphrase.len() < 4 {
        return Err(CoreError::InvalidInput("启动口令至少需要 4 位字符".into()));
    }
    std::fs::create_dir_all(data_dir)?;
    let mut salt = [0u8; 16];
    OsRng.fill_bytes(&mut salt);
    let key = derive_vault_key(
        passphrase,
        &salt,
        DEFAULT_M_COST_KIB,
        DEFAULT_T_COST,
        DEFAULT_P_COST,
    )?;

    let mut nonce_bytes = [0u8; 12];
    OsRng.fill_bytes(&mut nonce_bytes);
    let cipher = Aes256Gcm::new(Key::<Aes256Gcm>::from_slice(&*key));
    let ct = cipher
        .encrypt(
            Nonce::from_slice(&nonce_bytes),
            Payload {
                msg: VAULT_VERIFIER_PLAIN,
                aad: b"jotlite:vault-verifier:v1",
            },
        )
        .map_err(|_| CoreError::Crypto("failed to create vault verifier".into()))?;

    let meta = VaultLockMeta {
        enabled: true,
        m_cost: DEFAULT_M_COST_KIB,
        t_cost: DEFAULT_T_COST,
        p_cost: DEFAULT_P_COST,
        salt: B64.encode(salt),
        verifier_nonce: B64.encode(nonce_bytes),
        verifier_ct: B64.encode(ct),
    };
    let tmp = data_dir.join("vault_lock.json.tmp");
    std::fs::write(&tmp, serde_json::to_vec_pretty(&meta)?)?;
    std::fs::rename(&tmp, meta_path(data_dir))?;
    Ok(key)
}

/// Verifies `passphrase` against `vault_lock.json` and, if `jotlite.db.enc` is present,
/// atomically decrypts it to `jotlite.db`.
pub fn unlock_vault(data_dir: &Path, passphrase: &str) -> CoreResult<Zeroizing<[u8; 32]>> {
    let meta = load_vault_meta(data_dir)
        .ok_or_else(|| CoreError::InvalidInput("本地口令锁未启用".into()))?;
    let salt = B64
        .decode(&meta.salt)
        .map_err(|e| CoreError::Crypto(format!("invalid vault salt: {e}")))?;
    let v_nonce = B64
        .decode(&meta.verifier_nonce)
        .map_err(|e| CoreError::Crypto(format!("invalid verifier nonce: {e}")))?;
    let v_ct = B64
        .decode(&meta.verifier_ct)
        .map_err(|e| CoreError::Crypto(format!("invalid verifier ct: {e}")))?;
    if v_nonce.len() != 12 {
        return Err(CoreError::Crypto("invalid verifier nonce len".into()));
    }

    let key = derive_vault_key(passphrase, &salt, meta.m_cost, meta.t_cost, meta.p_cost)?;
    let cipher = Aes256Gcm::new(Key::<Aes256Gcm>::from_slice(&*key));
    let verified = cipher
        .decrypt(
            Nonce::from_slice(&v_nonce),
            Payload {
                msg: &v_ct,
                aad: b"jotlite:vault-verifier:v1",
            },
        )
        .map_err(|_| CoreError::Crypto("启动口令错误，请重新输入".into()))?;
    if verified != VAULT_VERIFIER_PLAIN {
        return Err(CoreError::Crypto("启动口令校验失败".into()));
    }

    let enc_path = enc_db_path(data_dir);
    let plain_path = plain_db_path(data_dir);
    if enc_path.exists() {
        let blob = std::fs::read(&enc_path)?;
        if blob.len() < 16 || &blob[..4] != b"JOTV" {
            return Err(CoreError::Crypto("加密数据库文件头损坏".into()));
        }
        let nonce = &blob[4..16];
        let ct = &blob[16..];
        let plain_bytes = cipher
            .decrypt(
                Nonce::from_slice(nonce),
                Payload {
                    msg: ct,
                    aad: VAULT_DB_AAD,
                },
            )
            .map_err(|_| CoreError::Crypto("解密本地数据库失败（数据可能已损坏）".into()))?;
        let tmp = data_dir.join("jotlite.db.unlock.tmp");
        std::fs::write(&tmp, &plain_bytes)?;
        // Remove stale WAL/SHM before atomic swap
        let _ = std::fs::remove_file(data_dir.join("jotlite.db-wal"));
        let _ = std::fs::remove_file(data_dir.join("jotlite.db-shm"));
        std::fs::rename(&tmp, &plain_path)?;
        // Remove the sealed file once plaintext DB is atomically in place so a crash
        // can never overwrite newer edits with an older encrypted snapshot.
        let _ = std::fs::remove_file(&enc_path);
    }

    Ok(key)
}

/// Atomically encrypts `jotlite.db` into `jotlite.db.enc` and removes the plaintext SQLite files.
/// Caller MUST close/checkpoint SQLite before calling this.
pub fn seal_vault_db(data_dir: &Path, key: &[u8; 32]) -> CoreResult<()> {
    let plain_path = plain_db_path(data_dir);
    if !plain_path.exists() {
        return Ok(());
    }
    let plain_bytes = std::fs::read(&plain_path)?;
    let mut nonce_bytes = [0u8; 12];
    OsRng.fill_bytes(&mut nonce_bytes);
    let cipher = Aes256Gcm::new(Key::<Aes256Gcm>::from_slice(key));
    let ct = cipher
        .encrypt(
            Nonce::from_slice(&nonce_bytes),
            Payload {
                msg: &plain_bytes,
                aad: VAULT_DB_AAD,
            },
        )
        .map_err(|_| CoreError::Crypto("加密本地数据库失败".into()))?;

    let mut out = Vec::with_capacity(4 + 12 + ct.len());
    out.extend_from_slice(b"JOTV");
    out.extend_from_slice(&nonce_bytes);
    out.extend_from_slice(&ct);

    let tmp = data_dir.join("jotlite.db.enc.tmp");
    std::fs::write(&tmp, &out)?;
    std::fs::rename(&tmp, enc_db_path(data_dir))?;

    let _ = std::fs::remove_file(&plain_path);
    let _ = std::fs::remove_file(data_dir.join("jotlite.db-wal"));
    let _ = std::fs::remove_file(data_dir.join("jotlite.db-shm"));
    Ok(())
}

/// Disables local startup password lock after verifying `passphrase`, removing `vault_lock.json` and `jotlite.db.enc`.
pub fn disable_vault_lock(data_dir: &Path, passphrase: &str) -> CoreResult<()> {
    let _ = unlock_vault(data_dir, passphrase)?;
    let _ = std::fs::remove_file(enc_db_path(data_dir));
    let _ = std::fs::remove_file(meta_path(data_dir));
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn vault_lock_enable_seal_unlock_disable_roundtrip() {
        let dir = std::env::temp_dir().join(format!(
            "jotlite_vault_test_{}",
            jot_model::JotId::new().to_hex()
        ));
        std::fs::create_dir_all(&dir).unwrap();
        let db = plain_db_path(&dir);
        std::fs::write(&db, b"SQLite format 3\0test-payload").unwrap();

        let key = enable_vault_lock(&dir, "secret123").unwrap();
        seal_vault_db(&dir, &key).unwrap();
        assert!(!db.exists());
        assert!(enc_db_path(&dir).exists());
        assert!(vault_lock_status(&dir).locked);

        // Wrong passphrase rejected
        assert!(unlock_vault(&dir, "wrongpass").is_err());

        // Correct passphrase restores exact DB bytes
        let _k2 = unlock_vault(&dir, "secret123").unwrap();
        assert_eq!(
            std::fs::read(&db).unwrap(),
            b"SQLite format 3\0test-payload"
        );

        disable_vault_lock(&dir, "secret123").unwrap();
        assert!(!vault_lock_status(&dir).enabled);
        assert!(!enc_db_path(&dir).exists());
        let _ = std::fs::remove_dir_all(&dir);
    }
}
