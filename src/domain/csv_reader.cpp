#include "app/domain/csv_reader.hpp"
#include <cstdint>

namespace app::domain {

bool is_valid_utf8(const std::string& bytes) {
    std::size_t i = 0;
    const std::size_t n = bytes.size();
    while (i < n) {
        const unsigned char c = static_cast<unsigned char>(bytes[i]);
        std::size_t len = 0;
        std::uint32_t cp = 0;
        if (c < 0x80) { ++i; continue; }
        if ((c & 0xE0) == 0xC0) { len = 2; cp = c & 0x1Fu; }
        else if ((c & 0xF0) == 0xE0) { len = 3; cp = c & 0x0Fu; }
        else if ((c & 0xF8) == 0xF0) { len = 4; cp = c & 0x07u; }
        else return false;
        if (i + len > n) return false;
        for (std::size_t k = 1; k < len; ++k) {
            const unsigned char cc = static_cast<unsigned char>(bytes[i + k]);
            if ((cc & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (cc & 0x3Fu);
        }
        // Formas sobrelargas, sustitutos y fuera de rango
        if ((len == 2 && cp < 0x80) || (len == 3 && cp < 0x800) || (len == 4 && cp < 0x10000) ||
            (cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF) {
            return false;
        }
        i += len;
    }
    return true;
}

namespace {

void append_utf8(std::string& out, std::uint32_t cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

// Windows-1252: 0x80..0x9F difieren de Latin-1; 0xA0..0xFF coinciden. Las posiciones sin asignar se conservan.
std::uint32_t cp1252_to_unicode(unsigned char c) {
    static const std::uint32_t high[32] = {
        0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
        0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178};
    if (c >= 0x80 && c <= 0x9F) return high[c - 0x80];
    return c;
}

} // namespace

std::string decode_csv_bytes(const std::string& bytes, bool& used_cp1252) {
    used_cp1252 = false;
    std::size_t start = 0;
    if (bytes.size() >= 3 && static_cast<unsigned char>(bytes[0]) == 0xEF && static_cast<unsigned char>(bytes[1]) == 0xBB &&
        static_cast<unsigned char>(bytes[2]) == 0xBF) {
        start = 3;
    }
    const std::string body = bytes.substr(start);
    if (is_valid_utf8(body)) return body;
    used_cp1252 = true;
    std::string out;
    out.reserve(body.size() * 2);
    for (char ch : body) append_utf8(out, cp1252_to_unicode(static_cast<unsigned char>(ch)));
    return out;
}

CsvParseResult parse_csv(const std::string& text, char delimiter, std::size_t max_records) {
    CsvParseResult result;
    std::vector<std::string> fields;
    std::string field;
    bool in_quotes = false;
    bool field_was_quoted = false;
    std::size_t record_number = 0;

    auto end_record = [&]() {
        fields.push_back(field);
        field.clear();
        ++record_number;
        bool blank = true;
        for (const auto& f : fields) {
            if (f.find_first_not_of(" \t") != std::string::npos) { blank = false; break; }
        }
        if (!blank) result.records.push_back({record_number, fields});
        fields.clear();
        field_was_quoted = false;
    };

    const std::size_t n = text.size();
    for (std::size_t i = 0; i < n; ++i) {
        const char c = text[i];
        if (in_quotes) {
            if (c == '"') {
                if (i + 1 < n && text[i + 1] == '"') {
                    field.push_back('"');
                    ++i;
                } else {
                    in_quotes = false;
                }
            } else if (c == '\r' && i + 1 < n && text[i + 1] == '\n') {
                field.push_back('\n');
                ++i;
            } else {
                field.push_back(c);
            }
            continue;
        }
        if (c == '"' && !field_was_quoted && field.find_first_not_of(" \t") == std::string::npos) {
            field.clear();
            in_quotes = true;
            field_was_quoted = true;
        } else if (c == delimiter) {
            fields.push_back(field);
            field.clear();
            field_was_quoted = false;
        } else if (c == '\n' || c == '\r') {
            if (c == '\r' && i + 1 < n && text[i + 1] == '\n') ++i;
            end_record();
            if (max_records != 0 && result.records.size() > max_records) return result;
        } else {
            if (field_was_quoted && c != ' ' && c != '\t') {
                result.error = "Hay texto después de cerrar unas comillas (fila " + std::to_string(record_number + 1) + ").";
                return result;
            }
            if (!field_was_quoted) field.push_back(c);
        }
    }
    if (in_quotes) {
        result.error = "Hay comillas sin cerrar (fila " + std::to_string(record_number + 1) + ").";
        return result;
    }
    if (!field.empty() || !fields.empty() || field_was_quoted) end_record();
    return result;
}

} // namespace app::domain
