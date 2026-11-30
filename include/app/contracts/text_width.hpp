#ifndef APP_CONTRACTS_TEXT_WIDTH_HPP
#define APP_CONTRACTS_TEXT_WIDTH_HPP

#include <cstddef>
#include <cstdint>
#include <string>

namespace app::contracts {

// B22b: texto de cualquier escritura. Las tablas se generan con tools/gen_unicode_tables.py.

// Letra, número o marca combinante de cualquier escritura (categorías Unicode L*, N* y M*).
bool is_unicode_letter_number_or_mark(std::uint32_t code_point);

// Columnas que ocupa un carácter en un ticket de ancho fijo: 0 las marcas que no avanzan y los caracteres de formato;
// 2 los anchos East Asian «Wide» y «Fullwidth» (chino, japonés, coreano, formas de ancho completo); 1 los demás.
int code_point_columns(std::uint32_t code_point);

// Lee el punto de código UTF-8 que empieza en `pos` y devuelve cuántos bytes ocupa. Un byte de continuación suelto
// cuenta como 1 byte y 0 columnas (code_point = 0); una secuencia cortada, como U+FFFD.
std::size_t next_code_point(const std::string& utf8, std::size_t pos, std::uint32_t& code_point);

// Columnas de un texto UTF-8 completo.
std::size_t display_columns(const std::string& utf8);

// Si el texto tiene letras que se escriben de derecha a izquierda (hebreo, árabe, siríaco...), le añade al final la
// marca invisible U+200E para que lo que sigue (tasas e importes) no cambie de lugar. Si no, lo devuelve igual.
std::string keep_left_to_right(const std::string& utf8);

} // namespace app::contracts

#endif // APP_CONTRACTS_TEXT_WIDTH_HPP
