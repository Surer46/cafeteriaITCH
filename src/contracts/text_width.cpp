#include "app/contracts/text_width.hpp"

#include <algorithm>
#include <iterator>

namespace app::contracts {

namespace {

struct CodeRange {
    std::uint32_t first;
    std::uint32_t last;
};

struct ScriptRange {
    std::uint32_t first;
    std::uint32_t last;
    int script;
};

#include "unicode_tables.inc"

// El rango que contiene cp, o nullptr.
template <class Range, std::size_t N>
const Range* find_range(const Range (&table)[N], std::uint32_t cp) {
    // Primer rango que empieza después de cp; el candidato es el anterior.
    const Range* after = std::upper_bound(std::begin(table), std::end(table), cp,
                                          [](std::uint32_t value, const Range& r) { return value < r.first; });
    return after != std::begin(table) && cp <= (after - 1)->last ? after - 1 : nullptr;
}

template <std::size_t N>
bool in_table(const CodeRange (&table)[N], std::uint32_t cp) {
    return find_range(table, cp) != nullptr;
}

bool is_right_to_left(std::uint32_t cp) {
    return (cp >= 0x0590 && cp <= 0x08FF) || (cp >= 0xFB1D && cp <= 0xFDFF) || (cp >= 0xFE70 && cp <= 0xFEFC) ||
           (cp >= 0x10800 && cp <= 0x10FFF) || (cp >= 0x1E800 && cp <= 0x1EFFF);
}

} // namespace

bool is_unicode_letter_number_or_mark(std::uint32_t code_point) { return in_table(kLetterNumberMark, code_point); }

bool is_unicode_visible_letter_or_mark(std::uint32_t code_point) { return in_table(kVisibleLetterMark, code_point); }

bool is_default_ignorable(std::uint32_t code_point) { return in_table(kDefaultIgnorable, code_point); }

int joiner_script(std::uint32_t code_point) {
    const ScriptRange* range = find_range(kJoinerScripts, code_point);
    return range ? range->script : kNoJoinerScript;
}

bool is_zero_width_joiner(std::uint32_t code_point) { return code_point == 0x200C || code_point == 0x200D; }

std::string without_leading_joiners(const std::string& utf8) {
    std::size_t start = 0;
    while (start < utf8.size()) {
        std::uint32_t cp = 0;
        const std::size_t used = next_code_point(utf8, start, cp);
        if (!is_zero_width_joiner(cp)) break;
        start += used;
    }
    return utf8.substr(start);
}

int code_point_columns(std::uint32_t code_point) {
    if (code_point < 0x0300) return code_point == 0x00AD ? 0 : 1;   // ASCII y Latin-1: una columna
    if (in_table(kZeroWidth, code_point)) return 0;
    return in_table(kWide, code_point) ? 2 : 1;
}

std::size_t next_code_point(const std::string& utf8, std::size_t pos, std::uint32_t& code_point) {
    const unsigned char c = static_cast<unsigned char>(utf8[pos]);
    if (c < 0x80) {
        code_point = c;
        return 1;
    }
    std::size_t length = 0;
    std::uint32_t value = 0;
    if ((c & 0xE0) == 0xC0) { length = 2; value = c & 0x1F; }
    else if ((c & 0xF0) == 0xE0) { length = 3; value = c & 0x0F; }
    else if ((c & 0xF8) == 0xF0) { length = 4; value = c & 0x07; }
    else {
        code_point = (c & 0xC0) == 0x80 ? 0 : 0xFFFD;
        return 1;
    }
    std::size_t used = 1;
    while (used < length && pos + used < utf8.size() && (static_cast<unsigned char>(utf8[pos + used]) & 0xC0) == 0x80) {
        value = (value << 6) | (static_cast<unsigned char>(utf8[pos + used]) & 0x3F);
        ++used;
    }
    code_point = used == length ? value : 0xFFFD;
    return used;
}

std::size_t display_columns(const std::string& utf8) {
    std::size_t columns = 0;
    for (std::size_t i = 0; i < utf8.size();) {
        std::uint32_t cp = 0;
        const std::size_t used = next_code_point(utf8, i, cp);
        if (cp != 0 || used > 1) columns += static_cast<std::size_t>(code_point_columns(cp));
        i += used;
    }
    return columns;
}

std::string keep_left_to_right(const std::string& utf8) {
    for (std::size_t i = 0; i < utf8.size();) {
        std::uint32_t cp = 0;
        i += next_code_point(utf8, i, cp);
        if (is_right_to_left(cp)) return utf8 + "\xE2\x80\x8E";
    }
    return utf8;
}

} // namespace app::contracts
