#ifndef APP_SERVICES_SALE_TAXES_HPP
#define APP_SERVICES_SALE_TAXES_HPP

#include <cstdint>
#include <map>
#include <string>
#include <vector>
#include "app/contracts/shift_service.hpp"
#include "app/contracts/tax_service.hpp"
#include "app/storage/sqlite_database.hpp"

namespace app::services {

// B22: lecturas internas sin comprobar permisos. Las usan la venta (dentro de su transacción), el corte y los datos
// para facturar, que ya comprobaron el permiso.

contracts::FiscalDataDto read_fiscal_data(storage::SqliteDatabase& db);

// B25: modo de precios vigente (Included si no hay fila).
contracts::PriceTaxMode read_price_tax_mode(storage::SqliteDatabase& db);

// Instantánea de impuesto de un concepto de `amount` centavos (impuesto incluido).
struct TaxSnapshot {
    bool has_tax{false};
    std::string name;
    std::int64_t rate_bp{0};
    std::int64_t base{0};
    std::int64_t tax{0};
    std::int64_t added{0};   // B25: impuesto SUMADO al neto (modo agregado); 0 con el impuesto incluido
    std::string product_key;
    std::string unit_key;
};

// Impuesto vigente del producto: el propio o, si no tiene, el de su categoría. Las claves se toman del producto.
// Con el impuesto incluido (por omisión) `amount` ya lo trae: base + tax = amount. Con precios sin impuesto (B25)
// `amount` es el neto de la línea: base = amount, tax = added = impuesto sumado y el importe de la línea es amount + tax.
// Devuelve "" si salió bien (con o sin impuesto) o el mensaje de error.
std::string snapshot_product_tax(storage::SqliteDatabase& db, const std::string& product_id, std::int64_t amount, TaxSnapshot& out,
                                 contracts::PriceTaxMode mode = contracts::PriceTaxMode::Included);
// B26: tasa efectiva (puntos base) de cada producto de `ids`, con la misma regla de snapshot_product_tax (impuesto del
// producto o, si no tiene, el de su categoría). Los productos sin impuesto no aparecen en el mapa.
std::string product_tax_rates(storage::SqliteDatabase& db, const std::vector<std::string>& ids,
                              std::map<std::string, std::int64_t>& out);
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
