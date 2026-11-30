#ifndef APP_SERVICES_SALE_TAXES_HPP
#define APP_SERVICES_SALE_TAXES_HPP

#include <cstdint>
#include <string>
#include <vector>
#include "app/contracts/shift_service.hpp"
#include "app/contracts/tax_service.hpp"
#include "app/storage/sqlite_database.hpp"

namespace app::services {

// B22: lecturas internas sin comprobar permisos. Las usan la venta (dentro de su transacción), el corte y los datos
// para facturar, que ya comprobaron el permiso.

contracts::FiscalDataDto read_fiscal_data(storage::SqliteDatabase& db);

// Instantánea de impuesto de un concepto de `amount` centavos (impuesto incluido).
struct TaxSnapshot {
    bool has_tax{false};
    std::string name;
    std::int64_t rate_bp{0};
    std::int64_t base{0};
    std::int64_t tax{0};
    std::string product_key;
    std::string unit_key;
};

// Impuesto vigente del producto: el propio o, si no tiene, el de su categoría. Las claves se toman del producto.
// Devuelve "" si salió bien (con o sin impuesto) o el mensaje de error.
std::string snapshot_product_tax(storage::SqliteDatabase& db, const std::string& product_id, std::int64_t amount, TaxSnapshot& out);
// Impuesto y claves configurados para el cargo por tarjeta.
std::string snapshot_surcharge_tax(storage::SqliteDatabase& db, std::int64_t amount, TaxSnapshot& out);

// Impuestos de un turno: de sus ventas y, aparte, de los reembolsos hechos durante el turno.
struct ShiftTaxTotals {
    std::vector<contracts::ShiftTaxRowDto> rows;   // de la tasa mayor a la menor
    std::int64_t untaxed_sales{0};
    std::int64_t untaxed_refunds{0};
};
std::string compute_shift_taxes(storage::SqliteDatabase& db, const std::string& shift_id, ShiftTaxTotals& out);

} // namespace app::services

#endif // APP_SERVICES_SALE_TAXES_HPP
