#ifndef APP_CONTRACTS_TEXT_WIDTH_HPP
#define APP_CONTRACTS_TEXT_WIDTH_HPP

#include <cstddef>
#include <cstdint>
#include <string>

namespace app::contracts {

// B22b: texto de cualquier escritura. Las tablas se generan con tools/gen_unicode_tables.py.

// Letra, número o marca combinante de cualquier escritura (categorías Unicode L*, N* y M*).
bool is_unicode_letter_number_or_mark(std::uint32_t code_point);

// Letra o marca que se ve: categorías L* y M* sin Default_Ignorable_Code_Point (sin dígitos).
bool is_unicode_visible_letter_or_mark(std::uint32_t code_point);

// Default_Ignorable_Code_Point de Unicode: caracteres que no se ven (U+00AD, U+034F, rellenos del Hangul, selectores de
// variación, U+2060..U+206F, U+200B..U+200F...).
bool is_default_ignorable(std::uint32_t code_point);

// Escritura (propiedad Script) de un carácter, solo para decidir dónde valen U+200C y U+200D. Devuelve un número
// positivo distinto por escritura admitida; kInheritedScript si la marca hereda la del carácter anterior, y
// kNoJoinerScript en cualquier otro caso. Lista admitida (tools/gen_unicode_tables.py):
//   pedidas: Arabic, Syriac, Nko, Mongolian, Devanagari, Bengali, Gurmukhi, Gujarati, Oriya, Tamil, Telugu, Kannada,
//   Malayalam y Sinhala; de letra enlazada: Adlam, Chorasmian, Hanifi_Rohingya, Mandaic, Manichaean, Old_Uyghur,
//   Phags_Pa, Psalter_Pahlavi y Sogdian; y toda escritura con virama (la lista completa queda en unicode_tables.inc).
constexpr int kNoJoinerScript = 0;
constexpr int kInheritedScript = -1;
int joiner_script(std::uint32_t code_point);

// U+200C (ZWNJ) y U+200D (ZWJ): unificadores invisibles que el persa y las escrituras índicas usan dentro de una palabra.
bool is_zero_width_joiner(std::uint32_t code_point);

// El texto sin los unificadores que tenga al principio (ahí no unen nada).
std::string without_leading_joiners(const std::string& utf8);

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
