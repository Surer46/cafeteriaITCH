#ifndef APP_DOMAIN_TAX_BREAKDOWN_HPP
#define APP_DOMAIN_TAX_BREAKDOWN_HPP

#include <cstdint>

namespace app::domain {

// B22: desglose de un importe con el impuesto incluido, en centavos enteros.
//   base     = redondeo mitad arriba(total × 10000 / (10000 + tasa))
//   impuesto = total − base            (así base + impuesto = total, siempre)
// total >= 0 y 0 <= rate_bp <= 10000.
struct TaxSplit {
    std::int64_t base{0};
    std::int64_t tax{0};
};
TaxSplit split_included_tax(std::int64_t total_cents, std::int64_t rate_bp);

// B25: impuesto AGREGADO a un neto (precios de lista sin impuesto), en centavos enteros:
//   impuesto = redondeo mitad arriba(neto × tasa / 10000)
// Se calcula por línea, sobre el neto ya con descuentos. 0 si el neto o la tasa no son positivos. Con neto >= 0 y
// 0 <= rate_bp <= 10000 el impuesto nunca pasa del neto; quien suma neto + impuesto revisa el desbordamiento.
std::int64_t added_tax(std::int64_t net_cents, std::int64_t rate_bp);

// Base que corresponde a haber devuelto en total `returned` centavos de una línea de importe `total` y base `base`:
// redondeo mitad arriba(base × returned / total). Con returned = total devuelve la base exacta. Entre dos importes
// devueltos, la diferencia de bases nunca supera la diferencia de importes (el impuesto devuelto no es negativo).
std::int64_t refunded_base_cumulative(std::int64_t base, std::int64_t total, std::int64_t returned);

} // namespace app::domain

#endif // APP_DOMAIN_TAX_BREAKDOWN_HPP
