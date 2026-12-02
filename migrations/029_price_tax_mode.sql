-- Migración 029 (B25): modo de precios. Por omisión los precios de lista llevan el impuesto incluido (como siempre).
-- Con el modo «agregado» los precios de lista no llevan impuesto y el impuesto se suma al cobrar.
-- Todo es aditivo y NO toca filas existentes: cada columna nueva vale su valor por omisión (ventas anteriores =
-- impuesto incluido, impuesto agregado 0), así que todo lo que se calcula con ellas sale igual que antes.
-- 1. tax_settings: el modo vigente (una sola fila, creada aquí).
-- 2. sales: modo con que se hizo la venta e impuesto agregado total; sale_items: impuesto agregado de la línea.
-- 3. shifts: impuesto agregado de la instantánea del corte.
-- Se aplica una sola vez (schema_migrations).

CREATE TABLE IF NOT EXISTS tax_settings (
    id INTEGER PRIMARY KEY CHECK (id = 1),
    price_tax_mode TEXT NOT NULL DEFAULT 'INCLUDED' CHECK (price_tax_mode IN ('INCLUDED', 'ADDED')),
    updated_at TEXT NOT NULL DEFAULT '',
    updated_by TEXT NOT NULL DEFAULT ''
);
INSERT OR IGNORE INTO tax_settings (id) VALUES (1);

ALTER TABLE sales ADD COLUMN price_tax_mode TEXT NOT NULL DEFAULT 'INCLUDED' CHECK (price_tax_mode IN ('INCLUDED', 'ADDED'));
ALTER TABLE sales ADD COLUMN tax_added_cents INTEGER NOT NULL DEFAULT 0 CHECK (tax_added_cents >= 0);
ALTER TABLE sale_items ADD COLUMN tax_added_cents INTEGER NOT NULL DEFAULT 0 CHECK (tax_added_cents >= 0);
ALTER TABLE shifts ADD COLUMN snap_tax_added_cents INTEGER NOT NULL DEFAULT 0;
