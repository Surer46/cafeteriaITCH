-- Migración 024: backup_files acepta el tipo PRE_IMPORT (copia creada antes de una importación CSV, B20), para que la
-- limpieza la cuente aparte de los respaldos manuales. SQLite no permite modificar una restricción CHECK, así que la
-- tabla se reconstruye como en las migraciones 014 y 016, conservando TODAS las filas (con su rowid, del que depende el
-- orden de la limpieza), todas las columnas, los mismos índices y las mismas restricciones y llaves.
-- Se aplica una sola vez (schema_migrations).

CREATE TABLE backup_files_new (
    id TEXT PRIMARY KEY,
    kind TEXT NOT NULL CHECK(kind IN ('LOCAL', 'PRE_RESTORE', 'PRE_MIGRATION', 'AUTO', 'PRE_IMPORT')),
    path TEXT NOT NULL,
    size_bytes INTEGER NOT NULL CHECK(size_bytes >= 0),
    sha256 TEXT NOT NULL,
    created_at TEXT NOT NULL,
    created_at_utc TEXT NOT NULL,
    status TEXT NOT NULL DEFAULT 'ACTIVE' CHECK(status IN ('ACTIVE', 'DELETED', 'CHANGED', 'SUPERSEDED')),
    status_at TEXT,
    last_error TEXT NOT NULL DEFAULT '',
    destination TEXT NOT NULL DEFAULT 'DATA' CHECK(destination IN ('DATA', 'SECONDARY'))
);

INSERT INTO backup_files_new (rowid, id, kind, path, size_bytes, sha256, created_at, created_at_utc, status, status_at, last_error, destination)
SELECT rowid, id, kind, path, size_bytes, sha256, created_at, created_at_utc, status, status_at, last_error, destination
FROM backup_files
ORDER BY rowid;

DROP TABLE backup_files;
ALTER TABLE backup_files_new RENAME TO backup_files;

CREATE INDEX idx_backup_files_kind_created ON backup_files(kind, status, created_at_utc);
CREATE INDEX idx_backup_files_path ON backup_files(path);
CREATE INDEX idx_backup_files_kind_dest_created ON backup_files(kind, destination, status, created_at_utc);
