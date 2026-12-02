#ifndef APP_CONTRACTS_PRICE_TAX_MODE_HPP
#define APP_CONTRACTS_PRICE_TAX_MODE_HPP

namespace app::contracts {

// B25: cómo se capturan los precios de lista. Es una opción del negocio (todos los precios igual).
//  - Included (por omisión): el precio de lista ya trae el impuesto; configurar impuestos no cambia lo que se cobra.
//  - Added: el precio de lista NO trae impuesto; el impuesto se suma al cobrar (precio + impuesto = total).
// Cada venta guarda el modo con que se hizo.
enum class PriceTaxMode { Included, Added };

inline const char* price_tax_mode_code(PriceTaxMode mode) { return mode == PriceTaxMode::Added ? "ADDED" : "INCLUDED"; }
inline const char* price_tax_mode_label(PriceTaxMode mode) {
    return mode == PriceTaxMode::Added ? "precios sin impuesto (el impuesto se suma al cobrar)" : "precios con el impuesto incluido";
}

} // namespace app::contracts

#endif // APP_CONTRACTS_PRICE_TAX_MODE_HPP
