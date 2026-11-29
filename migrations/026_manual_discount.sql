-- Migración 026 (B21): descuento manual autorizado en el cobro.
-- 1. Permiso pos.manual_discount («Hacer descuentos manuales»): solo Dueño (role-owner) por omisión; el Dueño lo asigna
--    desde Roles.
-- 2. carts: el descuento aplicado vive en el carrito hasta cobrar, cancelar o quitarlo. manual_base_net_cents guarda el
--    neto de productos visto por última vez (si lo autorizó otra cuenta y el neto sube, se quita). manual_notice es el
--    aviso que se muestra cuando se quitó solo.
-- 3. sales / sale_items: discount_cents sigue siendo el descuento TOTAL (promociones + manual), y manual_discount_cents
--    es la parte manual incluida en él (así bruto - descuento = neto = pagos y los reembolsos no cambian su regla).
-- 4. shifts: parte manual de los descuentos en la instantánea del corte.
-- 5. authorization_attempts: contador propio de fallos al autorizar (separado del inicio de sesión).
-- Se aplica una sola vez (schema_migrations).

INSERT OR IGNORE INTO permissions (id, description, title, section, sort_order) VALUES
    ('pos.manual_discount',
     'Aplicar o autorizar un descuento manual a la cuenta antes de cobrar, con motivo. Cada descuento queda en la bitácora.',
     'Hacer descuentos manuales',
     'Punto de Venta',
     45);

INSERT OR IGNORE INTO role_permissions (role_id, permission_id) VALUES
    ('role-owner', 'pos.manual_discount');

ALTER TABLE carts ADD COLUMN manual_kind TEXT NOT NULL DEFAULT '' CHECK(manual_kind IN ('', 'AMOUNT', 'PERCENT'));
ALTER TABLE carts ADD COLUMN manual_value INTEGER NOT NULL DEFAULT 0 CHECK(manual_value >= 0);
ALTER TABLE carts ADD COLUMN manual_reason TEXT NOT NULL DEFAULT '';
ALTER TABLE carts ADD COLUMN manual_applied_by TEXT NOT NULL DEFAULT '';
ALTER TABLE carts ADD COLUMN manual_authorized_by TEXT NOT NULL DEFAULT '';
ALTER TABLE carts ADD COLUMN manual_authorized_name TEXT NOT NULL DEFAULT '';
ALTER TABLE carts ADD COLUMN manual_base_net_cents INTEGER NOT NULL DEFAULT 0;
ALTER TABLE carts ADD COLUMN manual_notice TEXT NOT NULL DEFAULT '';

ALTER TABLE sales ADD COLUMN manual_discount_cents INTEGER NOT NULL DEFAULT 0 CHECK(manual_discount_cents >= 0);
ALTER TABLE sales ADD COLUMN manual_discount_kind TEXT NOT NULL DEFAULT '';
ALTER TABLE sales ADD COLUMN manual_discount_value INTEGER NOT NULL DEFAULT 0;
ALTER TABLE sales ADD COLUMN manual_discount_reason TEXT NOT NULL DEFAULT '';
ALTER TABLE sales ADD COLUMN manual_discount_applied_by TEXT NOT NULL DEFAULT '';
ALTER TABLE sales ADD COLUMN manual_discount_authorized_by TEXT NOT NULL DEFAULT '';
ALTER TABLE sales ADD COLUMN manual_discount_authorized_name TEXT NOT NULL DEFAULT '';

ALTER TABLE sale_items ADD COLUMN manual_discount_cents INTEGER NOT NULL DEFAULT 0 CHECK(manual_discount_cents >= 0);

ALTER TABLE shifts ADD COLUMN snap_manual_discount_cents INTEGER NOT NULL DEFAULT 0;

CREATE TABLE IF NOT EXISTS authorization_attempts (
    login_key TEXT PRIMARY KEY,
    failed_count INTEGER NOT NULL CHECK(failed_count >= 0),
    last_failed_ms INTEGER NOT NULL,
    locked_until_ms INTEGER NOT NULL DEFAULT 0
);
