#include "app/services/sqlite_import_service.hpp"

#include <map>
#include <set>
#include "app/contracts/tax_rate.hpp"
#include "app/domain/quantity_format.hpp"
#include "app/services/catalog_writes.hpp"

namespace app::services {

using contracts::ErrorCode;
using importing::ParsedBatch;

namespace {

const char* kInitialStockReason = "Inventario inicial (importación)";
const char* kNoAdjustMessage = "Falta el permiso para registrar existencias iniciales (inventory.adjust).";

struct IngredientInfo {
    std::string id;
    std::string name;
    std::string dimension;
    std::string base_unit;
};

// Ingredientes de la base por nombre sin distinguir mayúsculas.
contracts::Result<std::multimap<std::string, IngredientInfo>> load_ingredients(storage::SqliteDatabase& db) {
    using R = contracts::Result<std::multimap<std::string, IngredientInfo>>;
    auto prep = db.prepare("SELECT id, name, unit_dimension, base_unit FROM ingredients;");
    if (!prep.is_success()) return R::fail(prep.error_code(), prep.error_message());
    auto stmt = std::move(prep.value());
    std::multimap<std::string, IngredientInfo> out;
    while (true) {
        auto step = stmt.step();
        if (!step.is_success()) return R::fail(step.error_code(), step.error_message());
        if (!step.value()) break;
        IngredientInfo i{stmt.get_text(0), stmt.get_text(1), stmt.get_text(2), stmt.get_text(3)};
        const std::string key = importing::fold_case(i.name);
        out.emplace(key, std::move(i));
    }
    return R::ok(std::move(out));
}

struct ProductInfo {
    std::string id;
    bool prepared{false};
    bool combo{false};
    bool has_recipe{false};
    // B23: impuesto y claves actuales
    std::string name;
    std::string tax_id;      // vacío = el de su categoría
    std::string tax_label;   // etiqueta del impuesto propio
    std::string product_key;
    std::string unit_key;
};

contracts::Result<std::map<std::string, ProductInfo>> load_products(storage::SqliteDatabase& db) {
    using R = contracts::Result<std::map<std::string, ProductInfo>>;
    auto prep = db.prepare(
        "SELECT p.sku, p.id, p.is_prepared, p.is_combo, "
        "EXISTS(SELECT 1 FROM recipes r WHERE r.product_id = p.id), "
        "p.name, COALESCE(p.tax_id, ''), t.name, t.rate_bp, p.tax_product_key, p.tax_unit_key "
        "FROM products p LEFT JOIN taxes t ON t.id = p.tax_id;");
    if (!prep.is_success()) return R::fail(prep.error_code(), prep.error_message());
    auto stmt = std::move(prep.value());
    std::map<std::string, ProductInfo> out;
    while (true) {
        auto step = stmt.step();
        if (!step.is_success()) return R::fail(step.error_code(), step.error_message());
        if (!step.value()) break;
        ProductInfo info;
        info.id = stmt.get_text(1);
        info.prepared = stmt.get_int64(2) != 0;
        info.combo = stmt.get_int64(3) != 0;
        info.has_recipe = stmt.get_int64(4) != 0;
        info.name = stmt.get_text(5);
        info.tax_id = stmt.get_text(6);
        if (!stmt.is_null(7)) info.tax_label = contracts::tax_label(stmt.get_text(7), stmt.get_int64(8));
        info.product_key = stmt.get_text(9);
        info.unit_key = stmt.get_text(10);
        out[stmt.get_text(0)] = std::move(info);
    }
    return R::ok(std::move(out));
}

contracts::Result<std::set<std::string>> load_text_set(storage::SqliteDatabase& db, const char* sql) {
    using R = contracts::Result<std::set<std::string>>;
    auto prep = db.prepare(sql);
    if (!prep.is_success()) return R::fail(prep.error_code(), prep.error_message());
    auto stmt = std::move(prep.value());
    std::set<std::string> out;
    while (true) {
        auto step = stmt.step();
        if (!step.is_success()) return R::fail(step.error_code(), step.error_message());
        if (!step.value()) break;
        out.insert(stmt.get_text(0));
    }
    return R::ok(std::move(out));
}

// ------------------------------------------------------------------------------------------- B23: impuestos y claves
struct TaxInfo {
    std::string id;
    std::string name;
    std::int64_t rate_bp{0};
    bool active{false};
};

contracts::Result<std::vector<TaxInfo>> load_taxes(storage::SqliteDatabase& db) {
    using R = contracts::Result<std::vector<TaxInfo>>;
    auto prep = db.prepare("SELECT id, name, rate_bp, is_active FROM taxes ORDER BY name, rate_bp DESC;");
    if (!prep.is_success()) return R::fail(prep.error_code(), prep.error_message());
    auto stmt = std::move(prep.value());
    std::vector<TaxInfo> out;
    while (true) {
        auto step = stmt.step();
        if (!step.is_success()) return R::fail(step.error_code(), step.error_message());
        if (!step.value()) break;
        out.push_back(TaxInfo{stmt.get_text(0), stmt.get_text(1), stmt.get_int64(2), stmt.get_int64(3) != 0});
    }
    return R::ok(std::move(out));
}

// Busca el impuesto por nombre (sin distinguir mayúsculas; si dos solo difieren en eso, la coincidencia exacta) y tasa
// exacta. Pone tax_id y tax_label, o añade el motivo del rechazo. No crea ni activa impuestos.
void resolve_tax(const std::vector<TaxInfo>& taxes, importing::TaxFields& fields, std::vector<std::string>& errors) {
    if (!fields.names_tax()) return;
    const std::string key = importing::fold_case(fields.tax_name);
    std::vector<const TaxInfo*> same_name, matches, exact;
    for (const auto& t : taxes) {
        if (importing::fold_case(t.name) != key) continue;
        same_name.push_back(&t);
        if (t.rate_bp != fields.rate_bp) continue;
        matches.push_back(&t);
        if (t.name == fields.tax_name) exact.push_back(&t);
    }
    const std::string wanted = "«" + fields.tax_name + "» con " + contracts::format_tax_rate(fields.rate_bp);
    if (matches.empty()) {
        if (same_name.empty()) {
            errors.push_back("No existe el impuesto " + wanted +
                             ". Créalo en BackOffice > Configuración > «Datos fiscales e impuestos».");
            return;
        }
        std::string rates, hint;
        for (const TaxInfo* t : same_name) {
            rates += (rates.empty() ? "" : ", ") + contracts::format_tax_rate(t->rate_bp) + (t->active ? "" : " (desactivado)");
            // «0.16» donde se quería 16 %
            if (fields.rate_bp > 0 && t->rate_bp == fields.rate_bp * 100) {
                hint = " ¿Quisiste escribir " + contracts::format_tax_rate(t->rate_bp) + "?";
            }
        }
        errors.push_back("No existe el impuesto " + wanted + "; ese nombre tiene " + rates + "." + hint);
        return;
    }
    const auto& found = exact.empty() ? matches : exact;
    if (found.size() > 1) {
        errors.push_back("Hay varios impuestos que se llaman " + wanted + "; cambia sus nombres para distinguirlos.");
        return;
    }
    const TaxInfo& tax = *found.front();
    if (!tax.active) {
        errors.push_back("El impuesto «" + contracts::tax_label(tax.name, tax.rate_bp) + "» está desactivado.");
        return;
    }
    fields.tax_id = tax.id;
    fields.tax_label = contracts::tax_label(tax.name, tax.rate_bp);
}

// Cómo quedaría un producto existente: una celda vacía no cambia nada.
struct TaxChange {
    std::string tax_id, tax_label, product_key, unit_key;
    bool changed{false};
};

TaxChange change_for(const ProductInfo& now, const importing::TaxFields& fields) {
    TaxChange c{now.tax_id, now.tax_label, now.product_key, now.unit_key, false};
    if (!fields.tax_id.empty()) { c.tax_id = fields.tax_id; c.tax_label = fields.tax_label; }
    if (!fields.product_key.empty()) c.product_key = fields.product_key;
    if (!fields.unit_key.empty()) c.unit_key = fields.unit_key;
    c.changed = c.tax_id != now.tax_id || c.product_key != now.product_key || c.unit_key != now.unit_key;
    return c;
}

std::string own_tax_text(const std::string& label) { return label.empty() ? std::string("según su categoría") : label; }

// «Cambia: impuesto según su categoría → IVA 16 %; clave de unidad «» → «H87»»
std::string change_note(const ProductInfo& now, const TaxChange& c) {
    if (!c.changed) return "Sin cambios";
    std::string out;
    auto add = [&](const std::string& part) { out += (out.empty() ? "Cambia: " : "; ") + part; };
    if (c.tax_id != now.tax_id) add("impuesto " + own_tax_text(now.tax_label) + " → " + own_tax_text(c.tax_label));
    if (c.product_key != now.product_key) add("clave de producto «" + now.product_key + "» → «" + c.product_key + "»");
    if (c.unit_key != now.unit_key) add("clave de unidad «" + now.unit_key + "» → «" + c.unit_key + "»");
    return out;
}

std::string tax_state(const std::string& label, const std::string& product_key, const std::string& unit_key) {
    return "[impuesto " + own_tax_text(label) + "; clave de producto «" + product_key + "»; clave de unidad «" + unit_key + "»]";
}

} // namespace

SqliteImportService::SqliteImportService(storage::SqliteDatabase& db,
                                         std::shared_ptr<contracts::IAccountService> account_service,
                                         std::shared_ptr<ISafetyBackup> safety_backup)
    : db_(db), account_service_(std::move(account_service)), safety_backup_(std::move(safety_backup)) {}

bool SqliteImportService::can(const char* permission) const {
    return account_service_ && account_service_->is_authenticated() && account_service_->has_permission(permission);
}

contracts::Result<std::string> SqliteImportService::get_template(contracts::ImportKind kind) {
    if (!can("inventory.manage_products")) {
        return contracts::Result<std::string>::fail(ErrorCode::Forbidden, "Permiso insuficiente: inventory.manage_products");
    }
    return contracts::Result<std::string>::ok(importing::template_text(kind));
}

contracts::OperationResult SqliteImportService::check_against_database(ParsedBatch& parsed) {
    auto ingredients = load_ingredients(db_);
    if (!ingredients.is_success()) return contracts::OperationResult::fail(ingredients.error_code(), ingredients.error_message());
    auto products = load_products(db_);
    if (!products.is_success()) return contracts::OperationResult::fail(products.error_code(), products.error_message());
    auto barcodes = load_text_set(db_, "SELECT barcode FROM products WHERE barcode IS NOT NULL AND barcode <> '';");
    if (!barcodes.is_success()) return contracts::OperationResult::fail(barcodes.error_code(), barcodes.error_message());
    auto exact_names = load_text_set(db_, "SELECT name FROM ingredients;");
    if (!exact_names.is_success()) return contracts::OperationResult::fail(exact_names.error_code(), exact_names.error_message());

    const bool may_adjust = can("inventory.adjust");
    std::map<std::string, const importing::IngredientRecord*> batch_ingredients;
    std::set<std::string> taken_names = exact_names.value();   // nombres exactos que existirán al insertar
    for (auto& r : parsed.ingredients.records) {
        const std::string key = importing::fold_case(r.name);
        if (!r.name.empty()) {
            if (ingredients.value().count(key)) r.errors.push_back("Ya existe un ingrediente con ese nombre.");
            batch_ingredients.emplace(key, &r);
            taken_names.insert(r.name);
        }
        if (r.initial > 0 && !may_adjust) r.errors.push_back(kNoAdjustMessage);
    }

    std::map<std::string, const importing::ProductRecord*> batch_products;
    for (auto& p : parsed.products.records) {
        if (!p.sku.empty()) {
            if (products.value().count(p.sku)) p.errors.push_back("El SKU ya existe.");
            batch_products.emplace(p.sku, &p);
        }
        if (!p.barcode.empty() && barcodes.value().count(p.barcode)) p.errors.push_back("El código de barras ya existe.");
        // Un directo con existencia controlada crea su ingrediente por piezas con el nombre del producto (o nombre y SKU).
        if (!p.prepared && p.track_stock && !p.name.empty()) {
            if (!taken_names.count(p.name)) taken_names.insert(p.name);
            else if (!taken_names.count(p.name + " (" + p.sku + ")")) taken_names.insert(p.name + " (" + p.sku + ")");
            else p.errors.push_back("Ya existe un ingrediente con el nombre de este producto.");
        }
    }

    for (auto& r : parsed.recipes.records) {
        if (r.sku.empty() || r.ingredient.empty() || r.quantity_text.empty()) continue;
        const bool in_batch = batch_products.count(r.sku) != 0;
        auto it = products.value().find(r.sku);
        if (it == products.value().end()) {
            if (!in_batch) r.errors.push_back("No existe un producto con ese SKU (ni en la base ni en este lote).");
        } else if (it->second.combo) {
            r.errors.push_back("Es un combo: no lleva receta.");
        } else if (in_batch) {
            r.errors.push_back("El SKU de este producto ya existe en la base.");
        } else if (!it->second.prepared) {
            r.errors.push_back("Un producto directo no lleva receta.");
        } else if (it->second.has_recipe) {
            r.errors.push_back("El producto ya tiene receta (esta versión solo crea registros nuevos).");
        }

        const std::string key = importing::fold_case(r.ingredient);
        std::string dimension;
        auto batch = batch_ingredients.find(key);
        const auto range = ingredients.value().equal_range(key);
        if (batch != batch_ingredients.end()) {
            dimension = batch->second->dimension;
            if (dimension.empty()) r.errors.push_back("El ingrediente tiene errores en el archivo de ingredientes.");
        } else if (range.first == range.second) {
            r.errors.push_back("No existe ese ingrediente (ni en la base ni en este lote).");
        } else if (std::next(range.first) != range.second) {
            r.errors.push_back("Hay varios ingredientes con ese nombre en la base; cambia sus nombres para distinguirlos.");
        } else {
            dimension = range.first->second.dimension;
        }
        if (!dimension.empty()) {
            auto q = domain::parse_quantity(r.quantity_text, dimension);
            if (!q.is_success()) r.errors.push_back("Cantidad: " + q.error_message());
            else if (q.value() <= 0) r.errors.push_back("La cantidad debe ser mayor que cero.");
        }
    }
    // B23: impuestos de productos nuevos y cambios en productos existentes
    auto taxes = load_taxes(db_);
    if (!taxes.is_success()) return contracts::OperationResult::fail(taxes.error_code(), taxes.error_message());
    for (auto& p : parsed.products.records) resolve_tax(taxes.value(), p.tax, p.errors);
    for (auto& t : parsed.product_taxes.records) {
        resolve_tax(taxes.value(), t.tax, t.errors);
        if (t.sku.empty()) continue;
        auto it = products.value().find(t.sku);
        if (it == products.value().end()) {
            if (!batch_products.count(t.sku)) t.errors.push_back("No existe un producto con ese SKU.");
            continue;
        }
        t.name = it->second.name;
        if (t.errors.empty()) t.note = change_note(it->second, change_for(it->second, t.tax));
    }
    return contracts::OperationResult::ok();
}

contracts::Result<contracts::ImportPreviewDto> SqliteImportService::validate_batch(const contracts::ImportBatchDto& batch) {
    using R = contracts::Result<contracts::ImportPreviewDto>;
    if (!can("inventory.manage_products")) {
        return R::fail(ErrorCode::Forbidden, "Permiso insuficiente: inventory.manage_products");
    }
    if (batch.empty()) {
        return R::fail(ErrorCode::InvalidInput, "Elige al menos un archivo para revisar.");
    }
    ParsedBatch parsed = importing::parse_batch(batch);
    auto checked = check_against_database(parsed);
    if (!checked.is_success()) return R::fail(checked.error_code(), checked.error_message());
    return R::ok(importing::build_preview(parsed));
}

contracts::Result<contracts::ImportResultDto> SqliteImportService::import_batch(const contracts::ImportBatchDto& batch) {
    using R = contracts::Result<contracts::ImportResultDto>;
    if (!can("inventory.manage_products")) {
        return R::fail(ErrorCode::Forbidden, "Permiso insuficiente: inventory.manage_products");
    }
    if (batch.empty()) {
        return R::fail(ErrorCode::InvalidInput, "Elige al menos un archivo para importar.");
    }

    // Se vuelve a leer y revisar: la vista previa nunca se da por buena.
    ParsedBatch parsed = importing::parse_batch(batch);
    auto checked = check_against_database(parsed);
    if (!checked.is_success()) return R::fail(checked.error_code(), checked.error_message());

    bool has_initial_stock = false;
    for (const auto& r : parsed.ingredients.records) has_initial_stock = has_initial_stock || r.initial > 0;
    if (has_initial_stock && !can("inventory.adjust")) {
        return R::fail(ErrorCode::Forbidden, kNoAdjustMessage);
    }
    const auto preview = importing::build_preview(parsed);
    if (!preview.can_import()) {
        return R::fail(ErrorCode::InvalidInput,
                       "Los archivos tienen errores; no se importó nada. Revísalos con «Validar».");
    }
    auto actor = account_service_->current_user();
    if (!actor.is_success()) return R::fail(ErrorCode::Forbidden, "Se requiere inicio de sesión");

    // Copia de seguridad ANTES de escribir: si falla, no se importa.
    if (!safety_backup_) {
        return R::fail(ErrorCode::BackupFailure, "No se pudo crear la copia de seguridad previa; no se importó nada.");
    }
    auto backup = safety_backup_->create_pre_import_backup();
    if (!backup.is_success()) {
        return R::fail(ErrorCode::BackupFailure,
                       "No se pudo crear la copia de seguridad previa; no se importó nada. " + backup.error_message());
    }

    auto tx = db_.begin_transaction();
    if (!tx.is_success()) return R::fail(tx.error_code(), tx.error_message());
    auto abort = [&](ErrorCode code, const std::string& file, std::size_t row, const std::string& message) {
        db_.rollback_transaction();
        std::string where = file.empty() ? std::string() : " (" + file + (row ? ", fila " + std::to_string(row) : std::string()) + ")";
        return R::fail(code, "No se importó nada" + where + ": " + message);
    };

    contracts::ImportResultDto result;
    result.backup_file_name = importing::file_name_of(backup.value());

    auto existing = load_ingredients(db_);
    if (!existing.is_success()) return abort(existing.error_code(), "", 0, existing.error_message());
    std::map<std::string, std::string> ingredient_ids;   // nombre sin mayúsculas -> id
    std::map<std::string, std::string> ingredient_dims;
    for (const auto& kv : existing.value()) {
        ingredient_ids[kv.first] = kv.second.id;
        ingredient_dims[kv.first] = kv.second.dimension;
    }

    // 1. Ingredientes (con su existencia inicial como entrada con costo)
    for (const auto& r : parsed.ingredients.records) {
        contracts::CreateIngredientDto dto{r.name, r.dimension, r.base_unit, r.minimum};
        auto created = writes::insert_ingredient_row(db_, dto);
        if (!created.is_success()) return abort(created.error_code(), parsed.ingredients.file_name, r.row, created.error_message());
        const std::string key = importing::fold_case(r.name);
        ingredient_ids[key] = created.value().id;
        ingredient_dims[key] = r.dimension;
        ++result.ingredients_created;
        if (r.initial > 0) {
            auto bought = writes::insert_stock_purchase(db_, created.value().id, r.initial, r.base_unit, r.initial,
                                                        r.initial_cost.cents(), kInitialStockReason, actor.value().id);
            if (!bought.is_success()) return abort(bought.error_code(), parsed.ingredients.file_name, r.row, bought.error_message());
            ++result.initial_stock_count;
        }
    }

    // 2. Productos
    std::map<std::string, std::string> product_ids;   // SKU -> id
    for (const auto& p : parsed.products.records) {
        contracts::CreateProductDto dto;
        dto.sku = p.sku;
        dto.barcode = p.barcode;
        dto.name = p.name;
        dto.category = p.category;
        dto.price = p.price;
        dto.is_prepared = p.prepared;
        auto created = writes::insert_product_row(db_, dto, p.active);
        if (!created.is_success()) return abort(created.error_code(), parsed.products.file_name, p.row, created.error_message());
        product_ids[p.sku] = created.value();
        ++result.products_created;
        const bool has_keys = !p.tax.product_key.empty() || !p.tax.unit_key.empty();
        if (!p.tax.tax_id.empty() || has_keys) {
            // El impuesto se comprueba otra vez dentro de la transacción: pudo desactivarse durante la copia previa.
            auto assignable = writes::check_tax_assignable(db_, p.tax.tax_id);
            if (!assignable.is_success()) return abort(assignable.error_code(), parsed.products.file_name, p.row, assignable.error_message());
            auto stored = writes::store_product_tax(db_, created.value(), p.tax.tax_id, p.tax.product_key, p.tax.unit_key);
            if (!stored.is_success()) return abort(stored.error_code(), parsed.products.file_name, p.row, stored.error_message());
            if (!p.tax.tax_id.empty()) ++result.products_with_tax;
            if (has_keys) ++result.products_with_keys;
        }
        if (!p.prepared && p.track_stock) {
            auto linked = writes::insert_direct_stock(db_, created.value(), p.name, p.sku, "");
            if (!linked.is_success()) return abort(linked.error_code(), parsed.products.file_name, p.row, linked.error_message());
        }
    }

    // 3. Recetas, agrupadas por producto en el orden del archivo
    std::vector<std::string> order;
    std::map<std::string, std::vector<const importing::RecipeRecord*>> grouped;
    for (const auto& r : parsed.recipes.records) {
        if (!grouped.count(r.sku)) order.push_back(r.sku);
        grouped[r.sku].push_back(&r);
    }
    if (!order.empty()) {
        auto db_products = load_products(db_);
        if (!db_products.is_success()) return abort(db_products.error_code(), "", 0, db_products.error_message());
        for (const auto& sku : order) {
            std::string product_id;
            auto in_batch = product_ids.find(sku);
            if (in_batch != product_ids.end()) product_id = in_batch->second;
            else if (db_products.value().count(sku)) product_id = db_products.value().at(sku).id;
            const auto& rows = grouped.at(sku);
            if (product_id.empty()) return abort(ErrorCode::NotFound, parsed.recipes.file_name, rows.front()->row, "No existe el producto " + sku);
            std::vector<contracts::RecipeItemDto> items;
            for (const auto* r : rows) {
                const std::string key = importing::fold_case(r->ingredient);
                auto id = ingredient_ids.find(key);
                if (id == ingredient_ids.end()) return abort(ErrorCode::NotFound, parsed.recipes.file_name, r->row, "No existe el ingrediente " + r->ingredient);
                auto q = domain::parse_quantity(r->quantity_text, ingredient_dims[key]);
                if (!q.is_success()) return abort(ErrorCode::InvalidInput, parsed.recipes.file_name, r->row, q.error_message());
                contracts::RecipeItemDto item;
                item.ingredient_id = id->second;
                item.quantity_base_units = q.value();
                items.push_back(item);
            }
            auto ok_items = writes::check_recipe_items(db_, items);
            if (!ok_items.is_success()) return abort(ok_items.error_code(), parsed.recipes.file_name, rows.front()->row, ok_items.error_message());
            auto inserted = writes::insert_recipe_version(db_, product_id, items);
            if (!inserted.is_success()) return abort(inserted.error_code(), parsed.recipes.file_name, rows.front()->row, inserted.error_message());
            ++result.recipes_created;
            result.recipe_lines += items.size();
        }
    }

    // 4. B23: impuesto y claves de productos existentes, con el antes y el ahora de cada uno en la bitácora
    if (!parsed.product_taxes.records.empty()) {
        auto db_products = load_products(db_);
        if (!db_products.is_success()) return abort(db_products.error_code(), "", 0, db_products.error_message());
        const std::string& file = parsed.product_taxes.file_name;
        for (const auto& t : parsed.product_taxes.records) {
            auto it = db_products.value().find(t.sku);
            if (it == db_products.value().end()) return abort(ErrorCode::NotFound, file, t.row, "No existe un producto con el SKU " + t.sku);
            const ProductInfo& now = it->second;
            if (!t.tax.tax_id.empty()) {
                auto assignable = writes::check_tax_assignable(db_, t.tax.tax_id);
                if (!assignable.is_success()) return abort(assignable.error_code(), file, t.row, assignable.error_message());
            }
            const TaxChange c = change_for(now, t.tax);
            if (!c.changed) {
                ++result.taxes_unchanged;
                continue;
            }
            auto stored = writes::store_product_tax(db_, now.id, c.tax_id, c.product_key, c.unit_key);
            if (!stored.is_success()) return abort(stored.error_code(), file, t.row, stored.error_message());
            auto logged = account_service_->record_audit_event(
                "PRODUCT_TAX_SET", "Producto «" + now.name + "» (" + t.sku + "), importación CSV: antes " +
                                       tax_state(now.tax_label, now.product_key, now.unit_key) + "; ahora " +
                                       tax_state(c.tax_label, c.product_key, c.unit_key));
            if (!logged.is_success()) return abort(logged.error_code(), file, t.row, "No se pudo registrar en la bitácora. " + logged.error_message());
            ++result.taxes_changed;
        }
    }

    // Bitácora dentro de la misma transacción: tipos, cuentas creadas y solo los nombres de archivo.
    std::string files;
    for (const std::string& name : {parsed.ingredients.file_name, parsed.products.file_name, parsed.recipes.file_name,
                                    parsed.product_taxes.file_name}) {
        if (name.empty()) continue;
        files += (files.empty() ? "" : ", ") + name;
    }
    std::string tax_summary;
    if (result.products_with_tax > 0 || result.products_with_keys > 0) {
        tax_summary += "Productos nuevos con impuesto: " + std::to_string(result.products_with_tax) + ", con claves: "
                       + std::to_string(result.products_with_keys) + ". ";
    }
    if (parsed.product_taxes.present) {
        tax_summary += "Impuestos de productos: " + std::to_string(result.taxes_changed) + " cambiados, "
                       + std::to_string(result.taxes_unchanged) + " sin cambios. ";
    }
    auto audit = account_service_->record_audit_event(
        "DATA_IMPORTED",
        "Importación CSV: " + std::to_string(result.ingredients_created) + " ingredientes, "
        + std::to_string(result.products_created) + " productos, " + std::to_string(result.recipes_created) + " recetas ("
        + std::to_string(result.recipe_lines) + " líneas), " + std::to_string(result.initial_stock_count)
        + " con existencia inicial. " + tax_summary + "Archivos: " + files);
    if (!audit.is_success()) return abort(audit.error_code(), "", 0, "No se pudo registrar en la bitácora. " + audit.error_message());

    auto commit = db_.commit_transaction();
    if (!commit.is_success()) return abort(commit.error_code(), "", 0, commit.error_message());
    return R::ok(result);
}

} // namespace app::services
