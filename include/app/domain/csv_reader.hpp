#ifndef APP_DOMAIN_CSV_READER_HPP
#define APP_DOMAIN_CSV_READER_HPP

#include <cstddef>
#include <string>
#include <vector>

// B20: lectura de CSV (RFC 4180) sin wxWidgets ni acceso a disco.
namespace app::domain {

// Convierte el contenido de un archivo a UTF-8: quita la marca BOM y, si los bytes no son UTF-8 válido, los
// interpreta como Windows-1252 (el «CSV delimitado por comas» de Excel en Windows) y pone used_cp1252 = true.
std::string decode_csv_bytes(const std::string& bytes, bool& used_cp1252);

bool is_valid_utf8(const std::string& bytes);

struct CsvRecord {
    std::size_t number{0};               // número de registro como en una hoja de cálculo (el encabezado es el 1)
    std::vector<std::string> fields;
};

struct CsvParseResult {
    std::vector<CsvRecord> records;      // sin las líneas totalmente vacías
    std::string error;                   // vacío si se leyó bien (por ejemplo, comillas sin cerrar)
};

// Separa los registros con el separador dado: comillas con "" dentro, separadores y saltos de línea entre comillas,
// fin de línea CRLF o LF. `max_records` corta la lectura cuando se supera (incluye el encabezado).
CsvParseResult parse_csv(const std::string& utf8_text, char delimiter, std::size_t max_records = 0);

} // namespace app::domain

#endif // APP_DOMAIN_CSV_READER_HPP
