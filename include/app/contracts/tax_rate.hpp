#ifndef APP_CONTRACTS_TAX_RATE_HPP
#define APP_CONTRACTS_TAX_RATE_HPP

#include <cstdint>
#include <string>
#include "app/contracts/text_width.hpp"

namespace app::contracts {

// B22: las tasas se guardan en puntos base (1 % = 100; 0 a 10000) y se escriben igual en todas partes, sin redondear.

// 1600 -> «16 %», 1050 -> «10.5 %», 825 -> «8.25 %», 0 -> «0 %».
inline std::string format_tax_rate(std::int64_t rate_bp) {
    std::string out = std::to_string(rate_bp / 100);
    const std::int64_t frac = rate_bp % 100;
    if (frac != 0) {
        out += '.';
        out += static_cast<char>('0' + frac / 10);
        if (frac % 10 != 0) out += static_cast<char>('0' + frac % 10);
    }
    return out + " %";
}

// Lee «16», «10.5», «8,25 %». Hasta dos decimales, de 0 a 100. false si no es una tasa válida.
inline bool parse_tax_rate(const std::string& text, std::int64_t& out_bp) {
    std::size_t b = 0, e = text.size();
    while (b < e && (text[b] == ' ' || text[b] == '\t')) ++b;
    while (e > b && (text[e - 1] == ' ' || text[e - 1] == '\t')) --e;
    if (e > b && text[e - 1] == '%') {
        --e;
        while (e > b && text[e - 1] == ' ') --e;
    }
    std::int64_t whole = 0, frac = 0;
    int whole_digits = 0, frac_digits = 0;
    bool point = false;
    for (std::size_t i = b; i < e; ++i) {
        const char c = text[i];
        if (c >= '0' && c <= '9') {
            if (point) {
                if (++frac_digits > 2) return false;
                frac = frac * 10 + (c - '0');
            } else {
                if (++whole_digits > 3) return false;
                whole = whole * 10 + (c - '0');
            }
        } else if ((c == '.' || c == ',') && !point && whole_digits > 0) {
            point = true;
        } else {
            return false;
        }
    }
    if (whole_digits == 0 || (point && frac_digits == 0)) return false;
    if (frac_digits == 1) frac *= 10;
    const std::int64_t bp = whole * 100 + frac;
    if (bp > 10000) return false;
    out_bp = bp;
    return true;
}

// «IVA 16 %»
// Con un nombre de derecha a izquierda, la tasa se queda a su derecha.
inline std::string tax_label(const std::string& name, std::int64_t rate_bp) {
    return keep_left_to_right(name) + " " + format_tax_rate(rate_bp);
}

} // namespace app::contracts

#endif // APP_CONTRACTS_TAX_RATE_HPP
