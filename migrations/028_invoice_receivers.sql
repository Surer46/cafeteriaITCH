-- Migración 028 (B24): datos del cliente que pide la factura (receptor), opcionales y por venta. Sin reglas de ningún
-- país. Son datos personales: van en una tabla aparte, una fila por venta que se reemplaza al corregir (sin
-- historial) y se puede borrar. Ni la venta ni su instantánea fiscal cambian. Todo es aditivo.
-- Se aplica una sola vez (schema_migrations).

CREATE TABLE IF NOT EXISTS sale_invoice_receivers (
    sale_id TEXT PRIMARY KEY REFERENCES sales(id),
    tax_id_label TEXT NOT NULL,
    tax_id TEXT NOT NULL,
    legal_name TEXT NOT NULL,
    postal_code TEXT NOT NULL DEFAULT '',
    tax_regime TEXT NOT NULL DEFAULT '',
    invoice_use TEXT NOT NULL DEFAULT '',
    email TEXT NOT NULL DEFAULT '',
    created_at TEXT NOT NULL,
    created_by TEXT NOT NULL,
    updated_at TEXT NOT NULL,
    updated_by TEXT NOT NULL
);
