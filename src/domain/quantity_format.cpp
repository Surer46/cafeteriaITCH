#include "app/domain/quantity_format.hpp"

namespace app::domain {

const QuantityStyle kIngredientQuantityStyle{true, "L", "pz", "pz"};
const QuantityStyle kStockQuantityStyle{false, "l", "pieza", "piezas"};

namespace {

// «whole» y milésimas (0..999) con hasta tres decimales y sin ceros finales: 2 -> "2", 2500 -> "2.5".
std::string scaled(std::uint64_t whole, std::uint64_t millis, const std::string& unit) {
    if (millis == 0) {
        return std::to_string(whole) + " " + unit;
    }
    char frac[3] = {
        static_cast<char>('0' + (millis / 100ULL) % 10ULL),
        static_cast<char>('0' + (millis / 10ULL) % 10ULL),
        static_cast<char>('0' + millis % 10ULL)
    };
    int len = 3;
    while (len > 0 && frac[len - 1] == '0') {
        --len;
    }
    return std::to_string(whole) + "." + std::string(frac, static_cast<std::size_t>(len)) + " " + unit;
}

} // namespace

std::string format_quantity(std::int64_t amount_base, const std::string& unit_dimension, const QuantityStyle& style) {
    const bool negative = amount_base < 0;
    // Magnitud sin desbordar con INT64_MIN.
    const std::uint64_t mag = negative
        ? static_cast<std::uint64_t>(-(amount_base + 1)) + 1ULL
        : static_cast<std::uint64_t>(amount_base);
    const std::string prefix = negative ? "-" : "";

    if (unit_dimension == "MASS") {
        if (style.small_mass_as_mg && mag < 1000ULL) {
            return prefix + std::to_string(mag) + " mg";
        }
        if (mag < 1000000ULL) {
            return prefix + scaled(mag / 1000ULL, mag % 1000ULL, "g");
        }
        std::uint64_t whole = mag / 1000000ULL;
        const std::uint64_t rem = mag % 1000000ULL;
        std::uint64_t millis = (rem + 500ULL) / 1000ULL;
        if (millis >= 1000ULL) {
            ++whole;
            millis = 0;
        }
        return prefix + scaled(whole, millis, "kg");
    }

    if (unit_dimension == "VOLUME") {
        if (mag < 1000ULL) {
            return prefix + std::to_string(mag) + " ml";
        }
        return prefix + scaled(mag / 1000ULL, mag % 1000ULL, style.liter_symbol);
    }

    return prefix + std::to_string(mag) + " " + (mag == 1ULL ? style.piece_singular : style.piece_plural);
}

namespace {

struct UnitInfo {
    const char* name;
    const char* dimension;
    std::int64_t factor;   // unidades base por una unidad
    int decimals;          // decimales que admite sin perder unidades base
};

const UnitInfo kUnits[] = {
    {"mg", "MASS", 1, 0},       {"g", "MASS", 1000, 3},     {"kg", "MASS", 1000000, 6},
    {"ml", "VOLUME", 1, 0},     {"l", "VOLUME", 1000, 3},
    {"pz", "COUNT", 1, 0},      {"pieza", "COUNT", 1, 0},   {"piezas", "COUNT", 1, 0},
};

} // namespace

contracts::Result<std::int64_t> parse_quantity(const std::string& text, const std::string& unit_dimension) {
    using R = contracts::Result<std::int64_t>;
    auto fail = [](const std::string& msg) { return R::fail(contracts::ErrorCode::InvalidInput, msg); };
    std::size_t b = 0, e = text.size();
    while (b < e && (text[b] == ' ' || text[b] == '\t')) ++b;
    while (e > b && (text[e - 1] == ' ' || text[e - 1] == '\t')) --e;
    if (b == e) return fail("La cantidad está vacía; escríbela con su unidad, por ejemplo «500 g».");
    if (text[b] == '-') return fail("La cantidad no puede ser negativa.");

    std::string whole, frac;
    bool separator = false;
    std::size_t i = b;
    for (; i < e; ++i) {
        const char c = text[i];
        if (c >= '0' && c <= '9') {
            (separator ? frac : whole).push_back(c);
        } else if (c == '.' || c == ',') {
            if (separator) return fail("La cantidad «" + text + "» tiene más de un separador decimal (no se admiten separadores de miles).");
            separator = true;
        } else {
            break;
        }
    }
    if (whole.empty() && frac.empty()) return fail("La cantidad «" + text + "» no empieza con un número.");
    if (separator && frac.empty()) return fail("La cantidad «" + text + "» tiene un separador decimal sin decimales.");
    while (i < e && (text[i] == ' ' || text[i] == '\t')) ++i;
    std::string unit;
    for (; i < e; ++i) {
        char c = text[i];
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
        unit.push_back(c);
    }
    if (unit.empty()) return fail("A la cantidad «" + text + "» le falta la unidad (g, kg, ml, L o pz).");

    const UnitInfo* info = nullptr;
    for (const auto& u : kUnits) {
        if (unit == u.name) { info = &u; break; }
    }
    if (!info) return fail("Unidad desconocida en «" + text + "»: usa mg, g, kg, ml, L o pz.");
    if (unit_dimension != info->dimension) {
        const char* expected = unit_dimension == "MASS" ? "mg, g o kg" : unit_dimension == "VOLUME" ? "ml o L" : "pz";
        return fail("La unidad de «" + text + "» no corresponde a la medida: usa " + expected + ".");
    }

    // Se quitan ceros finales de la parte decimal antes de comprobar la precisión.
    while (!frac.empty() && frac.back() == '0') frac.pop_back();
    if (static_cast<int>(frac.size()) > info->decimals) {
        return fail("La cantidad «" + text + "» tiene más decimales de los que se pueden guardar.");
    }

    constexpr std::int64_t kMax = INT64_MAX;
    std::int64_t value = 0;
    for (char c : whole) {
        const int d = c - '0';
        if (value > (kMax - d) / 10) return fail("La cantidad «" + text + "» es demasiado grande.");
        value = value * 10 + d;
    }
    if (value > kMax / info->factor) return fail("La cantidad «" + text + "» es demasiado grande.");
    value *= info->factor;

    std::int64_t scale = info->factor;
    std::int64_t extra = 0;
    for (char c : frac) {
        scale /= 10;
        extra += static_cast<std::int64_t>(c - '0') * scale;
    }
    if (value > kMax - extra) return fail("La cantidad «" + text + "» es demasiado grande.");
    return R::ok(value + extra);
}

} // namespace app::domain
