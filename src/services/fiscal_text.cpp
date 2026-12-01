#include "app/services/fiscal_text.hpp"

#include <cstdint>
#include <vector>
#include "app/contracts/text_width.hpp"

namespace app::services {

namespace {

// Puntos de código de un texto UTF-8; false si la codificación no es válida.
bool decode_utf8(const std::string& s, std::vector<std::uint32_t>& out) {
    out.clear();
    for (std::size_t i = 0; i < s.size();) {
        const unsigned char c = static_cast<unsigned char>(s[i]);
        int extra = 0;
        std::uint32_t cp = 0, min = 0;
        if (c < 0x80) { cp = c; }
        else if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; extra = 1; min = 0x80; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; extra = 2; min = 0x800; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; extra = 3; min = 0x10000; }
        else return false;
        if (i + static_cast<std::size_t>(extra) >= s.size()) return false;
        for (int k = 1; k <= extra; ++k) {
            const unsigned char n = static_cast<unsigned char>(s[i + static_cast<std::size_t>(k)]);
            if ((n & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (n & 0x3F);
        }
        if (cp < min || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
        out.push_back(cp);
        i += static_cast<std::size_t>(extra) + 1;
    }
    return true;
}

bool is_control(std::uint32_t cp) { return cp < 0x20 || (cp >= 0x7F && cp <= 0x9F); }

// Espacios de cualquier escritura (categoría Unicode Zs).
bool is_space(std::uint32_t cp) {
    return cp == 0x20 || cp == 0xA0 || cp == 0x1680 || (cp >= 0x2000 && cp <= 0x200A) || cp == 0x202F || cp == 0x205F || cp == 0x3000;
}

// Separadores y marcas de dirección invisibles: engañan a quien lee (dos textos distintos se ven iguales). Casi todos
// son además Default_Ignorable_Code_Point; U+2028 no lo es. El rango U+200B..U+200F incluye los unificadores U+200C y
// U+200D, que check_fiscal_text admite únicamente donde dice joins_letters.
bool is_invisible_separator(std::uint32_t cp) {
    return (cp >= 0x200B && cp <= 0x200F) || (cp >= 0x2028 && cp <= 0x202E) || (cp >= 0x2066 && cp <= 0x2069) || cp == 0xFEFF;
}

// Un unificador vale solo entre dos letras o marcas visibles de la misma escritura, y solo en las escrituras que lo usan
// (contracts::joiner_script): ni al inicio, ni al final, ni junto a otro invisible, un dígito, un espacio o un signo.
// Una marca heredada antes del unificador (por ejemplo la hamza árabe U+0654) toma la escritura de su letra.
bool joins_letters(const std::vector<std::uint32_t>& cps, std::size_t i) {
    if (i == 0 || i + 1 >= cps.size() || !contracts::is_unicode_visible_letter_or_mark(cps[i - 1]) ||
        !contracts::is_unicode_visible_letter_or_mark(cps[i + 1])) {
        return false;
    }
    std::size_t left = i - 1;
    while (left > 0 && contracts::joiner_script(cps[left]) == contracts::kInheritedScript &&
           contracts::is_unicode_visible_letter_or_mark(cps[left - 1])) {
        --left;
    }
    const int script = contracts::joiner_script(cps[left]);
    return script > 0 && script == contracts::joiner_script(cps[i + 1]);
}

} // namespace

// Texto libre: longitud en caracteres (puntos de código), sin controles, separadores ni caracteres que no se ven
// (Default_Ignorable_Code_Point), salvo los unificadores bien colocados. `extra` limita además a letras, números y
// marcas combinantes de cualquier escritura, más esos signos.
std::string check_fiscal_text(const std::string& value, const char* what, std::size_t min, std::size_t max, const char* extra) {
    std::vector<std::uint32_t> cps;
    if (!decode_utf8(value, cps)) return std::string(what) + " tiene caracteres no válidos.";
    for (std::size_t i = 0; i < cps.size(); ++i) {
        const std::uint32_t cp = cps[i];
        bool ok = false;
        if (contracts::is_zero_width_joiner(cp)) {
            ok = joins_letters(cps, i);
        } else {
            ok = !is_control(cp) && !is_invisible_separator(cp) && !contracts::is_default_ignorable(cp);
            if (ok && extra) {
                ok = contracts::is_unicode_letter_number_or_mark(cp);
                for (const char* p = extra; !ok && *p; ++p) ok = cp == static_cast<unsigned char>(*p);
            }
        }
        if (!ok) return std::string(what) + " tiene caracteres no permitidos.";
    }
    if (cps.size() < min || cps.size() > max) {
        return std::string(what) + (min > 0 ? " debe tener de " + std::to_string(min) + " a " + std::to_string(max) + " caracteres."
                                            : " admite hasta " + std::to_string(max) + " caracteres.");
    }
    return "";
}

std::string check_email(const std::string& value) {
    const std::string bad = check_fiscal_text(value, "El correo", 0, kMaxEmailChars);
    if (!bad.empty() || value.empty()) return bad;
    const std::string invalid = "El correo no es válido: escríbalo como nombre@dominio.com, sin espacios.";
    std::vector<std::uint32_t> cps;
    decode_utf8(value, cps);
    for (std::uint32_t cp : cps) {
        if (is_space(cp) || cp == ',' || cp == ';' || cp == '<' || cp == '>' || cp == '"') return invalid;
    }
    const std::size_t at = value.find('@');
    if (at == std::string::npos || at == 0 || value.find('@', at + 1) != std::string::npos) return invalid;
    const std::string domain = value.substr(at + 1);
    if (domain.empty() || domain.front() == '.' || domain.back() == '.' || domain.find('.') == std::string::npos ||
        domain.find("..") != std::string::npos) {
        return invalid;
    }
    return "";
}

} // namespace app::services
