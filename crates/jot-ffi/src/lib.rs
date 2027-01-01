//! C ABI bridge exposing `jot-runtime` to native Qt 6 desktop frontends.

use std::ffi::{c_char, c_void, CStr, CString};
use std::panic::{catch_unwind, AssertUnwindSafe};
use std::ptr;
use std::sync::Arc;

use jot_runtime::{
    is_vault_locked_dir, seal_vault_dir_with_key, unlock_vault_dir, EventSink, JotRuntime,
    RuntimeEvent,
};
use serde_json::{json, Value};
use tokio::runtime::{Builder, Runtime};

pub type JotEventCallback = Option<extern "C" fn(*const c_char, *mut c_void)>;

#[repr(C)]
pub struct JotBytes {
    pub data: *mut u8,
    pub len: usize,
    pub mime: *mut c_char,
    pub filename: *mut c_char,
}

struct CallbackSink {
    cb: JotEventCallback,
    user_data: usize, // stored as usize for Send+Sync; caller guarantees lifetime until jot_engine_close
}

impl EventSink for CallbackSink {
    fn emit(&self, event: RuntimeEvent) {
        let Some(cb) = self.cb else {
            return;
        };
        if let Ok(json_str) = serde_json::to_string(&event) {
            if let Ok(cstr) = CString::new(json_str) {
                cb(cstr.as_ptr(), self.user_data as *mut c_void);
            }
        }
    }
}

pub struct JotEngine {
    rt: Runtime,
    runtime: Arc<JotRuntime>,
}

fn init_tracing_once() {
    static ONCE: std::sync::Once = std::sync::Once::new();
    ONCE.call_once(|| {
        let _ = tracing_subscriber::fmt()
            .with_env_filter(
                tracing_subscriber::EnvFilter::try_from_default_env()
                    .unwrap_or_else(|_| tracing_subscriber::EnvFilter::new("info")),
            )
            .try_init();
    });
}

fn alloc_cstring(s: &str) -> *mut c_char {
    // Replace interior NUL bytes safely so CString::new never panics.
    let sanitized = if s.as_bytes().contains(&0) {
        s.replace('\0', "")
    } else {
        s.to_string()
    };
    CString::new(sanitized)
        .unwrap_or_else(|_| CString::new("").unwrap())
        .into_raw()
}

unsafe fn set_out_error(out_error: *mut *mut c_char, msg: &str) {
    if !out_error.is_null() {
        *out_error = alloc_cstring(msg);
    }
}

unsafe fn read_cstr<'a>(ptr: *const c_char) -> Result<&'a str, String> {
    if ptr.is_null() {
        return Err("null C string pointer".to_string());
    }
    CStr::from_ptr(ptr)
        .to_str()
        .map_err(|e| format!("invalid UTF-8 string: {e}"))
}

/// Opens a JotLite engine at `data_dir_utf8` and starts background services.
///
/// # Safety
/// - `data_dir_utf8` must be a valid NUL-terminated UTF-8 C string.
/// - `user_data` (if used by `event_cb`) must remain valid until `jot_engine_close` returns.
/// - `out_error`, if non-null, must point to writable memory for a `*mut c_char`.
#[no_mangle]
pub unsafe extern "C" fn jot_engine_open(
    data_dir_utf8: *const c_char,
    event_cb: JotEventCallback,
    user_data: *mut c_void,
    out_error: *mut *mut c_char,
) -> *mut JotEngine {
    if !out_error.is_null() {
        *out_error = ptr::null_mut();
    }
    init_tracing_once();

    let res = catch_unwind(AssertUnwindSafe(|| -> Result<JotEngine, String> {
        let data_dir = read_cstr(data_dir_utf8)?;
        let rt = Builder::new_multi_thread()
            .worker_threads(1)
            .max_blocking_threads(4)
            .enable_all()
            .build()
            .map_err(|e| format!("无法初始化异步运行时: {e}"))?;

        let sink: Arc<dyn EventSink> = Arc::new(CallbackSink {
            cb: event_cb,
            user_data: user_data as usize,
        });
        let runtime = Arc::new(JotRuntime::open(data_dir, sink)?);
        let _guard = rt.enter();
        runtime.start_background_services();
        drop(_guard);

        Ok(JotEngine { rt, runtime })
    }));

    match res {
        Ok(Ok(engine)) => Box::into_raw(Box::new(engine)),
        Ok(Err(err)) => {
            set_out_error(out_error, &err);
            ptr::null_mut()
        }
        Err(_) => {
            set_out_error(out_error, "panic in jot_engine_open");
            ptr::null_mut()
        }
    }
}

/// Shuts down background services and frees `engine`.
///
/// # Safety
/// - `engine` must either be null or a valid pointer previously returned by `jot_engine_open`,
///   and must not be used again after this call.
#[no_mangle]
pub unsafe extern "C" fn jot_engine_close(engine: *mut JotEngine) {
    if engine.is_null() {
        return;
    }
    let _ = catch_unwind(AssertUnwindSafe(|| {
        let boxed = Box::from_raw(engine);
        boxed.rt.block_on(boxed.runtime.shutdown());
        let seal_info = boxed.runtime.take_vault_seal_info();
        drop(boxed);
        if let Some((data_dir, key)) = seal_info {
            let _ = seal_vault_dir_with_key(&data_dir, &key);
        }
    }));
}

/// Checks if `data_dir_utf8` requires local startup unlock before calling `jot_engine_open`.
///
/// # Safety
/// - `data_dir_utf8` must be a valid NUL-terminated UTF-8 C string.
#[no_mangle]
pub unsafe extern "C" fn jot_vault_is_locked(data_dir_utf8: *const c_char) -> bool {
    catch_unwind(AssertUnwindSafe(|| {
        read_cstr(data_dir_utf8)
            .map(is_vault_locked_dir)
            .unwrap_or(false)
    }))
    .unwrap_or(false)
}

/// Unlocks local vault encryption at `data_dir_utf8` using `passphrase_utf8`.
///
/// # Safety
/// - `data_dir_utf8` and `passphrase_utf8` must be valid NUL-terminated UTF-8 C strings.
/// - `out_error`, if non-null, must point to writable memory for a `*mut c_char`.
#[no_mangle]
pub unsafe extern "C" fn jot_vault_unlock(
    data_dir_utf8: *const c_char,
    passphrase_utf8: *const c_char,
    out_error: *mut *mut c_char,
) -> bool {
    if !out_error.is_null() {
        *out_error = ptr::null_mut();
    }
    let res = catch_unwind(AssertUnwindSafe(|| -> Result<(), String> {
        let data_dir = read_cstr(data_dir_utf8)?;
        let pass = read_cstr(passphrase_utf8)?;
        unlock_vault_dir(data_dir, pass)
    }));
    match res {
        Ok(Ok(())) => true,
        Ok(Err(e)) => {
            set_out_error(out_error, &e);
            false
        }
        Err(_) => {
            set_out_error(out_error, "panic in jot_vault_unlock");
            false
        }
    }
}

/// Dispatches a JSON-RPC command against `engine` and returns a newly allocated JSON response.
///
/// # Safety
/// - `engine` must be a valid handle returned by `jot_engine_open`.
/// - `method_utf8` must be a valid NUL-terminated UTF-8 string.
/// - `params_json_utf8` may be null or a valid NUL-terminated UTF-8 JSON string.
#[no_mangle]
pub unsafe extern "C" fn jot_engine_call(
    engine: *mut JotEngine,
    method_utf8: *const c_char,
    params_json_utf8: *const c_char,
) -> *mut c_char {
    if engine.is_null() {
        return alloc_cstring(r#"{"error":"engine handle is null"}"#);
    }

    let res = catch_unwind(AssertUnwindSafe(|| -> Result<Value, String> {
        let eng = &*engine;
        let method = read_cstr(method_utf8)?;
        let params: Value = if params_json_utf8.is_null() {
            Value::Null
        } else {
            let raw = read_cstr(params_json_utf8)?;
            if raw.trim().is_empty() {
                Value::Null
            } else {
                serde_json::from_str(raw).map_err(|e| format!("JSON 参数无效: {e}"))?
            }
        };
        eng.rt.block_on(eng.runtime.dispatch_json(method, params))
    }));

    let envelope = match res {
        Ok(Ok(val)) => json!({ "ok": val }),
        Ok(Err(err)) => json!({ "error": err }),
        Err(_) => json!({ "error": "internal Rust panic in jot_engine_call" }),
    };

    alloc_cstring(&envelope.to_string())
}

/// Reads a resource blob directly as raw bytes without JSON/base64 encoding.
///
/// # Safety
/// - `engine` must be a valid handle returned by `jot_engine_open`.
/// - `resource_id_utf8` must be a valid NUL-terminated UTF-8 string.
/// - `out_bytes` must be a valid non-null pointer to writable `JotBytes`.
/// - `out_error`, if non-null, must point to writable memory for a `*mut c_char`.
#[no_mangle]
pub unsafe extern "C" fn jot_engine_read_resource_bytes(
    engine: *mut JotEngine,
    resource_id_utf8: *const c_char,
    out_bytes: *mut JotBytes,
    out_error: *mut *mut c_char,
) -> bool {
    if !out_error.is_null() {
        *out_error = ptr::null_mut();
    }
    if engine.is_null() || out_bytes.is_null() {
        set_out_error(out_error, "null engine or out_bytes pointer");
        return false;
    }

    (*out_bytes).data = ptr::null_mut();
    (*out_bytes).len = 0;
    (*out_bytes).mime = ptr::null_mut();
    (*out_bytes).filename = ptr::null_mut();

    let res = catch_unwind(AssertUnwindSafe(|| {
        let eng = &*engine;
        let rid = read_cstr(resource_id_utf8)?;
        eng.runtime.read_resource_bytes(rid)
    }));

    match res {
        Ok(Ok(Some((mime, filename, data)))) => {
            let mut boxed = data.into_boxed_slice();
            let len = boxed.len();
            let data_ptr = boxed.as_mut_ptr();
            std::mem::forget(boxed);

            (*out_bytes).data = data_ptr;
            (*out_bytes).len = len;
            (*out_bytes).mime = alloc_cstring(&mime);
            (*out_bytes).filename = alloc_cstring(&filename);
            true
        }
        Ok(Ok(None)) => false,
        Ok(Err(err)) => {
            set_out_error(out_error, &err);
            false
        }
        Err(_) => {
            set_out_error(out_error, "panic in jot_engine_read_resource_bytes");
            false
        }
    }
}

/// Frees memory allocated by `jot_engine_read_resource_bytes`.
///
/// # Safety
/// - `bytes` must either be null or point to a `JotBytes` populated by `jot_engine_read_resource_bytes`.
#[no_mangle]
pub unsafe extern "C" fn jot_bytes_free(bytes: *mut JotBytes) {
    if bytes.is_null() {
        return;
    }
    let b = &mut *bytes;
    if !b.data.is_null() && b.len > 0 {
        let _ = Box::from_raw(ptr::slice_from_raw_parts_mut(b.data, b.len));
    }
    b.data = ptr::null_mut();
    b.len = 0;
    jot_string_free(b.mime);
    b.mime = ptr::null_mut();
    jot_string_free(b.filename);
    b.filename = ptr::null_mut();
}

/// Frees a NUL-terminated C string allocated by this library.
///
/// # Safety
/// - `ptr` must either be null or a pointer previously returned by this library.
#[no_mangle]
pub unsafe extern "C" fn jot_string_free(ptr: *mut c_char) {
    if !ptr.is_null() {
        let _ = CString::from_raw(ptr);
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use tempfile::tempdir;

    #[test]
    fn ffi_end_to_end_lifecycle_and_binary_blob() {
        unsafe {
            let dir = tempdir().unwrap();
            let dir_c = CString::new(dir.path().to_str().unwrap()).unwrap();
            let mut err: *mut c_char = ptr::null_mut();
            let engine = jot_engine_open(dir_c.as_ptr(), None, ptr::null_mut(), &mut err);
            assert!(err.is_null(), "unexpected error opening engine");
            assert!(!engine.is_null());

            // Attach binary image bytes via JSON call, then read back via zero-base64 binary FFI.
            let m_attach = CString::new("attach_bytes").unwrap();
            let p_attach =
                CString::new(r#"{"filename":"dot.png","mime":"image/png","bytes":[137,80,78,71]}"#)
                    .unwrap();
            let resp_ptr = jot_engine_call(engine, m_attach.as_ptr(), p_attach.as_ptr());
            let resp_str = CStr::from_ptr(resp_ptr).to_str().unwrap().to_string();
            jot_string_free(resp_ptr);

            let resp_val: Value = serde_json::from_str(&resp_str).unwrap();
            let res_id = resp_val["ok"]["id"].as_str().unwrap().to_string();

            let rid_c = CString::new(res_id).unwrap();
            let mut bytes = JotBytes {
                data: ptr::null_mut(),
                len: 0,
                mime: ptr::null_mut(),
                filename: ptr::null_mut(),
            };
            let ok = jot_engine_read_resource_bytes(engine, rid_c.as_ptr(), &mut bytes, &mut err);
            assert!(ok);
            assert!(err.is_null());
            assert_eq!(bytes.len, 4);
            assert_eq!(CStr::from_ptr(bytes.mime).to_str().unwrap(), "image/png");
            assert_eq!(CStr::from_ptr(bytes.filename).to_str().unwrap(), "dot.png");
            jot_bytes_free(&mut bytes);

            jot_engine_close(engine);
        }
    }
}
