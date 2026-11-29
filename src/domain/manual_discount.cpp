#include "app/domain/manual_discount.hpp"

#include <algorithm>

namespace app::domain {

std::int64_t manual_percent_amount(std::int64_t net_cents, std::int64_t percent_hundredths) {
    if (net_cents <= 0 || percent_hundredths <= 0) return 0;
    const __int128 v = static_cast<__int128>(net_cents) * percent_hundredths + 5000;
    const std::int64_t amount = static_cast<std::int64_t>(v / 10000);
    return std::min(amount, net_cents);
}

std::vector<std::int64_t> distribute_discount(const std::vector<std::int64_t>& net_cents, std::int64_t discount) {
    std::vector<std::int64_t> shares(net_cents.size(), 0);
    __int128 total = 0;
    for (std::int64_t n : net_cents) total += n > 0 ? n : 0;
    if (discount <= 0 || total <= 0) return shares;
    std::int64_t left = static_cast<std::int64_t>(std::min<__int128>(discount, total));
    for (std::size_t i = 0; i < net_cents.size(); ++i) {
        if (net_cents[i] <= 0) continue;
        shares[i] = static_cast<std::int64_t>(static_cast<__int128>(std::min<__int128>(discount, total)) * net_cents[i] / total);
        left -= shares[i];
    }
    // Residuo: a la última línea con neto, y lo que no le quepa a las anteriores.
    for (std::size_t k = net_cents.size(); k > 0 && left > 0; --k) {
        const std::size_t i = k - 1;
        if (net_cents[i] <= 0) continue;
        const std::int64_t room = net_cents[i] - shares[i];
        const std::int64_t add = std::min(room, left);
        shares[i] += add;
        left -= add;
    }
    return shares;
}

bool parse_percent_hundredths(const std::string& text, std::int64_t& out) {
    std::size_t b = 0, e = text.size();
    while (b < e && text[b] == ' ') ++b;
    while (e > b && (text[e - 1] == ' ' || text[e - 1] == '%')) --e;
    if (b == e) return false;
    std::int64_t whole = 0, frac = 0;
    int whole_digits = 0, frac_digits = 0;
    bool separator = false;
    for (std::size_t i = b; i < e; ++i) {
        const char c = text[i];
        if (c >= '0' && c <= '9') {
            if (separator) {
                if (++frac_digits > 2) return false;
                frac = frac * 10 + (c - '0');
            } else {
                if (++whole_digits > 3) return false;
                whole = whole * 10 + (c - '0');
            }
        } else if ((c == '.' || c == ',') && !separator) {
            separator = true;
        } else {
            return false;
        }
    }
    if (whole_digits == 0 && frac_digits == 0) return false;
    if (separator && frac_digits == 0) return false;
    if (frac_digits == 1) frac *= 10;
    const std::int64_t value = whole * 100 + frac;
    if (value < kManualPercentMin || value > kManualPercentMax) return false;
    out = value;
    return true;
}

} // namespace app::domain
