#include "app/domain/tax_breakdown.hpp"

namespace app::domain {

TaxSplit split_included_tax(std::int64_t total_cents, std::int64_t rate_bp) {
    TaxSplit out;
    if (total_cents <= 0 || rate_bp < 0) return out;
    const __int128 divisor = 10000 + static_cast<__int128>(rate_bp);
    const __int128 scaled = static_cast<__int128>(total_cents) * 10000;
    out.base = static_cast<std::int64_t>((scaled * 2 + divisor) / (divisor * 2));
    out.tax = total_cents - out.base;
    return out;
}

std::int64_t added_tax(std::int64_t net_cents, std::int64_t rate_bp) {
    if (net_cents <= 0 || rate_bp <= 0) return 0;
    const __int128 scaled = static_cast<__int128>(net_cents) * rate_bp;
    return static_cast<std::int64_t>((scaled + 5000) / 10000);
}

std::int64_t refunded_base_cumulative(std::int64_t base, std::int64_t total, std::int64_t returned) {
    if (total <= 0 || returned <= 0) return 0;
    if (returned >= total) return base;
    const __int128 scaled = static_cast<__int128>(base) * returned;
    return static_cast<std::int64_t>((scaled * 2 + total) / (static_cast<__int128>(total) * 2));
}

} // namespace app::domain
