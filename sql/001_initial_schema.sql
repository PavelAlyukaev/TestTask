PRAGMA foreign_keys = ON;

CREATE TABLE IF NOT EXISTS scans (
    id              INTEGER PRIMARY KEY,
    root_path       TEXT NOT NULL,
    scanned_at      TEXT NOT NULL
);

CREATE TABLE IF NOT EXISTS scan_directories (
    id              INTEGER PRIMARY KEY,
    scan_id         INTEGER NOT NULL REFERENCES scans(id) ON DELETE CASCADE,
    parent_id       INTEGER REFERENCES scan_directories(id) ON DELETE CASCADE,
    relative_path   TEXT NOT NULL,
    name            TEXT NOT NULL,
    UNIQUE (scan_id, relative_path)
);

CREATE TABLE IF NOT EXISTS scan_files (
    id              INTEGER PRIMARY KEY,
    scan_id         INTEGER NOT NULL REFERENCES scans(id) ON DELETE CASCADE,
    directory_id    INTEGER NOT NULL REFERENCES scan_directories(id) ON DELETE CASCADE,
    relative_path   TEXT NOT NULL,
    name            TEXT NOT NULL,
    size_bytes      INTEGER NOT NULL CHECK (size_bytes >= 0),
    UNIQUE (scan_id, relative_path)
);

CREATE INDEX IF NOT EXISTS idx_scans_scanned_at
    ON scans(scanned_at DESC);
CREATE INDEX IF NOT EXISTS idx_scan_directories_parent
    ON scan_directories(scan_id, parent_id);
CREATE INDEX IF NOT EXISTS idx_scan_files_directory
    ON scan_files(scan_id, directory_id);
