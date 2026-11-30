#ifndef APP_SERVICES_EXPORT_WRITER_HPP
#define APP_SERVICES_EXPORT_WRITER_HPP

#include <cstdint>
#include <string>
#include <vector>
#include "app/contracts/result.hpp"

namespace app::services::exporting {

// Reglas comunes de los archivos exportados (reportes B15 y datos para facturar B22). Solo enteros.

// Importe en centavos -> «1234.50» (punto, dos decimales, signo si es negativo).
std::string cents_text(std::int64_t cents);
// Celda de texto CSV: RFC 4180 y neutralización de fórmulas (=, +, -, @, tabulador, retorno al inicio).
std::string csv_text(const std::string& value);
// Contenido CSV completo: UTF-8 con BOM, coma y CRLF. Las celdas llegan ya preparadas.
std::string csv_document(const std::vector<std::string>& header, const std::vector<std::vector<std::string>>& rows);
// Texto JSON entre comillas, con los escapes necesarios (la entrada es UTF-8).
std::string json_string(const std::string& value);

// Escribe a un temporal en la misma carpeta y renombra. Conflict si existe y overwrite = false. `file_name` recibe
// el nombre sin carpeta. Mensajes en lenguaje llano.
contracts::OperationResult write_export_file(const std::string& file_path, const std::string& content, bool overwrite,
                                             std::string& file_name);

} // namespace app::services::exporting

#endif // APP_SERVICES_EXPORT_WRITER_HPP
