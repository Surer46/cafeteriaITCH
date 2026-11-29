#ifndef APP_DOMAIN_MANUAL_DISCOUNT_HPP
#define APP_DOMAIN_MANUAL_DISCOUNT_HPP

#include <cstdint>
#include <string>
#include <vector>

// B21: cálculo del descuento manual de la cuenta. Solo enteros.
namespace app::domain {

constexpr std::int64_t kManualPercentMin = 1;       // 0.01 %
constexpr std::int64_t kManualPercentMax = 10000;   // 100 %

// Importe de un porcentaje (en centésimas de punto) sobre el neto, redondeo mitad arriba una sola vez.
std::int64_t manual_percent_amount(std::int64_t net_cents, std::int64_t percent_hundredths);

// Reparte `discount` entre las líneas en proporción a su neto: cada una floor(discount * neto / total) y el residuo a
// la última línea con neto mayor que 0; si no le cabe, el sobrante pasa a la anterior. La suma es exactamente
// `discount` y ninguna línea recibe más que su neto. Requiere 0 <= discount <= suma de netos (netos >= 0).
std::vector<std::int64_t> distribute_discount(const std::vector<std::int64_t>& net_cents, std::int64_t discount);

// Lee un porcentaje escrito («10», «12.5», «0,01») con hasta dos decimales y devuelve centésimas de punto.
// false si no es un número válido o está fuera de 0.01 % a 100 %.
bool parse_percent_hundredths(const std::string& text, std::int64_t& out);

} // namespace app::domain

#endif // APP_DOMAIN_MANUAL_DISCOUNT_HPP
