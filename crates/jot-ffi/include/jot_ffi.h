#ifndef JOT_FFI_H
#define JOT_FFI_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct JotEngine JotEngine;

typedef void (*JotEventCallback)(const char *event_json_utf8, void *user_data);

typedef struct JotBytes {
    uint8_t *data;
    size_t len;
    char *mime;
    char *filename;
} JotBytes;

/**
 * Opens a JotLite engine at `data_dir_utf8` and starts background sync + clipper services.
 * On failure returns NULL and writes a newly allocated error string into `*out_error`
 * (free with `jot_string_free`).
 */
JotEngine *jot_engine_open(
    const char *data_dir_utf8,
    JotEventCallback event_cb,
    void *user_data,
    char **out_error
);

/**
 * Shuts down background services and frees the engine handle.
 */
void jot_engine_close(JotEngine *engine);

/**
 * Dispatches a JSON-RPC command against the engine.
 * Always returns a newly allocated UTF-8 JSON string:
 *   {"ok": <json>}  or  {"error": "<message>"}
 * Caller must free the returned string with `jot_string_free`.
 */
char *jot_engine_call(
    JotEngine *engine,
    const char *method_utf8,
    const char *params_json_utf8
);

/**
 * Fast binary attachment fetch without JSON/base64 overhead.
 * Returns true if found (populate `out_bytes`; free with `jot_bytes_free`).
 * Returns false if not found (`*out_error == NULL`) or on error (`*out_error != NULL`).
 */
bool jot_engine_read_resource_bytes(
    JotEngine *engine,
    const char *resource_id_utf8,
    JotBytes *out_bytes,
    char **out_error
);

void jot_bytes_free(JotBytes *bytes);
void jot_string_free(char *ptr);

/**
 * Returns true if `data_dir_utf8` has local startup password lock enabled and is currently locked.
 */
bool jot_vault_is_locked(const char *data_dir_utf8);

/**
 * Verifies `passphrase_utf8` and decrypts `jotlite.db.enc` before calling `jot_engine_open`.
 * Returns true on success; on failure writes error message into `*out_error` (free with `jot_string_free`).
 */
bool jot_vault_unlock(
    const char *data_dir_utf8,
    const char *passphrase_utf8,
    char **out_error
);

#ifdef __cplusplus
}
#endif

#endif /* JOT_FFI_H */
