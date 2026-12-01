#ifndef APP_SERVICES_FISCAL_TEXT_HPP
#define APP_SERVICES_FISCAL_TEXT_HPP

#include <cstddef>
#include <string>

// B22/B22b: la validación de los textos fiscales, compartida por el servicio de impuestos y la importación CSV (B23).
namespace app::services {

constexpr std::size_t kMaxTaxKeyChars = 20;   // claves de producto y de unidad
constexpr std::size_t kMaxEmailChars = 254;

// Texto libre: longitud en caracteres (puntos de código), sin controles, separadores ni caracteres que no se ven
// (Default_Ignorable_Code_Point), salvo los unificadores U+200C y U+200D entre dos letras de una escritura que los usa.
// `extra` limita además a letras, números y marcas combinantes de cualquier escritura, más esos signos.
// Devuelve el motivo del rechazo («<what> ...») o vacío si es válido.
std::string check_fiscal_text(const std::string& value, const char* what, std::size_t min, std::size_t max,
                              const char* extra = nullptr);

// B24: correo con reglas mínimas, sin listas de dominios ni comprobación en red. Vacío es válido. Además de lo que
// rechaza check_fiscal_text: sin espacios ni `, ; < > "`, exactamente un «@» con algo antes, y un dominio con al menos
// un punto que no empiece ni termine con punto ni tenga dos seguidos. El motivo nunca repite el valor.
std::string check_email(const std::string& value);

} // namespace app::services

#endif // APP_SERVICES_FISCAL_TEXT_HPP
