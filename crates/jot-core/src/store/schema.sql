-- JotLite local client SQLite schema (WAL + FTS5 trigram for CJK & Latin search)

CREATE TABLE IF NOT EXISTS folders (
    id                 TEXT PRIMARY KEY,
    parent_id          TEXT,
    title              TEXT NOT NULL,
    created_time       INTEGER NOT NULL,
    updated_time       INTEGER NOT NULL,
    user_created_time  INTEGER NOT NULL,
    user_updated_time  INTEGER NOT NULL,
    icon               TEXT,
    sort_order         REAL NOT NULL DEFAULT 0.0,
    encryption_applied INTEGER NOT NULL DEFAULT 0,
    deleted_time       INTEGER
);

CREATE INDEX IF NOT EXISTS idx_folders_parent ON folders(parent_id, title);

CREATE TABLE IF NOT EXISTS notes (
    id                   TEXT PRIMARY KEY,
    parent_id            TEXT,
    title                TEXT NOT NULL,
    body                 TEXT NOT NULL,
    created_time         INTEGER NOT NULL,
    updated_time         INTEGER NOT NULL,
    user_created_time    INTEGER NOT NULL,
    user_updated_time    INTEGER NOT NULL,
    is_todo              INTEGER NOT NULL DEFAULT 0,
    todo_due             INTEGER,
    todo_completed       INTEGER,
    is_conflict          INTEGER NOT NULL DEFAULT 0,
    conflict_original_id TEXT,
    source_url           TEXT,
    author               TEXT,
    latitude             REAL,
    longitude            REAL,
    altitude             REAL,
    markup_language      INTEGER NOT NULL DEFAULT 1,
    sort_order           REAL NOT NULL DEFAULT 0.0,
    is_pinned            INTEGER NOT NULL DEFAULT 0,
    encryption_applied   INTEGER NOT NULL DEFAULT 0,
    deleted_time         INTEGER
);

CREATE INDEX IF NOT EXISTS idx_notes_parent ON notes(parent_id, updated_time DESC);
CREATE INDEX IF NOT EXISTS idx_notes_updated ON notes(updated_time DESC);
CREATE INDEX IF NOT EXISTS idx_notes_conflict ON notes(is_conflict);

CREATE TABLE IF NOT EXISTS tags (
    id                 TEXT PRIMARY KEY,
    title              TEXT NOT NULL,
    created_time       INTEGER NOT NULL,
    updated_time       INTEGER NOT NULL,
    user_created_time  INTEGER NOT NULL,
    user_updated_time  INTEGER NOT NULL,
    encryption_applied INTEGER NOT NULL DEFAULT 0
);

CREATE TABLE IF NOT EXISTS note_tags (
    id                 TEXT PRIMARY KEY,
    note_id            TEXT NOT NULL,
    tag_id             TEXT NOT NULL,
    created_time       INTEGER NOT NULL,
    updated_time       INTEGER NOT NULL,
    encryption_applied INTEGER NOT NULL DEFAULT 0
);

CREATE INDEX IF NOT EXISTS idx_note_tags_note ON note_tags(note_id);
CREATE INDEX IF NOT EXISTS idx_note_tags_tag ON note_tags(tag_id);

CREATE TABLE IF NOT EXISTS resources (
    id                 TEXT PRIMARY KEY,
    title              TEXT NOT NULL,
    mime               TEXT NOT NULL,
    filename           TEXT NOT NULL,
    file_extension     TEXT NOT NULL,
    size               INTEGER NOT NULL,
    sha256             TEXT,
    created_time       INTEGER NOT NULL,
    updated_time       INTEGER NOT NULL,
    user_created_time  INTEGER NOT NULL,
    user_updated_time  INTEGER NOT NULL,
    encryption_applied INTEGER NOT NULL DEFAULT 0,
    blob_updated_time  INTEGER
);

CREATE TABLE IF NOT EXISTS sync_state (
    item_id         TEXT PRIMARY KEY,
    item_type       INTEGER NOT NULL,
    rev             INTEGER NOT NULL DEFAULT 0,
    dirty           INTEGER NOT NULL DEFAULT 1,
    deleted_locally INTEGER NOT NULL DEFAULT 0
);

CREATE INDEX IF NOT EXISTS idx_sync_state_dirty ON sync_state(dirty);

CREATE TABLE IF NOT EXISTS kv (
    key   TEXT PRIMARY KEY,
    value TEXT NOT NULL
);

CREATE TABLE IF NOT EXISTS revisions (
    id                 TEXT PRIMARY KEY,
    item_type          INTEGER NOT NULL,
    item_id            TEXT NOT NULL,
    title              TEXT NOT NULL,
    body               TEXT NOT NULL,
    created_time       INTEGER NOT NULL,
    updated_time       INTEGER NOT NULL,
    encryption_applied INTEGER NOT NULL DEFAULT 0
);

CREATE INDEX IF NOT EXISTS idx_revisions_item ON revisions(item_id, created_time DESC);

CREATE TABLE IF NOT EXISTS master_keys (
    id                 TEXT PRIMARY KEY,
    created_time       INTEGER NOT NULL,
    updated_time       INTEGER NOT NULL,
    source_application TEXT NOT NULL,
    encryption_method  INTEGER NOT NULL,
    checksum           TEXT NOT NULL,
    content            TEXT NOT NULL
);

-- Contentless FTS5 virtual table with trigram tokenizer for substring + CJK full-text search.
-- Indexes inline-stripped text via `jot_plain()` without duplicating note bodies on disk.
CREATE VIRTUAL TABLE IF NOT EXISTS notes_fts USING fts5(
    title,
    body,
    content='',
    contentless_delete=1,
    tokenize='trigram'
);

CREATE TRIGGER IF NOT EXISTS notes_ai AFTER INSERT ON notes BEGIN
    INSERT INTO notes_fts(rowid, title, body) VALUES (new.rowid, jot_plain(new.title), jot_plain(new.body));
END;

CREATE TRIGGER IF NOT EXISTS notes_ad AFTER DELETE ON notes BEGIN
    DELETE FROM notes_fts WHERE rowid = old.rowid;
END;

CREATE TRIGGER IF NOT EXISTS notes_au AFTER UPDATE OF title, body ON notes BEGIN
    DELETE FROM notes_fts WHERE rowid = old.rowid;
    INSERT INTO notes_fts(rowid, title, body) VALUES (new.rowid, jot_plain(new.title), jot_plain(new.body));
END;
