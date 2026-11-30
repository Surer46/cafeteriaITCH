-- Migración 027 (B22): impuestos configurables y datos para facturar. Nada es específico de un país ni de un
-- proveedor: lo que cambia por país es configuración del negocio. Los precios siguen con el impuesto incluido.
-- Todo es aditivo; las ventas anteriores quedan sin desglose (columnas NULL o vacías) y no se inventa ningún impuesto.
-- 1. business_fiscal: identidad fiscal del negocio (una fila; todo vacío = sin datos fiscales).
-- 2. taxes y category_tax_defaults: impuestos definidos por el negocio y el de cada categoría por omisión.
-- 3. products: impuesto propio (NULL = el de su categoría) y claves fiscales opcionales en texto libre.
-- 4. payment_settings: impuesto y claves del cargo por tarjeta.
-- 5. sales / sale_items: instantánea del emisor y del desglose; refund_items: base e impuesto devueltos.
-- 6. shifts / shift_tax_snapshot: impuestos de la instantánea del corte.
-- Se aplica una sola vez (schema_migrations).

CREATE TABLE IF NOT EXISTS business_fiscal (
    id INTEGER PRIMARY KEY CHECK (id = 1),
    tax_id_label TEXT NOT NULL DEFAULT '',
    tax_id TEXT NOT NULL DEFAULT '',
    legal_name TEXT NOT NULL DEFAULT '',
    tax_regime TEXT NOT NULL DEFAULT '',
    address TEXT NOT NULL DEFAULT '',
    postal_code TEXT NOT NULL DEFAULT '',
    updated_at TEXT NOT NULL DEFAULT '',
    updated_by TEXT NOT NULL DEFAULT ''
);
INSERT OR IGNORE INTO business_fiscal (id) VALUES (1);

CREATE TABLE IF NOT EXISTS taxes (
    id TEXT PRIMARY KEY,
    name TEXT NOT NULL,
    rate_bp INTEGER NOT NULL CHECK (rate_bp >= 0 AND rate_bp <= 10000),
    is_active INTEGER NOT NULL DEFAULT 1 CHECK (is_active IN (0, 1)),
    created_at TEXT NOT NULL,
    updated_at TEXT NOT NULL,
    UNIQUE (name, rate_bp)
);

CREATE TABLE IF NOT EXISTS category_tax_defaults (
    category TEXT PRIMARY KEY,
    tax_id TEXT NOT NULL REFERENCES taxes(id)
);

ALTER TABLE products ADD COLUMN tax_id TEXT REFERENCES taxes(id);
ALTER TABLE products ADD COLUMN tax_product_key TEXT NOT NULL DEFAULT '';
ALTER TABLE products ADD COLUMN tax_unit_key TEXT NOT NULL DEFAULT '';

ALTER TABLE payment_settings ADD COLUMN surcharge_tax_id TEXT REFERENCES taxes(id);
ALTER TABLE payment_settings ADD COLUMN surcharge_product_key TEXT NOT NULL DEFAULT '';
ALTER TABLE payment_settings ADD COLUMN surcharge_unit_key TEXT NOT NULL DEFAULT '';

-- Instantánea del emisor de cada venta (vacía = la venta no guardó emisor).
ALTER TABLE sales ADD COLUMN issuer_tax_id_label TEXT NOT NULL DEFAULT '';
ALTER TABLE sales ADD COLUMN issuer_tax_id TEXT NOT NULL DEFAULT '';
ALTER TABLE sales ADD COLUMN issuer_legal_name TEXT NOT NULL DEFAULT '';
ALTER TABLE sales ADD COLUMN issuer_tax_regime TEXT NOT NULL DEFAULT '';
ALTER TABLE sales ADD COLUMN issuer_address TEXT NOT NULL DEFAULT '';
ALTER TABLE sales ADD COLUMN issuer_postal_code TEXT NOT NULL DEFAULT '';
-- Desglose del cargo por tarjeta (tax_rate_bp NULL = sin desglose).
ALTER TABLE sales ADD COLUMN surcharge_tax_name TEXT NOT NULL DEFAULT '';
ALTER TABLE sales ADD COLUMN surcharge_tax_rate_bp INTEGER;
ALTER TABLE sales ADD COLUMN surcharge_tax_base_cents INTEGER;
ALTER TABLE sales ADD COLUMN surcharge_tax_cents INTEGER;
ALTER TABLE sales ADD COLUMN surcharge_product_key TEXT NOT NULL DEFAULT '';
ALTER TABLE sales ADD COLUMN surcharge_unit_key TEXT NOT NULL DEFAULT '';

-- Desglose de cada línea: base + impuesto = subtotal - descuento (tax_rate_bp NULL = sin desglose).
ALTER TABLE sale_items ADD COLUMN tax_name TEXT NOT NULL DEFAULT '';
ALTER TABLE sale_items ADD COLUMN tax_rate_bp INTEGER;
ALTER TABLE sale_items ADD COLUMN tax_base_cents INTEGER;
ALTER TABLE sale_items ADD COLUMN tax_cents INTEGER;
ALTER TABLE sale_items ADD COLUMN tax_product_key TEXT NOT NULL DEFAULT '';
ALTER TABLE sale_items ADD COLUMN tax_unit_key TEXT NOT NULL DEFAULT '';

ALTER TABLE refund_items ADD COLUMN tax_base_cents INTEGER;
ALTER TABLE refund_items ADD COLUMN tax_cents INTEGER;

ALTER TABLE shifts ADD COLUMN snap_untaxed_cents INTEGER NOT NULL DEFAULT 0;
ALTER TABLE shifts ADD COLUMN snap_untaxed_refunds_cents INTEGER NOT NULL DEFAULT 0;

CREATE TABLE IF NOT EXISTS shift_tax_snapshot (
    shift_id TEXT NOT NULL REFERENCES shifts(id),
    tax_name TEXT NOT NULL,
    rate_bp INTEGER NOT NULL,
    base_cents INTEGER NOT NULL DEFAULT 0,
    tax_cents INTEGER NOT NULL DEFAULT 0,
    refunded_base_cents INTEGER NOT NULL DEFAULT 0,
    refunded_tax_cents INTEGER NOT NULL DEFAULT 0,
    PRIMARY KEY (shift_id, tax_name, rate_bp)
);
