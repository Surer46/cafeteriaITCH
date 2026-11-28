#ifndef APP_DOMAIN_QUANTITY_FORMAT_HPP
#define APP_DOMAIN_QUANTITY_FORMAT_HPP

#include <cstdint>
#include <string>
#include "app/contracts/result.hpp"

namespace app::domain {

// B19: formato legible de una cantidad en unidad base (mg, ml o pz) para pantallas y comprobantes.
// Solo enteros: nada de float ni double. La dimensión es "MASS", "VOLUME" o "COUNT" (otro valor se trata como piezas).
// Reglas comunes: la masa pasa de mg/g a kg y el volumen de ml a litros con hasta tres decimales sin ceros finales;
// al pasar de g a kg el redondeo es a milésimas (mitad hacia arriba).
struct QuantityStyle {
    bool small_mass_as_mg;        // true: menos de 1 g se muestra en mg ("500 mg"); false: en gramos ("0.5 g")
    const char* liter_symbol;     // "L" o "l"
    const char* piece_singular;   // "pz" o "pieza"
    const char* piece_plural;     // "pz" o "piezas"
};

// Estilo de la pantalla Ingredientes y de la lista de compras: 500 mg, 2.5 kg, 750 ml, 1.5 L, 3 pz.
extern const QuantityStyle kIngredientQuantityStyle;
// Estilo de la pantalla Existencias: 0.5 g, 2.5 kg, 750 ml, 1.5 l, 1 pieza, 3 piezas.
extern const QuantityStyle kStockQuantityStyle;

std::string format_quantity(std::int64_t amount_base, const std::string& unit_dimension, const QuantityStyle& style);

// B20: inversa de format_quantity. Lee «250 g», «1.5 L», «2 pz», «0,5 kg» y devuelve la cantidad en unidad base
// (mg, ml o pz) de la dimensión indicada. Acepta mg, g, kg para MASS; ml y L (o l) para VOLUME; pz, pieza y piezas
// para COUNT; coma o punto decimal. Rechaza vacío, signo negativo, unidad desconocida o de otra dimensión, más
// decimales de los que admite la unidad base y desbordamientos. Solo enteros.
contracts::Result<std::int64_t> parse_quantity(const std::string& text, const std::string& unit_dimension);

} // namespace app::domain

#endif // APP_DOMAIN_QUANTITY_FORMAT_HPP
