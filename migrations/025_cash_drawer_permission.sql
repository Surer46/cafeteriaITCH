-- Migración 025 (T20): permiso para apertura manual del cajón de dinero y registro de aperturas únicas por folio.
-- 1. Permiso cash.open_drawer («Abrir cajón de dinero»): solo Dueño (role-owner) por omisión; el Dueño lo asigna desde Roles.
-- 2. Tabla cash_drawer_openings: garantiza que cada folio de venta o reembolso solo pueda abrir el cajón una sola vez.
-- Se aplica una sola vez (schema_migrations); permiso y tabla usan OR IGNORE / IF NOT EXISTS.

INSERT OR IGNORE INTO permissions (id, description, title, section, sort_order) VALUES
    ('cash.open_drawer',
     'Abrir manualmente el cajón de dinero conectado a la impresora térmica desde Caja. Cada apertura queda registrada en la bitácora.',
     'Abrir cajón de dinero',
     'Caja y Reportes',
     218);

INSERT OR IGNORE INTO role_permissions (role_id, permission_id) VALUES
    ('role-owner', 'cash.open_drawer');

CREATE TABLE IF NOT EXISTS cash_drawer_openings (
    trigger_kind TEXT NOT NULL CHECK (trigger_kind IN ('SALE', 'REFUND')),
    reference_folio TEXT NOT NULL,
    opened_at TEXT NOT NULL,
    PRIMARY KEY (trigger_kind, reference_folio)
);
