//! End-to-End Encryption (E2EE) using Argon2id KDF + AES-256-GCM authenticated encryption.
//!
//! - Master keys are 256-bit random keys wrapped with a passphrase-derived KEK (Argon2id)
//!   and stored in `MasterKey.content` (synced via `/api/info`).
//! - Item envelopes are encrypted with AES-256-GCM using AAD bound to `(item_id, item_type, master_key_id)`
//!   to prevent cross-item ciphertext substitution.
//! - Binary attachment blobs use a compact framing header (`JOTE` + version + key_id + nonce + ciphertext).

use std::collections::HashMap;

use aes_gcm::aead::{Aead, KeyInit, Payload};
use aes_gcm::{Aes256Gcm, Key, Nonce};
use argon2::{Algorithm, Argon2, Params, Version};
use base64::engine::general_purpose::STANDARD as B64;
use base64::Engine;
use jot_model::{now_ms, ItemEnvelope, ItemType, JotId, MasterKey};
use rand::rngs::OsRng;
use rand::RngCore;
use serde::{Deserialize, Serialize};
use sha2::{Digest, Sha256};
use zeroize::Zeroizing;

use crate::{CoreError, CoreResult};

pub const ENCRYPTION_METHOD_ARGON2ID_AES256GCM: u8 = 1;
const BLOB_MAGIC: &[u8; 4] = b"JOTE";
const BLOB_VERSION: u8 = 1;
const BLOB_HEADER_LEN: usize = 4 + 1 + 16 + 12; // magic + version + uuid(16) + nonce(12) = 33
const GCM_TAG_LEN: usize = 16;

/// OWASP-aligned Argon2id parameters balancing security and low RAM on desktop & mobile.
const DEFAULT_M_COST_KIB: u32 = 32_768; // 32 MiB
const DEFAULT_T_COST: u32 = 3;
const DEFAULT_P_COST: u32 = 1;

#[derive(Debug, Clone, Serialize, Deserialize)]
struct WrappedMasterKeyPayload {
    v: u8,
    kdf: String,
    m_cost: u32,
    t_cost: u32,
    p_cost: u32,
    salt: String,
    nonce: String,
    ciphertext: String,
}

/// In-memory keyring holding unlocked 256-bit master keys (automatically zeroized on drop).
#[derive(Default)]
pub struct KeyRing {
    keys: HashMap<JotId, Zeroizing<[u8; 32]>>,
    active_key_id: Option<JotId>,
}

impl KeyRing {
    pub fn new() -> Self {
        Self::default()
    }

    pub fn insert(&mut self, id: JotId, key: Zeroizing<[u8; 32]>) {
        self.keys.insert(id, key);
    }

    pub fn set_active(&mut self, id: Option<JotId>) {
        self.active_key_id = id;
    }

    pub fn active_key_id(&self) -> Option<JotId> {
        self.active_key_id
    }

    pub fn active_key(&self) -> Option<(JotId, &[u8; 32])> {
        let id = self.active_key_id?;
        let key = self.keys.get(&id)?;
        Some((id, key))
    }

    pub fn get(&self, id: JotId) -> Option<&[u8; 32]> {
        self.keys.get(&id).map(|k| &**k)
    }

    pub fn contains(&self, id: JotId) -> bool {
        self.keys.contains_key(&id)
    }

    pub fn is_empty(&self) -> bool {
        self.keys.is_empty()
    }

    pub fn clear(&mut self) {
        self.keys.clear();
        self.active_key_id = None;
    }
}

/// Generates a new random 256-bit master key and wraps it with `passphrase` via Argon2id + AES-256-GCM.
pub fn create_master_key(passphrase: &str) -> CoreResult<(MasterKey, Zeroizing<[u8; 32]>)> {
    if passphrase.len() < 4 {
        return Err(CoreError::InvalidInput(
            "E2EE passphrase must be at least 4 characters".to_string(),
        ));
    }

    let mut raw_key = Zeroizing::new([0u8; 32]);
    OsRng.fill_bytes(&mut *raw_key);

    let id = JotId::new();
    let content = wrap_raw_key(id, &raw_key, passphrase)?;
    let checksum = key_fingerprint(&raw_key);
    let now = now_ms();

    let mk = MasterKey {
        id,
        created_time: now,
        updated_time: now,
        source_application: "io.github.feimao999.jotlite".to_string(),
        encryption_method: ENCRYPTION_METHOD_ARGON2ID_AES256GCM,
        checksum,
        content,
    };

    Ok((mk, raw_key))
}

/// Unwraps a `MasterKey` using `passphrase` and verifies both the AES-GCM tag and checksum.
pub fn unwrap_master_key(mk: &MasterKey, passphrase: &str) -> CoreResult<Zeroizing<[u8; 32]>> {
    if mk.encryption_method != ENCRYPTION_METHOD_ARGON2ID_AES256GCM {
        return Err(CoreError::Crypto(format!(
            "unsupported master key encryption method {}",
            mk.encryption_method
        )));
    }

    let wrapped: WrappedMasterKeyPayload = serde_json::from_str(&mk.content)
        .map_err(|e| CoreError::Crypto(format!("invalid master key payload: {e}")))?;

    let salt = B64
        .decode(&wrapped.salt)
        .map_err(|e| CoreError::Crypto(format!("invalid salt base64: {e}")))?;
    let nonce_bytes = B64
        .decode(&wrapped.nonce)
        .map_err(|e| CoreError::Crypto(format!("invalid nonce base64: {e}")))?;
    let ciphertext = B64
        .decode(&wrapped.ciphertext)
        .map_err(|e| CoreError::Crypto(format!("invalid ciphertext base64: {e}")))?;

    if nonce_bytes.len() != 12 {
        return Err(CoreError::Crypto("invalid master key nonce length".into()));
    }

    let kek = derive_kek(
        passphrase,
        &salt,
        wrapped.m_cost,
        wrapped.t_cost,
        wrapped.p_cost,
    )?;

    let cipher = Aes256Gcm::new(Key::<Aes256Gcm>::from_slice(&*kek));
    let aad = format!("jotlite:mk:v1:{}", mk.id.to_hex());
    let plain = cipher
        .decrypt(
            Nonce::from_slice(&nonce_bytes),
            Payload {
                msg: &ciphertext,
                aad: aad.as_bytes(),
            },
        )
        .map_err(|_| CoreError::Crypto("主口令错误，无法解密主密钥".to_string()))?;

    if plain.len() != 32 {
        return Err(CoreError::Crypto(
            "decrypted master key has wrong size".into(),
        ));
    }

    let mut raw_key = Zeroizing::new([0u8; 32]);
    raw_key.copy_from_slice(&plain);

    if key_fingerprint(&raw_key) != mk.checksum {
        return Err(CoreError::Crypto("master key checksum mismatch".into()));
    }

    Ok(raw_key)
}

/// Re-wraps an existing `MasterKey` under a new passphrase without needing to re-encrypt items.
pub fn rewrap_master_key(
    mk: &MasterKey,
    old_passphrase: &str,
    new_passphrase: &str,
) -> CoreResult<(MasterKey, Zeroizing<[u8; 32]>)> {
    if new_passphrase.len() < 4 {
        return Err(CoreError::InvalidInput(
            "E2EE passphrase must be at least 4 characters".to_string(),
        ));
    }
    let raw_key = unwrap_master_key(mk, old_passphrase)?;
    let new_content = wrap_raw_key(mk.id, &raw_key, new_passphrase)?;
    let mut updated = mk.clone();
    updated.content = new_content;
    updated.updated_time = now_ms();
    Ok((updated, raw_key))
}

/// Encodes a 256-bit raw master key with a 16-bit SHA-256 checksum into a human-printable
/// grouped uppercase recovery key (`XXXX-XXXX-...`).
pub fn encode_recovery_key(raw_key: &[u8; 32]) -> String {
    let mut hasher = Sha256::new();
    hasher.update(b"jotlite-recovery-v1:");
    hasher.update(raw_key);
    let digest = hasher.finalize();
    let mut payload = [0u8; 34];
    payload[..32].copy_from_slice(raw_key);
    payload[32] = digest[0];
    payload[33] = digest[1];
    let hex_str = hex::encode_upper(payload);
    hex_str
        .as_bytes()
        .chunks(4)
        .map(|c| std::str::from_utf8(c).unwrap_or(""))
        .collect::<Vec<_>>()
        .join("-")
}

/// Decodes and checksum-verifies a recovery key string back into the 256-bit raw master key.
pub fn decode_recovery_key(formatted: &str) -> CoreResult<Zeroizing<[u8; 32]>> {
    let clean: String = formatted
        .chars()
        .filter(|c| c.is_ascii_hexdigit())
        .collect();
    if clean.len() != 68 {
        return Err(CoreError::InvalidInput(
            "恢复密钥格式无效（应包含 68 位十六进制字符）".into(),
        ));
    }
    let bytes =
        hex::decode(&clean).map_err(|_| CoreError::InvalidInput("恢复密钥包含非法字符".into()))?;
    let mut raw = Zeroizing::new([0u8; 32]);
    raw.copy_from_slice(&bytes[..32]);

    let mut hasher = Sha256::new();
    hasher.update(b"jotlite-recovery-v1:");
    hasher.update(*raw);
    let digest = hasher.finalize();
    if bytes[32] != digest[0] || bytes[33] != digest[1] {
        return Err(CoreError::Crypto(
            "恢复密钥校验和错误，请检查是否输入有误".into(),
        ));
    }
    Ok(raw)
}

/// Re-wraps an existing `MasterKey` using a verified raw 256-bit recovery key under `new_passphrase`.
pub fn rewrap_master_key_with_raw(
    mk: &MasterKey,
    raw_key: &Zeroizing<[u8; 32]>,
    new_passphrase: &str,
) -> CoreResult<MasterKey> {
    if new_passphrase.len() < 4 {
        return Err(CoreError::InvalidInput(
            "新主密码至少需要 4 位字符".to_string(),
        ));
    }
    if key_fingerprint(raw_key) != mk.checksum {
        return Err(CoreError::Crypto(
            "恢复密钥与当前端到端加密主密钥不匹配".into(),
        ));
    }
    let new_content = wrap_raw_key(mk.id, raw_key, new_passphrase)?;
    let mut updated = mk.clone();
    updated.content = new_content;
    updated.updated_time = now_ms();
    Ok(updated)
}

/// Encrypts a `Plain` `ItemEnvelope` into an `Encrypted` `ItemEnvelope`.
pub fn encrypt_envelope(
    item_id: JotId,
    envelope: &ItemEnvelope,
    master_key_id: JotId,
    key: &[u8; 32],
) -> CoreResult<ItemEnvelope> {
    let (item_type, data) = match envelope {
        ItemEnvelope::Plain { item_type, data } => (*item_type, data),
        ItemEnvelope::Encrypted { .. } => return Ok(envelope.clone()),
    };

    let plaintext = serde_json::to_vec(data)?;
    let mut nonce_bytes = [0u8; 12];
    OsRng.fill_bytes(&mut nonce_bytes);

    let cipher = Aes256Gcm::new(Key::<Aes256Gcm>::from_slice(key));
    let aad = item_aad(item_id, item_type, master_key_id);
    let ciphertext = cipher
        .encrypt(
            Nonce::from_slice(&nonce_bytes),
            Payload {
                msg: &plaintext,
                aad: aad.as_bytes(),
            },
        )
        .map_err(|_| CoreError::Crypto("failed to encrypt item envelope".into()))?;

    Ok(ItemEnvelope::Encrypted {
        item_type,
        master_key_id,
        nonce: B64.encode(nonce_bytes),
        ciphertext: B64.encode(ciphertext),
    })
}

/// Decrypts an `Encrypted` `ItemEnvelope` into a `Plain` `ItemEnvelope`.
pub fn decrypt_envelope(
    item_id: JotId,
    envelope: &ItemEnvelope,
    keyring: &KeyRing,
) -> CoreResult<ItemEnvelope> {
    let (item_type, master_key_id, nonce_b64, ct_b64) = match envelope {
        ItemEnvelope::Plain { .. } => return Ok(envelope.clone()),
        ItemEnvelope::Encrypted {
            item_type,
            master_key_id,
            nonce,
            ciphertext,
        } => (*item_type, *master_key_id, nonce, ciphertext),
    };

    let key = keyring
        .get(master_key_id)
        .ok_or_else(|| CoreError::E2eeLocked(master_key_id.to_hex()))?;

    let nonce_bytes = B64
        .decode(nonce_b64)
        .map_err(|e| CoreError::Crypto(format!("invalid envelope nonce: {e}")))?;
    let ciphertext = B64
        .decode(ct_b64)
        .map_err(|e| CoreError::Crypto(format!("invalid envelope ciphertext: {e}")))?;
    if nonce_bytes.len() != 12 {
        return Err(CoreError::Crypto("invalid envelope nonce length".into()));
    }

    let cipher = Aes256Gcm::new(Key::<Aes256Gcm>::from_slice(key));
    let aad = item_aad(item_id, item_type, master_key_id);
    let plaintext = cipher
        .decrypt(
            Nonce::from_slice(&nonce_bytes),
            Payload {
                msg: &ciphertext,
                aad: aad.as_bytes(),
            },
        )
        .map_err(|_| CoreError::Crypto(format!("failed to decrypt item {item_id}")))?;

    let data: serde_json::Value = serde_json::from_slice(&plaintext)?;
    Ok(ItemEnvelope::Plain { item_type, data })
}

/// Encrypts binary attachment bytes with the compact `JOTE` binary frame.
pub fn encrypt_blob(
    resource_id: JotId,
    plaintext: &[u8],
    master_key_id: JotId,
    key: &[u8; 32],
) -> CoreResult<Vec<u8>> {
    let mut nonce_bytes = [0u8; 12];
    OsRng.fill_bytes(&mut nonce_bytes);

    let cipher = Aes256Gcm::new(Key::<Aes256Gcm>::from_slice(key));
    let aad = blob_aad(resource_id, master_key_id);
    let ciphertext = cipher
        .encrypt(
            Nonce::from_slice(&nonce_bytes),
            Payload {
                msg: plaintext,
                aad: aad.as_bytes(),
            },
        )
        .map_err(|_| CoreError::Crypto("failed to encrypt resource blob".into()))?;

    let mut framed = Vec::with_capacity(BLOB_HEADER_LEN + ciphertext.len());
    framed.extend_from_slice(BLOB_MAGIC);
    framed.push(BLOB_VERSION);
    framed.extend_from_slice(master_key_id.as_uuid().as_bytes());
    framed.extend_from_slice(&nonce_bytes);
    framed.extend_from_slice(&ciphertext);
    Ok(framed)
}

/// Returns true if `data` carries the `JOTE` v1 encrypted blob framing header.
pub fn is_encrypted_blob(data: &[u8]) -> bool {
    data.len() >= BLOB_HEADER_LEN + GCM_TAG_LEN
        && &data[0..4] == BLOB_MAGIC
        && data[4] == BLOB_VERSION
}

/// Decrypts a `JOTE` v1 framed attachment blob using `keyring`.
pub fn decrypt_blob(resource_id: JotId, data: &[u8], keyring: &KeyRing) -> CoreResult<Vec<u8>> {
    if !is_encrypted_blob(data) {
        return Err(CoreError::Crypto(
            "blob does not have valid JOTE header".into(),
        ));
    }

    let mut id_bytes = [0u8; 16];
    id_bytes.copy_from_slice(&data[5..21]);
    let master_key_id = JotId::from_uuid(uuid::Uuid::from_bytes(id_bytes));
    let nonce_bytes = &data[21..33];
    let ciphertext = &data[33..];

    let key = keyring
        .get(master_key_id)
        .ok_or_else(|| CoreError::E2eeLocked(master_key_id.to_hex()))?;

    let cipher = Aes256Gcm::new(Key::<Aes256Gcm>::from_slice(key));
    let aad = blob_aad(resource_id, master_key_id);
    cipher
        .decrypt(
            Nonce::from_slice(nonce_bytes),
            Payload {
                msg: ciphertext,
                aad: aad.as_bytes(),
            },
        )
        .map_err(|_| CoreError::Crypto(format!("failed to decrypt resource blob {resource_id}")))
}

fn wrap_raw_key(mk_id: JotId, raw_key: &[u8; 32], passphrase: &str) -> CoreResult<String> {
    let mut salt = [0u8; 16];
    let mut nonce_bytes = [0u8; 12];
    OsRng.fill_bytes(&mut salt);
    OsRng.fill_bytes(&mut nonce_bytes);

    let kek = derive_kek(
        passphrase,
        &salt,
        DEFAULT_M_COST_KIB,
        DEFAULT_T_COST,
        DEFAULT_P_COST,
    )?;

    let cipher = Aes256Gcm::new(Key::<Aes256Gcm>::from_slice(&*kek));
    let aad = format!("jotlite:mk:v1:{}", mk_id.to_hex());
    let ciphertext = cipher
        .encrypt(
            Nonce::from_slice(&nonce_bytes),
            Payload {
                msg: raw_key.as_slice(),
                aad: aad.as_bytes(),
            },
        )
        .map_err(|_| CoreError::Crypto("failed to wrap master key".into()))?;

    let payload = WrappedMasterKeyPayload {
        v: 1,
        kdf: "argon2id".to_string(),
        m_cost: DEFAULT_M_COST_KIB,
        t_cost: DEFAULT_T_COST,
        p_cost: DEFAULT_P_COST,
        salt: B64.encode(salt),
        nonce: B64.encode(nonce_bytes),
        ciphertext: B64.encode(ciphertext),
    };
    Ok(serde_json::to_string(&payload)?)
}

fn derive_kek(
    passphrase: &str,
    salt: &[u8],
    m_cost: u32,
    t_cost: u32,
    p_cost: u32,
) -> CoreResult<Zeroizing<[u8; 32]>> {
    let params = Params::new(m_cost, t_cost, p_cost, Some(32))
        .map_err(|e| CoreError::Crypto(format!("invalid Argon2id params: {e}")))?;
    let argon2 = Argon2::new(Algorithm::Argon2id, Version::V0x13, params);
    let mut out = Zeroizing::new([0u8; 32]);
    argon2
        .hash_password_into(passphrase.as_bytes(), salt, &mut *out)
        .map_err(|e| CoreError::Crypto(format!("Argon2id derivation failed: {e}")))?;
    Ok(out)
}

fn key_fingerprint(raw_key: &[u8; 32]) -> String {
    let mut hasher = Sha256::new();
    hasher.update(b"jotlite-mk-fingerprint-v1:");
    hasher.update(raw_key);
    let digest = hex::encode(hasher.finalize());
    digest[..16].to_string()
}

fn item_aad(item_id: JotId, item_type: ItemType, master_key_id: JotId) -> String {
    format!(
        "jotlite:item:v1:{}:{}:{}",
        item_id.to_hex(),
        item_type.as_u8(),
        master_key_id.to_hex()
    )
}

fn blob_aad(resource_id: JotId, master_key_id: JotId) -> String {
    format!(
        "jotlite:blob:v1:{}:{}",
        resource_id.to_hex(),
        master_key_id.to_hex()
    )
}

#[cfg(test)]
mod tests {
    use super::*;
    use jot_model::Note;

    #[test]
    fn master_key_wrap_unwrap_and_passphrase_rotation() {
        let (mk, raw) = create_master_key("correct-horse-battery").unwrap();
        let unwrapped = unwrap_master_key(&mk, "correct-horse-battery").unwrap();
        assert_eq!(*raw, *unwrapped);

        // Wrong passphrase must fail
        assert!(unwrap_master_key(&mk, "wrong-pass").is_err());

        // Rotating passphrase preserves the underlying 256-bit key
        let (rotated, raw2) =
            rewrap_master_key(&mk, "correct-horse-battery", "new-strong-pass").unwrap();
        assert_eq!(*raw, *raw2);
        assert!(unwrap_master_key(&rotated, "correct-horse-battery").is_err());
        let unwrapped2 = unwrap_master_key(&rotated, "new-strong-pass").unwrap();
        assert_eq!(*raw, *unwrapped2);
    }

    #[test]
    fn envelope_and_blob_encryption_block_tampering_and_swapping() {
        let (mk, raw) = create_master_key("e2ee-secret").unwrap();
        let mut ring = KeyRing::new();
        ring.insert(mk.id, raw);
        ring.set_active(Some(mk.id));

        let note = Note::new(None, "机密标题", "敏感内容：密码与财务记录");
        let plain_env = ItemEnvelope::from_note(&note).unwrap();
        let (mk_id, key) = ring.active_key().unwrap();

        let enc_env = encrypt_envelope(note.id, &plain_env, mk_id, key).unwrap();
        let enc_json = serde_json::to_string(&enc_env).unwrap();
        assert!(!enc_json.contains("机密标题"));
        assert!(!enc_json.contains("财务记录"));

        // Decrypt with correct ID succeeds
        let dec_env = decrypt_envelope(note.id, &enc_env, &ring).unwrap();
        assert_eq!(dec_env, plain_env);

        // Swapping ciphertext to a different item ID fails AAD check!
        let other_id = JotId::new();
        assert!(decrypt_envelope(other_id, &enc_env, &ring).is_err());

        // Blob encryption roundtrip + AAD binding
        let res_id = JotId::new();
        let secret_bytes = b"\x89PNG\r\n\x1a\nCONFIDENTIAL_IMAGE_PAYLOAD";
        let enc_blob = encrypt_blob(res_id, secret_bytes, mk_id, key).unwrap();
        assert!(is_encrypted_blob(&enc_blob));
        assert!(!enc_blob.windows(12).any(|w| w == b"CONFIDENTIAL"));

        let dec_blob = decrypt_blob(res_id, &enc_blob, &ring).unwrap();
        assert_eq!(dec_blob, secret_bytes);
        assert!(decrypt_blob(other_id, &enc_blob, &ring).is_err());
    }
}
