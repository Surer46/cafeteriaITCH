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

} // namespace app::domain
