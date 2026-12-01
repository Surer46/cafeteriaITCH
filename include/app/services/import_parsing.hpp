#ifndef APP_SERVICES_IMPORT_PARSING_HPP
#define APP_SERVICES_IMPORT_PARSING_HPP

#include <cstdint>
#include <string>
#include <vector>
#include "app/contracts/import_service.hpp"
#include "app/contracts/money.hpp"

// B20: lectura y revisión de FORMATO de los archivos CSV (sin base de datos), compartida por el servicio SQLite y el
// simulado. Las reglas que dependen de lo que ya existe viven en cada servicio.
namespace app::services::importing {

constexpr std::size_t kMaxFileBytes = 5u * 1024u * 1024u;
constexpr std::size_t kMaxDataRows = 5000;

// Cada registro trae su número de fila y, si algo está mal en su formato, los motivos.
struct RowInfo {
    std::size_t row{0};
    std::vector<std::string> errors;
};

// B23: impuesto y claves de una fila (productos.csv o «Impuestos de productos»). Todo vacío = no dice nada.
struct TaxFields {
    std::string tax_name;        // columna impuesto; siempre junto con la tasa
    std::int64_t rate_bp{0};     // columna tasa_impuesto en puntos base; válida solo si hay nombre y rate_ok
    bool rate_ok{false};
    std::string product_key;     // columna clave_producto
    std::string unit_key;        // columna clave_unidad
    std::string tax_id;          // lo pone el servicio al encontrar el impuesto
    std::string tax_label;       // «IVA 16 %» del impuesto encontrado

    bool names_tax() const { return !tax_name.empty() && rate_ok; }
};

struct ProductRecord : RowInfo {
    std::string sku, name, category, barcode;
    contracts::Money price{contracts::Money::zero()};
    bool prepared{false};
    bool active{true};
    bool track_stock{false};     // solo directos (columna controla_existencia)
    TaxFields tax;
};

// Fila de «Impuestos de productos»: cambia solo impuesto y claves de un producto existente.
struct ProductTaxRecord : RowInfo {
    std::string sku;
    TaxFields tax;
    std::string name;            // lo pone el servicio
    std::string note;            // «Cambia: antes → después» o «Sin cambios»; lo pone el servicio
};

struct IngredientRecord : RowInfo {
    std::string name;
    std::string dimension;       // MASS, VOLUME o COUNT
    std::string base_unit;       // mg, ml o pz
    std::int64_t minimum{0};
    std::int64_t initial{0};     // 0 = sin existencia inicial
    contracts::Money initial_cost{contracts::Money::zero()};
};

struct RecipeRecord : RowInfo {
    std::string sku;
    std::string ingredient;
    std::string quantity_text;   // se convierte cuando se conoce la medida del ingrediente
};

template <class Record>
struct ParsedFile {
    bool present{false};                    // se indicó una ruta
    std::string file_name;                  // solo el nombre
    std::vector<std::string> file_errors;
    std::vector<std::string> warnings;
    std::vector<Record> records;
};

struct ParsedBatch {
    ParsedFile<IngredientRecord> ingredients;
    ParsedFile<ProductRecord> products;
    ParsedFile<RecipeRecord> recipes;
    ParsedFile<ProductTaxRecord> product_taxes;
};

ParsedBatch parse_batch(const contracts::ImportBatchDto& batch);

// Plantilla del tipo: BOM UTF-8, encabezado fijo y filas de ejemplo con CRLF.
std::string template_text(contracts::ImportKind kind);

// Nombre del archivo de una ruta UTF-8 (sin carpetas).
std::string file_name_of(const std::string& path);

// Minúsculas para comparar nombres sin distinguir mayúsculas (ASCII y letras acentuadas del español).
std::string fold_case(const std::string& text);

// Arma la vista previa a partir de los registros ya revisados.
contracts::ImportPreviewDto build_preview(const ParsedBatch& batch);

} // namespace app::services::importing

#endif // APP_SERVICES_IMPORT_PARSING_HPP
