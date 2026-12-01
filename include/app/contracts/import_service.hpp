#ifndef APP_CONTRACTS_IMPORT_SERVICE_HPP
#define APP_CONTRACTS_IMPORT_SERVICE_HPP

#include <cstddef>
#include <string>
#include <vector>
#include "app/contracts/result.hpp"

// B20: importación de productos, ingredientes y recetas desde CSV. Esos tres archivos solo crean registros nuevos: no
// actualizan registros existentes ni importan combos, promociones, imágenes o cuentas.
// B23: productos.csv admite impuesto y claves fiscales, y un cuarto archivo («Impuestos de productos») cambia SOLO
// esos datos en productos y combos que ya existen, por SKU. Ningún archivo crea ni activa impuestos.
namespace app::contracts {

enum class ImportKind { Products, Ingredients, Recipes, ProductTaxes };

inline const char* import_kind_label(ImportKind kind) {
    switch (kind) {
        case ImportKind::Products: return "Productos";
        case ImportKind::Ingredients: return "Ingredientes";
        case ImportKind::Recipes: return "Recetas";
        case ImportKind::ProductTaxes: return "Impuestos de productos";
    }
    return "";
}

// Lote de hasta cuatro archivos (ruta vacía = ese tipo no se importa). Se procesan en el orden ingredientes, productos,
// recetas e impuestos de productos, en una sola transacción.
struct ImportBatchDto {
    std::string products_path;
    std::string ingredients_path;
    std::string recipes_path;
    std::string product_taxes_path;

    bool empty() const {
        return products_path.empty() && ingredients_path.empty() && recipes_path.empty() && product_taxes_path.empty();
    }
};

struct ImportRowDto {
    ImportKind kind{ImportKind::Products};
    std::string file_name;       // solo el nombre del archivo
    std::size_t row_number{0};   // como en una hoja de cálculo (el encabezado es la fila 1)
    bool ok{false};
    std::string label;           // SKU, nombre del ingrediente o «SKU / ingrediente»
    std::string message;         // «Se creará», «Cambia: ...», «Sin cambios» o el motivo del rechazo, en español
};

struct ImportPreviewDto {
    std::vector<std::string> file_errors;   // encabezado, límites o archivo ilegible: no se importa nada
    std::vector<std::string> warnings;      // por ejemplo, un archivo leído como Windows-1252
    std::vector<ImportRowDto> rows;
    std::size_t ok_rows{0};
    std::size_t error_rows{0};

    bool can_import() const { return file_errors.empty() && error_rows == 0 && !rows.empty(); }
};

struct ImportResultDto {
    std::size_t ingredients_created{0};
    std::size_t products_created{0};
    std::size_t recipes_created{0};      // productos a los que se les creó receta
    std::size_t recipe_lines{0};
    std::size_t initial_stock_count{0};  // ingredientes que entraron con existencia inicial
    std::size_t products_with_tax{0};    // B23: productos nuevos con impuesto propio
    std::size_t products_with_keys{0};   // B23: productos nuevos con alguna clave fiscal
    std::size_t taxes_changed{0};        // B23: productos existentes cuyo impuesto o claves cambiaron
    std::size_t taxes_unchanged{0};      // B23: filas de «Impuestos de productos» sin cambios
    std::string backup_file_name;        // copia creada antes de importar
};

class IImportService {
public:
    virtual ~IImportService() = default;

    // Texto de la plantilla del tipo (UTF-8 con BOM, encabezados fijos y filas de ejemplo que se pueden importar juntas).
    virtual Result<std::string> get_template(ImportKind kind) = 0;
    // Revisa los archivos y devuelve el resultado fila por fila. No escribe nada.
    // Requiere inventory.manage_products.
    virtual Result<ImportPreviewDto> validate_batch(const ImportBatchDto& batch) = 0;
    // Vuelve a validar y, si no hay errores, crea una copia de seguridad e importa TODO o NADA.
    // Requiere inventory.manage_products (también para impuesto y claves) y, con existencias iniciales, inventory.adjust.
    virtual Result<ImportResultDto> import_batch(const ImportBatchDto& batch) = 0;
};

} // namespace app::contracts

#endif // APP_CONTRACTS_IMPORT_SERVICE_HPP
