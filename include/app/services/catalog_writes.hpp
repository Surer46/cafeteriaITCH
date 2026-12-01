#ifndef APP_SERVICES_CATALOG_WRITES_HPP
#define APP_SERVICES_CATALOG_WRITES_HPP

#include <cstdint>
#include <string>
#include <vector>
#include "app/contracts/dto.hpp"
#include "app/contracts/result.hpp"
#include "app/storage/sqlite_database.hpp"

// B20: escrituras de catálogo e inventario compartidas por las altas manuales (SqliteCatalogService y
// SqliteInventoryService) y por la importación (SqliteImportService), para que las reglas sean las mismas.
// NINGUNA comprueba permisos, escribe bitácora ni abre o cierra transacciones: quien llama decide la transacción.
namespace app::services::writes {

// Valida los campos y la unicidad de SKU y código de barras e inserta el producto. Devuelve su id.
contracts::Result<std::string> insert_product_row(storage::SqliteDatabase& db, const contracts::CreateProductDto& input, bool active = true);

// Crea (o enlaza) el ingrediente por piezas de un producto directo y le asigna una receta de 1 pieza.
contracts::OperationResult insert_direct_stock(storage::SqliteDatabase& db, const std::string& product_id,
                                               const std::string& product_name, const std::string& sku,
                                               const std::string& link_ingredient_id);

// Reglas de las líneas de una receta (al menos una, cantidades positivas, ingredientes existentes).
contracts::OperationResult check_recipe_items(storage::SqliteDatabase& db, const std::vector<contracts::RecipeItemDto>& items);

// Inserta la siguiente versión de la receta del producto con sus líneas. `version` recibe el número usado.
contracts::OperationResult insert_recipe_version(storage::SqliteDatabase& db, const std::string& product_id,
                                                 const std::vector<contracts::RecipeItemDto>& items, int* version = nullptr);

// Valida e inserta un ingrediente (existencia 0).
contracts::Result<contracts::IngredientDto> insert_ingredient_row(storage::SqliteDatabase& db, const contracts::CreateIngredientDto& input);

// Entrada de existencias con costo: registro de compra, existencias y valuación (promedio móvil, por la única función
// que las escribe) y movimiento PURCHASE con el motivo dado.
contracts::OperationResult insert_stock_purchase(storage::SqliteDatabase& db, const std::string& ingredient_id,
                                                 std::int64_t quantity_purchased, const std::string& purchase_unit,
                                                 std::int64_t base_units, std::int64_t total_cost_cents,
                                                 const std::string& movement_reason, const std::string& actor_user_id);

// B23: el impuesto existe y está activo (vacío = ninguno). Implementadas junto al servicio de impuestos.
contracts::OperationResult check_tax_assignable(storage::SqliteDatabase& db, const std::string& tax_id);

// Guarda el impuesto (vacío = el de su categoría) y las claves fiscales de un producto o combo, sin revisar nada.
contracts::OperationResult store_product_tax(storage::SqliteDatabase& db, const std::string& product_id, const std::string& tax_id,
                                             const std::string& product_key, const std::string& unit_key);

} // namespace app::services::writes

#endif // APP_SERVICES_CATALOG_WRITES_HPP
