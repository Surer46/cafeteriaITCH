#include <map>
#include <set>
#include <algorithm>
#include "app/services/sqlite_catalog_service.hpp"
#include "app/services/identifiers.hpp"
#include "app/domain/clock.hpp"
#include "app/domain/unit_converter.hpp"
#include "app/domain/stock_valuation.hpp"
#include "app/services/stock_ledger.hpp"
#include "app/services/catalog_writes.hpp"
#include "app/services/sale_taxes.hpp"
#include <limits>
#include <chrono>
#include <iomanip>
#include <sstream>
#include <atomic>
#include <algorithm>

namespace app::services {

namespace {

bool validate_image_header(const std::vector<std::uint8_t>& bytes, std::string& out_mime) {
    if (bytes.size() < 4) return false;

    // JPEG: 0xFF, 0xD8, 0xFF
    if (bytes.size() >= 3 && bytes[0] == 0xFF && bytes[1] == 0xD8 && bytes[2] == 0xFF) {
        out_mime = "image/jpeg";
        return true;
    }

    // PNG: 0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A
    if (bytes.size() >= 8 &&
        bytes[0] == 0x89 && bytes[1] == 'P' && bytes[2] == 'N' && bytes[3] == 'G' &&
        bytes[4] == 0x0D && bytes[5] == 0x0A && bytes[6] == 0x1A && bytes[7] == 0x0A) {
        out_mime = "image/png";
        return true;
    }

    // WebP: RIFF ... WEBP
    if (bytes.size() >= 12 &&
        bytes[0] == 'R' && bytes[1] == 'I' && bytes[2] == 'F' && bytes[3] == 'F' &&
        bytes[8] == 'W' && bytes[9] == 'E' && bytes[10] == 'B' && bytes[11] == 'P') {
        out_mime = "image/webp";
        return true;
    }

    return false;
}

// Existencias de un grupo de productos (B14 y B16) con un número FIJO de consultas, sin importar cuántos productos
// sean (nada de una consulta por producto):
//   1. las partes de los combos del grupo (`combo_items`);
//   2. las líneas de la receta vigente de los productos del grupo y de las partes de sus combos, junto con la
//      existencia, el umbral y el último movimiento de cada ingrediente.
// Con listas largas se parte en tandas de 400 identificadores (límite de variables de SQLite).
// Llena stock_tracked, stock_units, stock_status y last_movement_at. Reglas:
//   - Preparado o directo enlazado (tiene receta): controlado. stock_units = porciones que alcanzan (mínimo entre
//     sus ingredientes). stock_status: OUT si stock_units es 0; LOW si alguno de sus ingredientes está en LOW
//     (existencia > 0, umbral > 0 y existencia <= umbral); si no, OK. last_movement_at: el movimiento más reciente
//     entre sus ingredientes. Un directo con receta de 1 pieza queda igual que su ingrediente.
//   - Combo: controlado solo si TODAS sus partes lo están (como ya era). stock_units = mínimo entre las partes
//     controladas (cada una dividida entre su cantidad); las partes sin control no entran en esa cuenta. Estado y
//     último movimiento se calculan con las partes controladas, igual que las reglas del preparado.
//   - No controlado: stock_units 0, stock_status y last_movement_at vacíos.
struct RecipeLine {
    std::int64_t qty{0};
    std::int64_t stock{0};
    std::int64_t threshold{0};
    std::string last_movement;
};

struct StockEval {
    bool tracked{false};
    std::int64_t units{0};
    bool low{false};
    std::string last_movement;
};

StockEval eval_lines(const std::vector<RecipeLine>& lines) {
    StockEval ev;
    std::int64_t min_portions = -1;
    for (const auto& l : lines) {
        if (l.qty <= 0) continue;
        std::int64_t portions = l.stock / l.qty;
        if (portions < 0) portions = 0;
        if (min_portions < 0 || portions < min_portions) min_portions = portions;
        if (l.stock > 0 && l.threshold > 0 && l.stock <= l.threshold) ev.low = true;
        if (l.last_movement > ev.last_movement) ev.last_movement = l.last_movement;
    }
    if (min_portions >= 0) {
        ev.tracked = true;
        ev.units = min_portions;
    }
    return ev;
}

const char* status_of(std::int64_t units, bool low) { return units <= 0 ? "OUT" : (low ? "LOW" : "OK"); }

std::string placeholders(std::size_t n) {
    std::string s;
    for (std::size_t i = 0; i < n; ++i) s += (i ? ",?" : "?");
    return s;
}

void fill_stock_bulk(storage::SqliteDatabase& db, std::vector<contracts::ProductDto>& products) {
    constexpr std::size_t kChunk = 400;
    for (auto& p : products) {
        p.stock_units = 0;
        p.stock_tracked = false;
        p.stock_status.clear();
        p.last_movement_at.clear();
    }
    if (products.empty()) return;

    // 1. Partes de los combos del grupo
    struct Part { std::string id; std::int64_t qty; };
    std::map<std::string, std::vector<Part>> combo_parts;
    std::set<std::string> need_recipes;
    std::vector<std::string> combo_ids;
    for (const auto& p : products) {
        if (p.is_combo) combo_ids.push_back(p.id);
        else need_recipes.insert(p.id);
    }
    for (std::size_t i = 0; i < combo_ids.size(); i += kChunk) {
        const std::size_t n = std::min(kChunk, combo_ids.size() - i);
        auto prep = db.prepare("SELECT combo_product_id, component_product_id, quantity FROM combo_items WHERE combo_product_id IN (" +
                               placeholders(n) + ") ORDER BY rowid;");
        if (!prep.is_success()) return;
        auto stmt = std::move(prep.value());
        for (std::size_t k = 0; k < n; ++k) stmt.bind_text(static_cast<int>(k) + 1, combo_ids[i + k]);
        while (true) {
            auto st = stmt.step();
            if (!st.is_success() || !st.value()) break;
            combo_parts[stmt.get_text(0)].push_back(Part{stmt.get_text(1), stmt.get_int64(2)});
            need_recipes.insert(stmt.get_text(1));
        }
    }

    // 2. Líneas de receta vigente con la existencia y el último movimiento de cada ingrediente
    std::map<std::string, std::vector<RecipeLine>> lines;
    const std::vector<std::string> ids(need_recipes.begin(), need_recipes.end());
    for (std::size_t i = 0; i < ids.size(); i += kChunk) {
        const std::size_t n = std::min(kChunk, ids.size() - i);
        auto prep = db.prepare(
            "SELECT r.product_id, ri.quantity_base_units, ing.current_stock, ing.low_stock_threshold, "
            "COALESCE((SELECT MAX(m.created_at) FROM stock_movements m WHERE m.ingredient_id = ing.id), '') "
            "FROM recipes r JOIN recipe_items ri ON ri.recipe_id = r.id JOIN ingredients ing ON ing.id = ri.ingredient_id "
            "WHERE r.product_id IN (" + placeholders(n) + ") "
            "AND r.id = (SELECT id FROM recipes WHERE product_id = r.product_id ORDER BY version DESC LIMIT 1);");
        if (!prep.is_success()) return;
        auto stmt = std::move(prep.value());
        for (std::size_t k = 0; k < n; ++k) stmt.bind_text(static_cast<int>(k) + 1, ids[i + k]);
        while (true) {
            auto st = stmt.step();
            if (!st.is_success() || !st.value()) break;
            lines[stmt.get_text(0)].push_back(RecipeLine{stmt.get_int64(1), stmt.get_int64(2), stmt.get_int64(3), stmt.get_text(4)});
        }
    }
    auto eval_of = [&](const std::string& product_id) {
        auto it = lines.find(product_id);
        return it == lines.end() ? StockEval{} : eval_lines(it->second);
    };

    for (auto& p : products) {
        if (!p.is_combo) {
            const StockEval ev = eval_of(p.id);
            if (!ev.tracked) continue;
            p.stock_tracked = true;
            p.stock_units = ev.units;
            p.stock_status = status_of(ev.units, ev.low);
            p.last_movement_at = ev.last_movement;
            continue;
        }
        const auto it = combo_parts.find(p.id);
        const bool has_parts = it != combo_parts.end() && !it->second.empty();
        bool all_tracked = has_parts;
        bool low = false;
        std::int64_t min_units = -1;
        std::string last;
        if (has_parts) {
            for (const auto& part : it->second) {
                const StockEval ev = eval_of(part.id);
                if (!ev.tracked) { all_tracked = false; continue; }
                const std::int64_t units = part.qty > 0 ? ev.units / part.qty : 0;
                if (min_units < 0 || units < min_units) min_units = units;
                if (ev.low) low = true;
                if (ev.last_movement > last) last = ev.last_movement;
            }
        }
        p.stock_tracked = all_tracked;
        p.stock_units = min_units > 0 ? min_units : 0;
        if (all_tracked) {
            p.stock_status = status_of(p.stock_units, low);
            p.last_movement_at = last;
        }
    }
}

// B26: tasa efectiva y etiqueta "+ imp." de cada producto. La regla es la de la venta (product_tax_rates comparte el
// JOIN con snapshot_product_tax). Un fallo de lectura deja el campo en su valor neutro: la etiqueta no debe bloquear.
void fill_tax_label_bulk(storage::SqliteDatabase& db, std::vector<contracts::ProductDto>& products) {
    for (auto& p : products) {
        p.tax_rate_bp = 0;
        p.price_plus_tax = false;
    }
    if (products.empty()) return;
    std::vector<std::string> ids;
    for (const auto& p : products) ids.push_back(p.id);
    std::map<std::string, std::int64_t> rates;
    if (!product_tax_rates(db, ids, rates).empty()) return;
    const bool added = read_price_tax_mode(db) == contracts::PriceTaxMode::Added;
    for (auto& p : products) {
        const auto it = rates.find(p.id);
        if (it == rates.end()) continue;
        p.tax_rate_bp = it->second;
        p.price_plus_tax = added && it->second > 0;
    }
}

void fill_tax_label(storage::SqliteDatabase& db, contracts::ProductDto& dto) {
    std::vector<contracts::ProductDto> one{dto};
    fill_tax_label_bulk(db, one);
    dto = one.front();
}

void fill_stock_info(storage::SqliteDatabase& db, contracts::ProductDto& dto) {
    std::vector<contracts::ProductDto> one{dto};
    fill_stock_bulk(db, one);
    dto = one.front();
}

} // namespace

SqliteCatalogService::SqliteCatalogService(
    storage::SqliteDatabase& db,
    std::shared_ptr<contracts::IAccountService> account_service
) : db_(db), account_service_(std::move(account_service)) {}

contracts::OperationResult SqliteCatalogService::check_permission_or_fail(std::string_view perm) const {
    if (!account_service_) {
        return contracts::OperationResult::fail(
            contracts::ErrorCode::Forbidden,
            "Servicio de cuentas no configurado"
        );
    }
    if (!account_service_->is_authenticated()) {
        return contracts::OperationResult::fail(
            contracts::ErrorCode::Forbidden,
            "Se requiere inicio de sesión"
        );
    }
    if (!account_service_->has_permission(perm)) {
        return contracts::OperationResult::fail(
            contracts::ErrorCode::Forbidden,
            "Permiso insuficiente: " + std::string(perm)
        );
    }
    return contracts::OperationResult::ok();
}

contracts::Result<std::vector<contracts::ProductDto>> SqliteCatalogService::search_products(
    const std::string& query,
    const std::optional<std::string>& category,
    std::size_t offset,
    std::size_t limit,
    bool include_inactive
) {
    if (!account_service_ || !account_service_->is_authenticated()) {
        return contracts::Result<std::vector<contracts::ProductDto>>::fail(contracts::ErrorCode::Forbidden, "Se requiere inicio de sesión");
    }
    {
        if (!account_service_->has_permission("inventory.view") &&
            !account_service_->has_permission("pos.sell") &&
            !account_service_->has_permission("pos.visual_catalog")) {
            return contracts::Result<std::vector<contracts::ProductDto>>::fail(
                contracts::ErrorCode::Forbidden,
                "Permiso insuficiente para consultar catálogo"
            );
        }
    }

    std::stringstream sql;
    sql << "SELECT p.id, p.sku, p.barcode, p.name, p.category, p.price_cents, "
        << "p.is_prepared, p.is_active, (CASE WHEN img.id IS NOT NULL THEN 1 ELSE 0 END) AS has_img, p.is_combo "
        << "FROM products p "
        << "LEFT JOIN product_images img ON p.id = img.product_id "
        << "WHERE 1=1 ";

    if (!include_inactive) {
        sql << "AND p.is_active = 1 ";
    }
    if (category.has_value() && !category.value().empty()) {
        sql << "AND p.category = ? ";
    }
    if (!query.empty()) {
        sql << "AND (p.sku LIKE ? OR p.barcode LIKE ? OR p.name LIKE ?) ";
    }
    sql << "ORDER BY p.name ASC LIMIT ? OFFSET ?;";

    auto prep = db_.prepare(sql.str());
    if (!prep.is_success()) {
        return contracts::Result<std::vector<contracts::ProductDto>>::fail(prep.error_code(), prep.error_message());
    }

    auto stmt = std::move(prep.value());
    int param_idx = 1;
    if (category.has_value() && !category.value().empty()) {
        stmt.bind_text(param_idx++, category.value());
    }
    if (!query.empty()) {
        std::string pattern = "%" + query + "%";
        stmt.bind_text(param_idx++, pattern);
        stmt.bind_text(param_idx++, pattern);
        stmt.bind_text(param_idx++, pattern);
    }
    stmt.bind_int64(param_idx++, static_cast<std::int64_t>(limit > 0 ? limit : 50));
    stmt.bind_int64(param_idx++, static_cast<std::int64_t>(offset));

    std::vector<contracts::ProductDto> products;
    while (true) {
        auto step = stmt.step();
        if (!step.is_success()) {
            return contracts::Result<std::vector<contracts::ProductDto>>::fail(step.error_code(), step.error_message());
        }
        if (!step.value()) break;

        contracts::ProductDto dto;
        dto.id = stmt.get_text(0);
        dto.sku = stmt.get_text(1);
        dto.barcode = stmt.is_null(2) ? "" : stmt.get_text(2);
        dto.name = stmt.get_text(3);
        dto.category = stmt.get_text(4);
        dto.price = contracts::Money(stmt.get_int64(5));
        dto.is_prepared = stmt.get_int64(6) != 0;
        dto.is_active = stmt.get_int64(7) != 0;
        dto.has_image = stmt.get_int64(8) != 0;
        dto.stock_units = 0;

        dto.is_combo = stmt.get_int64(9) != 0;
        products.push_back(dto);
    }
    // Existencias de toda la página con un número fijo de consultas (sin una consulta por producto).
    fill_stock_bulk(db_, products);
    fill_tax_label_bulk(db_, products);

    return contracts::Result<std::vector<contracts::ProductDto>>::ok(products);
}

contracts::Result<contracts::ProductDto> SqliteCatalogService::get_product_by_id(const std::string& product_id) {
    if (!account_service_ || !account_service_->is_authenticated()) {
        return contracts::Result<contracts::ProductDto>::fail(contracts::ErrorCode::Forbidden, "Se requiere inicio de sesión");
    }
    auto prep = db_.prepare(
        "SELECT p.id, p.sku, p.barcode, p.name, p.category, p.price_cents, "
        "p.is_prepared, p.is_active, (CASE WHEN img.id IS NOT NULL THEN 1 ELSE 0 END), p.is_combo "
        "FROM products p "
        "LEFT JOIN product_images img ON p.id = img.product_id "
        "WHERE p.id = ?;"
    );
    if (!prep.is_success()) {
        return contracts::Result<contracts::ProductDto>::fail(prep.error_code(), prep.error_message());
    }

    auto stmt = std::move(prep.value());
    stmt.bind_text(1, product_id);
    auto step = stmt.step();
    if (!step.is_success()) {
        return contracts::Result<contracts::ProductDto>::fail(step.error_code(), step.error_message());
    }
    if (!step.value()) {
        return contracts::Result<contracts::ProductDto>::fail(contracts::ErrorCode::NotFound, "Producto no encontrado");
    }

    contracts::ProductDto dto;
    dto.id = stmt.get_text(0);
    dto.sku = stmt.get_text(1);
    dto.barcode = stmt.is_null(2) ? "" : stmt.get_text(2);
    dto.name = stmt.get_text(3);
    dto.category = stmt.get_text(4);
    dto.price = contracts::Money(stmt.get_int64(5));
    dto.is_prepared = stmt.get_int64(6) != 0;
    dto.is_active = stmt.get_int64(7) != 0;
    dto.has_image = stmt.get_int64(8) != 0;
    dto.is_combo = stmt.get_int64(9) != 0;
    fill_stock_info(db_, dto);
    fill_tax_label(db_, dto);

    return contracts::Result<contracts::ProductDto>::ok(dto);
}

contracts::Result<contracts::ProductDto> SqliteCatalogService::get_product_by_sku_or_barcode(const std::string& code) {
    if (!account_service_ || !account_service_->is_authenticated()) {
        return contracts::Result<contracts::ProductDto>::fail(contracts::ErrorCode::Forbidden, "Se requiere inicio de sesión");
    }
    auto prep = db_.prepare(
        "SELECT p.id, p.sku, p.barcode, p.name, p.category, p.price_cents, "
        "p.is_prepared, p.is_active, (CASE WHEN img.id IS NOT NULL THEN 1 ELSE 0 END), p.is_combo "
        "FROM products p "
        "LEFT JOIN product_images img ON p.id = img.product_id "
        "WHERE p.sku = ? OR p.barcode = ?;"
    );
    if (!prep.is_success()) {
        return contracts::Result<contracts::ProductDto>::fail(prep.error_code(), prep.error_message());
    }

    auto stmt = std::move(prep.value());
    stmt.bind_text(1, code);
    stmt.bind_text(2, code);
    auto step = stmt.step();
    if (!step.is_success()) {
        return contracts::Result<contracts::ProductDto>::fail(step.error_code(), step.error_message());
    }
    if (!step.value()) {
        return contracts::Result<contracts::ProductDto>::fail(contracts::ErrorCode::NotFound, "Producto no encontrado con el código especificado");
    }

    contracts::ProductDto dto;
    dto.id = stmt.get_text(0);
    dto.sku = stmt.get_text(1);
    dto.barcode = stmt.is_null(2) ? "" : stmt.get_text(2);
    dto.name = stmt.get_text(3);
    dto.category = stmt.get_text(4);
    dto.price = contracts::Money(stmt.get_int64(5));
    dto.is_prepared = stmt.get_int64(6) != 0;
    dto.is_active = stmt.get_int64(7) != 0;
    dto.has_image = stmt.get_int64(8) != 0;
    dto.is_combo = stmt.get_int64(9) != 0;
    fill_stock_info(db_, dto);
    fill_tax_label(db_, dto);

    return contracts::Result<contracts::ProductDto>::ok(dto);
}

contracts::Result<std::vector<std::string>> SqliteCatalogService::list_categories() {
    if (!account_service_ || !account_service_->is_authenticated()) {
        return contracts::Result<std::vector<std::string>>::fail(contracts::ErrorCode::Forbidden, "Se requiere inicio de sesión");
    }
    auto prep = db_.prepare("SELECT DISTINCT category FROM products WHERE is_active = 1 ORDER BY category ASC;");
    if (!prep.is_success()) {
        return contracts::Result<std::vector<std::string>>::fail(prep.error_code(), prep.error_message());
    }

    auto stmt = std::move(prep.value());
    std::vector<std::string> cats;
    while (true) {
        auto step = stmt.step();
        if (!step.is_success()) {
            return contracts::Result<std::vector<std::string>>::fail(step.error_code(), step.error_message());
        }
        if (!step.value()) break;
        cats.push_back(stmt.get_text(0));
    }
    return contracts::Result<std::vector<std::string>>::ok(cats);
}

contracts::Result<contracts::ProductDto> SqliteCatalogService::create_product(const contracts::CreateProductDto& input) {
    auto perm_res = check_permission_or_fail("inventory.manage_products");
    if (!perm_res.is_success()) {
        return contracts::Result<contracts::ProductDto>::fail(perm_res.error_code(), perm_res.error_message());
    }

    auto inserted = writes::insert_product_row(db_, input);
    if (!inserted.is_success()) {
        return contracts::Result<contracts::ProductDto>::fail(inserted.error_code(), inserted.error_message());
    }
    const std::string product_id = inserted.value();

    // B14: un producto directo controla existencia por omisión (ingrediente por piezas enlazado, receta de 1 pieza).
    bool tracked = false;
    if (!input.is_prepared && (input.track_stock || !input.link_ingredient_id.empty())) {
        auto linked = link_direct_stock(product_id, input.name, input.sku, input.link_ingredient_id);
        if (!linked.is_success()) {
            auto del = db_.prepare("DELETE FROM products WHERE id = ?;");
            if (del.is_success()) { auto st = std::move(del.value()); st.bind_text(1, product_id); st.step(); }
            return contracts::Result<contracts::ProductDto>::fail(linked.error_code(), linked.error_message());
        }
        tracked = true;
    }

    if (account_service_) {
        account_service_->record_audit_event("PRODUCT_CREATED", "Producto creado: " + input.name + " (" + input.sku + ")");
    }

    contracts::ProductDto dto;
    dto.id = product_id;
    dto.sku = input.sku;
    dto.barcode = input.barcode;
    dto.name = input.name;
    dto.category = input.category;
    dto.price = input.price;
    dto.is_prepared = input.is_prepared;
    dto.is_active = true;
    dto.has_image = false;
    dto.stock_units = 0;
    dto.stock_tracked = tracked;
    // B17: estado y último movimiento reales (un directo enlazado a un ingrediente que ya tiene existencias y
    // movimientos los trae). Sin control (track_stock falso o preparado sin receta) quedan vacíos como siempre.
    if (tracked) fill_stock_info(db_, dto);
    fill_tax_label(db_, dto);

    return contracts::Result<contracts::ProductDto>::ok(dto);
}

contracts::OperationResult SqliteCatalogService::link_direct_stock(
    const std::string& product_id, const std::string& product_name, const std::string& sku, const std::string& link_ingredient_id
) {
    auto tx = db_.begin_transaction();
    if (!tx.is_success()) return tx;
    auto res = writes::insert_direct_stock(db_, product_id, product_name, sku, link_ingredient_id);
    if (!res.is_success()) {
        db_.rollback_transaction();
        return res;
    }
    auto commit = db_.commit_transaction();
    if (!commit.is_success()) { db_.rollback_transaction(); return commit; }
    return contracts::OperationResult::ok();
}

contracts::OperationResult SqliteCatalogService::enable_stock_for_direct_product(
    const std::string& product_id, const std::string& link_ingredient_id
) {
    auto perm_res = check_permission_or_fail("inventory.manage_products");
    if (!perm_res.is_success()) return perm_res;
    auto product = get_product_by_id(product_id);
    if (!product.is_success()) return contracts::OperationResult::fail(product.error_code(), product.error_message());
    const auto& p = product.value();
    if (p.is_combo) return contracts::OperationResult::fail(contracts::ErrorCode::InvalidState, "Un combo toma sus existencias de los productos que lo forman.");
    if (p.is_prepared) return contracts::OperationResult::fail(contracts::ErrorCode::InvalidState, "Un producto preparado controla sus existencias con su receta.");
    if (p.stock_tracked) return contracts::OperationResult::fail(contracts::ErrorCode::Conflict, "Este producto ya controla sus existencias.");
    auto linked = link_direct_stock(product_id, p.name, p.sku, link_ingredient_id);
    if (!linked.is_success()) return linked;
    if (account_service_) {
        account_service_->record_audit_event("PRODUCT_STOCK_ENABLED", "Existencia controlada para el producto: " + p.name + " (" + p.sku + ")");
    }
    return contracts::OperationResult::ok();
}

contracts::OperationResult SqliteCatalogService::update_product(const contracts::UpdateProductDto& input) {
    auto perm_res = check_permission_or_fail("inventory.manage_products");
    if (!perm_res.is_success()) return perm_res;

    if (input.product_id.empty()) {
        return contracts::OperationResult::fail(contracts::ErrorCode::InvalidInput, "ID de producto requerido");
    }

    auto current_prod = get_product_by_id(input.product_id);
    if (!current_prod.is_success()) {
        return contracts::OperationResult::fail(current_prod.error_code(), current_prod.error_message());
    }

    if (input.price.has_value() && input.price.value().cents() < 0) {
        return contracts::OperationResult::fail(contracts::ErrorCode::InvalidInput, "El precio no puede ser negativo");
    }

    if (input.sku.has_value() && !input.sku.value().empty()) {
        auto prep_sku = db_.prepare("SELECT COUNT(*) FROM products WHERE sku = ? AND id != ?;");
        if (prep_sku.is_success()) {
            auto stmt_sku = std::move(prep_sku.value());
            stmt_sku.bind_text(1, input.sku.value());
            stmt_sku.bind_text(2, input.product_id);
            if (stmt_sku.step().is_success() && stmt_sku.get_int64(0) > 0) {
                return contracts::OperationResult::fail(contracts::ErrorCode::Conflict, "El SKU ya existe en otro producto");
            }
        }
    }

    if (input.barcode.has_value() && !input.barcode.value().empty()) {
        auto prep_bc = db_.prepare("SELECT COUNT(*) FROM products WHERE barcode = ? AND id != ?;");
        if (prep_bc.is_success()) {
            auto stmt_bc = std::move(prep_bc.value());
            stmt_bc.bind_text(1, input.barcode.value());
            stmt_bc.bind_text(2, input.product_id);
            if (stmt_bc.step().is_success() && stmt_bc.get_int64(0) > 0) {
                return contracts::OperationResult::fail(contracts::ErrorCode::Conflict, "El código de barras ya existe en otro producto");
            }
        }
    }

    std::string new_sku = input.sku.value_or(current_prod.value().sku);
    std::string new_barcode = input.barcode.value_or(current_prod.value().barcode);
    std::string new_name = input.name.value_or(current_prod.value().name);
    std::string new_category = input.category.value_or(current_prod.value().category);
    contracts::Money new_price = input.price.value_or(current_prod.value().price);
    bool new_is_prepared = input.is_prepared.value_or(current_prod.value().is_prepared);
    bool new_is_active = input.is_active.value_or(current_prod.value().is_active);

    auto prep = db_.prepare(
        "UPDATE products SET sku = ?, barcode = ?, name = ?, category = ?, "
        "price_cents = ?, is_prepared = ?, is_active = ?, updated_at = ?, updated_at_utc = ? WHERE id = ?;"
    );
    if (!prep.is_success()) {
        return contracts::OperationResult::fail(prep.error_code(), prep.error_message());
    }

    auto stmt = std::move(prep.value());
    stmt.bind_text(1, new_sku);
    if (new_barcode.empty()) {
        stmt.bind_null(2);
    } else {
        stmt.bind_text(2, new_barcode);
    }
    stmt.bind_text(3, new_name);
    stmt.bind_text(4, new_category);
    stmt.bind_int64(5, new_price.cents());
    stmt.bind_int64(6, new_is_prepared ? 1 : 0);
    stmt.bind_int64(7, new_is_active ? 1 : 0);
    const auto upd_ts = domain::now();
    stmt.bind_text(8, upd_ts.local);
    stmt.bind_text(9, upd_ts.utc);
    stmt.bind_text(10, input.product_id);

    auto step = stmt.step();
    if (!step.is_success()) {
        return contracts::OperationResult::fail(step.error_code(), step.error_message());
    }

    if (account_service_) {
        account_service_->record_audit_event("PRODUCT_UPDATED", "Producto actualizado: " + new_name + " (" + input.product_id + ")");
    }

    return contracts::OperationResult::ok();
}

contracts::OperationResult SqliteCatalogService::deactivate_product(const std::string& product_id) {
    auto perm_res = check_permission_or_fail("inventory.manage_products");
    if (!perm_res.is_success()) return perm_res;

    auto current_prod = get_product_by_id(product_id);
    if (!current_prod.is_success()) {
        return contracts::OperationResult::fail(current_prod.error_code(), current_prod.error_message());
    }

    auto prep = db_.prepare("UPDATE products SET is_active = 0, updated_at = ?, updated_at_utc = ? WHERE id = ?;");
    if (!prep.is_success()) {
        return contracts::OperationResult::fail(prep.error_code(), prep.error_message());
    }

    auto stmt = std::move(prep.value());
    const auto act_ts = domain::now();
    stmt.bind_text(1, act_ts.local);
    stmt.bind_text(2, act_ts.utc);
    stmt.bind_text(3, product_id);
    auto step = stmt.step();
    if (!step.is_success()) {
        return contracts::OperationResult::fail(step.error_code(), step.error_message());
    }

    if (account_service_) {
        account_service_->record_audit_event("PRODUCT_DEACTIVATED", "Producto desactivado: " + current_prod.value().name + " (" + product_id + ")");
    }

    return contracts::OperationResult::ok();
}

contracts::OperationResult SqliteCatalogService::reactivate_product(const std::string& product_id) {
    auto perm_res = check_permission_or_fail("inventory.manage_products");
    if (!perm_res.is_success()) return perm_res;

    auto current_prod = get_product_by_id(product_id);
    if (!current_prod.is_success()) {
        return contracts::OperationResult::fail(current_prod.error_code(), current_prod.error_message());
    }

    auto prep = db_.prepare("UPDATE products SET is_active = 1, updated_at = ?, updated_at_utc = ? WHERE id = ?;");
    if (!prep.is_success()) {
        return contracts::OperationResult::fail(prep.error_code(), prep.error_message());
    }

    auto stmt = std::move(prep.value());
    const auto act_ts = domain::now();
    stmt.bind_text(1, act_ts.local);
    stmt.bind_text(2, act_ts.utc);
    stmt.bind_text(3, product_id);
    auto step = stmt.step();
    if (!step.is_success()) {
        return contracts::OperationResult::fail(step.error_code(), step.error_message());
    }

    if (account_service_) {
        account_service_->record_audit_event("PRODUCT_REACTIVATED", "Producto reactivado: " + current_prod.value().name + " (" + product_id + ")");
    }

    return contracts::OperationResult::ok();
}

contracts::OperationResult SqliteCatalogService::set_product_image(
    const std::string& product_id,
    const std::string& /*mime_type*/,
    const std::vector<std::uint8_t>& image_bytes
) {
    auto perm_res = check_permission_or_fail("inventory.manage_products");
    if (!perm_res.is_success()) return perm_res;

    auto current_prod = get_product_by_id(product_id);
    if (!current_prod.is_success()) {
        return contracts::OperationResult::fail(current_prod.error_code(), current_prod.error_message());
    }

    // Validar tamaño máximo: 100 KB = 102,400 bytes
    constexpr std::size_t MAX_IMAGE_BYTES = 100 * 1024;
    if (image_bytes.size() > MAX_IMAGE_BYTES) {
        return contracts::OperationResult::fail(
            contracts::ErrorCode::InvalidInput,
            "La imagen excede el límite máximo de 100 KB"
        );
    }

    // Validar bytes mágicos para formatos soportados (JPEG, PNG, WebP)
    std::string detected_mime;
    if (!validate_image_header(image_bytes, detected_mime)) {
        return contracts::OperationResult::fail(
            contracts::ErrorCode::InvalidInput,
            "Formato de imagen inválido o no reconocido. Se admiten JPEG, PNG y WebP"
        );
    }

    std::string img_id = "img-" + product_id;
    auto prep = db_.prepare(
        "INSERT OR REPLACE INTO product_images (id, product_id, mime_type, image_blob, thumbnail_blob, updated_at, updated_at_utc) "
        "VALUES (?, ?, ?, ?, ?, ?, ?);"
    );
    if (!prep.is_success()) {
        return contracts::OperationResult::fail(prep.error_code(), prep.error_message());
    }

    auto stmt = std::move(prep.value());
    stmt.bind_text(1, img_id);
    stmt.bind_text(2, product_id);
    stmt.bind_text(3, detected_mime);
    stmt.bind_blob(4, image_bytes);
    stmt.bind_blob(5, image_bytes); // Miniatura preservada
    const auto img_ts = domain::now();
    stmt.bind_text(6, img_ts.local);
    stmt.bind_text(7, img_ts.utc);

    auto step = stmt.step();
    if (!step.is_success()) {
        return contracts::OperationResult::fail(step.error_code(), step.error_message());
    }

    if (account_service_) {
        account_service_->record_audit_event("PRODUCT_IMAGE_SET", "Imagen asignada para producto: " + product_id);
    }

    return contracts::OperationResult::ok();
}

contracts::Result<contracts::ProductImageDto> SqliteCatalogService::get_product_image(const std::string& product_id) {
    if (!account_service_ || !account_service_->is_authenticated()) {
        return contracts::Result<contracts::ProductImageDto>::fail(contracts::ErrorCode::Forbidden, "Se requiere inicio de sesión");
    }
    auto prep = db_.prepare("SELECT mime_type, image_blob, thumbnail_blob FROM product_images WHERE product_id = ?;");
    if (!prep.is_success()) {
        return contracts::Result<contracts::ProductImageDto>::fail(prep.error_code(), prep.error_message());
    }

    auto stmt = std::move(prep.value());
    stmt.bind_text(1, product_id);
    auto step = stmt.step();
    if (!step.is_success()) {
        return contracts::Result<contracts::ProductImageDto>::fail(step.error_code(), step.error_message());
    }
    if (!step.value()) {
        return contracts::Result<contracts::ProductImageDto>::fail(contracts::ErrorCode::NotFound, "No se encontró imagen para el producto");
    }

    contracts::ProductImageDto dto;
    dto.product_id = product_id;
    dto.mime_type = stmt.get_text(0);
    dto.image_blob = stmt.get_blob(1);
    dto.thumbnail_blob = stmt.get_blob(2);

    return contracts::Result<contracts::ProductImageDto>::ok(dto);
}

contracts::OperationResult SqliteCatalogService::remove_product_image(const std::string& product_id) {
    auto perm_res = check_permission_or_fail("inventory.manage_products");
    if (!perm_res.is_success()) return perm_res;

    auto prep = db_.prepare("DELETE FROM product_images WHERE product_id = ?;");
    if (!prep.is_success()) {
        return contracts::OperationResult::fail(prep.error_code(), prep.error_message());
    }

    auto stmt = std::move(prep.value());
    stmt.bind_text(1, product_id);
    auto step = stmt.step();
    if (!step.is_success()) {
        return contracts::OperationResult::fail(step.error_code(), step.error_message());
    }

    if (account_service_) {
        account_service_->record_audit_event("PRODUCT_IMAGE_REMOVED", "Imagen eliminada para producto: " + product_id);
    }

    return contracts::OperationResult::ok();
}

contracts::Result<contracts::RecipeDto> SqliteCatalogService::get_recipe(const std::string& product_id) {
    if (!account_service_ || !account_service_->is_authenticated()) {
        return contracts::Result<contracts::RecipeDto>::fail(contracts::ErrorCode::Forbidden, "Se requiere inicio de sesión");
    }
    auto current_prod = get_product_by_id(product_id);
    if (!current_prod.is_success()) {
        return contracts::Result<contracts::RecipeDto>::fail(current_prod.error_code(), current_prod.error_message());
    }

    auto prep_rec = db_.prepare(
        "SELECT id, version FROM recipes WHERE product_id = ? ORDER BY version DESC LIMIT 1;"
    );
    if (!prep_rec.is_success()) {
        return contracts::Result<contracts::RecipeDto>::fail(prep_rec.error_code(), prep_rec.error_message());
    }

    auto stmt_rec = std::move(prep_rec.value());
    stmt_rec.bind_text(1, product_id);
    auto step_rec = stmt_rec.step();
    if (!step_rec.is_success()) {
        return contracts::Result<contracts::RecipeDto>::fail(step_rec.error_code(), step_rec.error_message());
    }
    if (!step_rec.value()) {
        return contracts::Result<contracts::RecipeDto>::fail(contracts::ErrorCode::NotFound, "No existe receta configurada para este producto");
    }

    contracts::RecipeDto recipe;
    recipe.recipe_id = stmt_rec.get_text(0);
    recipe.product_id = product_id;
    recipe.version = static_cast<int>(stmt_rec.get_int64(1));

    // Obtener los ingredientes de la receta
    auto prep_items = db_.prepare(
        "SELECT ri.ingredient_id, i.name, ri.quantity_base_units, i.base_unit "
        "FROM recipe_items ri "
        "JOIN ingredients i ON ri.ingredient_id = i.id "
        "WHERE ri.recipe_id = ? "
        "ORDER BY i.name ASC;"
    );
    if (!prep_items.is_success()) {
        return contracts::Result<contracts::RecipeDto>::fail(prep_items.error_code(), prep_items.error_message());
    }

    auto stmt_items = std::move(prep_items.value());
    stmt_items.bind_text(1, recipe.recipe_id);

    std::int64_t total_estimated_cents = 0;
    while (true) {
        auto step_it = stmt_items.step();
        if (!step_it.is_success()) {
            return contracts::Result<contracts::RecipeDto>::fail(step_it.error_code(), step_it.error_message());
        }
        if (!step_it.value()) break;

        contracts::RecipeItemDto item;
        item.ingredient_id = stmt_items.get_text(0);
        item.ingredient_name = stmt_items.get_text(1);
        item.quantity_base_units = stmt_items.get_int64(2);
        item.base_unit = stmt_items.get_text(3);
        recipe.items.push_back(item);

        // Calcular costo proporcional exacto desde la última entrada de compra
        auto prep_pe = db_.prepare(
            "SELECT total_cost_cents, base_units_purchased FROM purchase_entries "
            "WHERE ingredient_id = ? ORDER BY rowid DESC LIMIT 1;"
        );
        if (prep_pe.is_success()) {
            auto stmt_pe = std::move(prep_pe.value());
            stmt_pe.bind_text(1, item.ingredient_id);
            auto step_pe = stmt_pe.step();
            if (step_pe.is_success() && step_pe.value()) {
                // Hay una entrada de compra registrada
                std::int64_t pe_cost_cents = stmt_pe.get_int64(0);
                std::int64_t pe_base_units = stmt_pe.get_int64(1);
                if (pe_base_units > 0 && pe_cost_cents > 0) {
                    auto prop_cost = domain::UnitConverter::calculate_proportional_cost(
                        contracts::Money(pe_cost_cents),
                        pe_base_units,
                        item.quantity_base_units
                    );
                    if (prop_cost.is_success()) {
                        total_estimated_cents += prop_cost.value().cents();
                    }
                }
            }
        }
    }

    // Los costos solo los ve quien tiene inventory.manage_products (campo obsoleto: ver get_recipe_costing).
    const bool can_see_costs = !account_service_ ||
        (account_service_->is_authenticated() && account_service_->has_permission("inventory.manage_products"));
    recipe.estimated_cost_per_portion = can_see_costs ? contracts::Money(total_estimated_cents) : contracts::Money::zero();
    return contracts::Result<contracts::RecipeDto>::ok(recipe);
}

contracts::OperationResult SqliteCatalogService::set_recipe(
    const std::string& product_id,
    const std::vector<contracts::RecipeItemDto>& items
) {
    auto perm_res = check_permission_or_fail("inventory.manage_products");
    if (!perm_res.is_success()) return perm_res;

    auto current_prod = get_product_by_id(product_id);
    if (!current_prod.is_success()) {
        return contracts::OperationResult::fail(current_prod.error_code(), current_prod.error_message());
    }

    if (current_prod.value().is_combo) {
        return contracts::OperationResult::fail(
            contracts::ErrorCode::InvalidState,
            "Un combo no tiene receta: toma sus existencias de los productos que lo forman."
        );
    }

    auto checked = writes::check_recipe_items(db_, items);
    if (!checked.is_success()) return checked;

    auto tx = db_.begin_transaction();
    if (!tx.is_success()) return tx;

    // Se conservan las recetas anteriores en la base de datos para preservar el historial de versiones.
    // Las ventas y consultas vigentes utilizan automáticamente la versión más reciente (ORDER BY version DESC LIMIT 1).
    int new_version = 1;
    auto inserted = writes::insert_recipe_version(db_, product_id, items, &new_version);
    if (!inserted.is_success()) {
        db_.rollback_transaction();
        return inserted;
    }
    const auto ts = domain::now();

    // Si el producto no estaba marcado como preparado, actualizarlo a preparado
    if (!current_prod.value().is_prepared) {
        auto prep_prep = db_.prepare("UPDATE products SET is_prepared = 1, updated_at = ?, updated_at_utc = ? WHERE id = ?;");
        if (prep_prep.is_success()) {
            auto stmt_prep = std::move(prep_prep.value());
            stmt_prep.bind_text(1, ts.local);
            stmt_prep.bind_text(2, ts.utc);
            stmt_prep.bind_text(3, product_id);
            stmt_prep.step();
        }
    }

    auto commit_res = db_.commit_transaction();
    if (!commit_res.is_success()) {
        db_.rollback_transaction();
        return commit_res;
    }

    if (account_service_) {
        account_service_->record_audit_event(
            "RECIPE_UPDATED",
            "Receta actualizada para producto: " + current_prod.value().name + " (" + product_id + ") v" + std::to_string(new_version)
        );
    }

    return contracts::OperationResult::ok();
}

contracts::Result<contracts::RecipeCostingDto> SqliteCatalogService::get_recipe_costing(const std::string& product_id) {
    using Out = contracts::Result<contracts::RecipeCostingDto>;
    auto perm_res = check_permission_or_fail("inventory.manage_products");
    if (!perm_res.is_success()) return Out::fail(perm_res.error_code(), perm_res.error_message());

    auto product = get_product_by_id(product_id);
    if (!product.is_success()) return Out::fail(product.error_code(), product.error_message());

    auto prep_rec = db_.prepare("SELECT id, version FROM recipes WHERE product_id = ? ORDER BY version DESC LIMIT 1;");
    if (!prep_rec.is_success()) return Out::fail(prep_rec.error_code(), prep_rec.error_message());
    auto stmt_rec = std::move(prep_rec.value());
    stmt_rec.bind_text(1, product_id);
    auto step_rec = stmt_rec.step();
    if (!step_rec.is_success()) return Out::fail(step_rec.error_code(), step_rec.error_message());
    if (!step_rec.value()) {
        return Out::fail(contracts::ErrorCode::NotFound, "No existe receta configurada para este producto");
    }

    contracts::RecipeCostingDto dto;
    dto.product_id = product_id;
    dto.recipe_id = stmt_rec.get_text(0);
    dto.version = static_cast<int>(stmt_rec.get_int64(1));
    dto.price = product.value().price;
    stmt_rec.reset();

    auto prep_items = db_.prepare(
        "SELECT ri.ingredient_id, i.name, ri.quantity_base_units, i.base_unit "
        "FROM recipe_items ri JOIN ingredients i ON ri.ingredient_id = i.id "
        "WHERE ri.recipe_id = ? ORDER BY i.name ASC;"
    );
    if (!prep_items.is_success()) return Out::fail(prep_items.error_code(), prep_items.error_message());
    auto stmt_items = std::move(prep_items.value());
    stmt_items.bind_text(1, dto.recipe_id);

    std::int64_t sum_micro = 0;
    bool all_known = true;
    while (true) {
        auto step = stmt_items.step();
        if (!step.is_success()) return Out::fail(step.error_code(), step.error_message());
        if (!step.value()) break;

        contracts::RecipeCostLineDto line;
        line.ingredient_id = stmt_items.get_text(0);
        line.ingredient_name = stmt_items.get_text(1);
        line.quantity_base_units = stmt_items.get_int64(2);
        line.base_unit = stmt_items.get_text(3);

        auto state = read_stock_state(db_, line.ingredient_id);
        if (!state.is_success()) return Out::fail(state.error_code(), state.error_message());
        auto cost = domain::cost_micro_for_quantity(state.value(), line.quantity_base_units);
        if (cost.is_success()) {
            line.basis = cost.value().from_last_known ? contracts::CostBasis::LastKnown : contracts::CostBasis::CurrentAverage;
            line.cost_micro = cost.value().micro;
            line.cost = contracts::Money(domain::micro_to_cents(line.cost_micro));
            if (cost.value().from_last_known) dto.uses_last_known_cost = true;
            if (line.cost_micro > std::numeric_limits<std::int64_t>::max() - sum_micro) {
                return Out::fail(contracts::ErrorCode::InvalidInput, "Desbordamiento al sumar el costo de la receta");
            }
            sum_micro += line.cost_micro;
        } else if (cost.error_code() == contracts::ErrorCode::NotFound) {
            line.basis = contracts::CostBasis::Unknown;
            all_known = false;
            dto.unknown_ingredient_names.push_back(line.ingredient_name);
        } else {
            return Out::fail(cost.error_code(), cost.error_message());
        }
        dto.lines.push_back(std::move(line));
    }

    // El total se redondea UNA sola vez, a partir de la suma exacta en micro-centavos.
    dto.known_cost_subtotal = contracts::Money(domain::micro_to_cents(sum_micro));
    dto.all_costs_known = all_known;
    if (all_known) {
        dto.cost_per_portion = dto.known_cost_subtotal;
        dto.margin_known = true;
        dto.margin = dto.price - dto.cost_per_portion;
        auto bp = domain::margin_basis_points(dto.margin.cents(), dto.price.cents());
        if (bp.is_success()) {
            dto.margin_percent_known = true;
            dto.margin_basis_points = bp.value();
        }
    }
    return Out::ok(dto);
}

} // namespace app::services

// ---------------------------------------------------------------------------------------------------------------
// B20: escrituras compartidas con la importación (sin permisos, bitácora ni transacciones).
// ---------------------------------------------------------------------------------------------------------------
namespace app::services::writes {

contracts::Result<std::string> insert_product_row(storage::SqliteDatabase& db, const contracts::CreateProductDto& input, bool active) {
    using R = contracts::Result<std::string>;
    if (input.sku.empty()) {
        return R::fail(contracts::ErrorCode::InvalidInput, "El SKU es obligatorio");
    }
    if (input.name.empty()) {
        return R::fail(contracts::ErrorCode::InvalidInput, "El nombre del producto es obligatorio");
    }
    if (input.category.empty()) {
        return R::fail(contracts::ErrorCode::InvalidInput, "La categoría es obligatoria");
    }
    if (input.price.cents() < 0) {
        return R::fail(contracts::ErrorCode::InvalidInput, "El precio no puede ser negativo");
    }

    // Comprobar unicidad de SKU
    auto prep_sku = db.prepare("SELECT COUNT(*) FROM products WHERE sku = ?;");
    if (prep_sku.is_success()) {
        auto stmt_sku = std::move(prep_sku.value());
        stmt_sku.bind_text(1, input.sku);
        if (stmt_sku.step().is_success() && stmt_sku.get_int64(0) > 0) {
            return R::fail(contracts::ErrorCode::Conflict, "El SKU ya existe");
        }
    }

    // Comprobar unicidad de código de barras si fue provisto
    if (!input.barcode.empty()) {
        auto prep_bc = db.prepare("SELECT COUNT(*) FROM products WHERE barcode = ?;");
        if (prep_bc.is_success()) {
            auto stmt_bc = std::move(prep_bc.value());
            stmt_bc.bind_text(1, input.barcode);
            if (stmt_bc.step().is_success() && stmt_bc.get_int64(0) > 0) {
                return R::fail(contracts::ErrorCode::Conflict, "El código de barras ya existe");
            }
        }
    }

    const std::string product_id = generate_id("prod");
    const auto ts = domain::now();

    auto prep_ins = db.prepare(
        "INSERT INTO products (id, sku, barcode, name, category, price_cents, is_prepared, is_active, created_at, updated_at, updated_at_utc) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);"
    );
    if (!prep_ins.is_success()) {
        return R::fail(prep_ins.error_code(), prep_ins.error_message());
    }

    auto stmt_ins = std::move(prep_ins.value());
    stmt_ins.bind_text(1, product_id);
    stmt_ins.bind_text(2, input.sku);
    if (input.barcode.empty()) {
        stmt_ins.bind_null(3);
    } else {
        stmt_ins.bind_text(3, input.barcode);
    }
    stmt_ins.bind_text(4, input.name);
    stmt_ins.bind_text(5, input.category);
    stmt_ins.bind_int64(6, input.price.cents());
    stmt_ins.bind_int64(7, input.is_prepared ? 1 : 0);
    stmt_ins.bind_int64(8, active ? 1 : 0);
    stmt_ins.bind_text(9, ts.local);
    stmt_ins.bind_text(10, ts.local);
    stmt_ins.bind_text(11, ts.utc);

    auto step_ins = stmt_ins.step();
    if (!step_ins.is_success()) {
        return R::fail(step_ins.error_code(), step_ins.error_message());
    }
    return R::ok(product_id);
}

contracts::OperationResult insert_direct_stock(storage::SqliteDatabase& db, const std::string& product_id,
                                               const std::string& product_name, const std::string& sku,
                                               const std::string& link_ingredient_id) {
    std::string ingredient_id = link_ingredient_id;
    const auto ts = domain::now();
    auto fail = [](contracts::ErrorCode code, const std::string& msg) { return contracts::OperationResult::fail(code, msg); };

    if (!ingredient_id.empty()) {
        auto prep = db.prepare("SELECT unit_dimension FROM ingredients WHERE id = ?;");
        if (!prep.is_success()) return fail(prep.error_code(), prep.error_message());
        auto stmt = std::move(prep.value());
        stmt.bind_text(1, ingredient_id);
        auto st = stmt.step();
        if (!st.is_success() || !st.value()) return fail(contracts::ErrorCode::NotFound, "No se encontró el ingrediente elegido.");
        if (stmt.get_text(0) != "COUNT") return fail(contracts::ErrorCode::InvalidInput, "El ingrediente elegido no se cuenta por piezas.");
    } else {
        // Nombre del ingrediente = nombre del producto; si ya existe, se distingue con el SKU.
        std::string ing_name = product_name;
        for (int attempt = 0; attempt < 2; ++attempt) {
            auto prep = db.prepare("SELECT COUNT(*) FROM ingredients WHERE name = ?;");
            if (!prep.is_success()) return fail(prep.error_code(), prep.error_message());
            auto stmt = std::move(prep.value());
            stmt.bind_text(1, ing_name);
            auto st = stmt.step();
            if (st.is_success() && st.value() && stmt.get_int64(0) == 0) break;
            if (attempt == 1) return fail(contracts::ErrorCode::Conflict, "Ya existe un ingrediente con el nombre de este producto. Elija el ingrediente que lo representa.");
            ing_name = product_name + " (" + sku + ")";
        }
        ingredient_id = generate_id("ing");
        auto ins = db.prepare(
            "INSERT INTO ingredients (id, name, unit_dimension, base_unit, current_stock, low_stock_threshold, updated_at, updated_at_utc) "
            "VALUES (?, ?, 'COUNT', 'pz', 0, 0, ?, ?);");
        if (!ins.is_success()) return fail(ins.error_code(), ins.error_message());
        auto stmt = std::move(ins.value());
        stmt.bind_text(1, ingredient_id);
        stmt.bind_text(2, ing_name);
        stmt.bind_text(3, ts.local);
        stmt.bind_text(4, ts.utc);
        auto st = stmt.step();
        if (!st.is_success()) return fail(st.error_code(), st.error_message());
    }

    const std::string recipe_id = generate_id("rcp");
    {
        auto ins = db.prepare("INSERT INTO recipes (id, product_id, version, created_at, updated_at, updated_at_utc) VALUES (?, ?, 1, ?, ?, ?);");
        if (!ins.is_success()) return fail(ins.error_code(), ins.error_message());
        auto stmt = std::move(ins.value());
        stmt.bind_text(1, recipe_id);
        stmt.bind_text(2, product_id);
        stmt.bind_text(3, ts.local);
        stmt.bind_text(4, ts.local);
        stmt.bind_text(5, ts.utc);
        auto st = stmt.step();
        if (!st.is_success()) return fail(st.error_code(), st.error_message());
    }
    {
        auto ins = db.prepare("INSERT INTO recipe_items (id, recipe_id, ingredient_id, quantity_base_units) VALUES (?, ?, ?, 1);");
        if (!ins.is_success()) return fail(ins.error_code(), ins.error_message());
        auto stmt = std::move(ins.value());
        stmt.bind_text(1, generate_id("rcpit"));
        stmt.bind_text(2, recipe_id);
        stmt.bind_text(3, ingredient_id);
        auto st = stmt.step();
        if (!st.is_success()) return fail(st.error_code(), st.error_message());
    }
    return contracts::OperationResult::ok();
}

contracts::OperationResult check_recipe_items(storage::SqliteDatabase& db, const std::vector<contracts::RecipeItemDto>& items) {
    if (items.empty()) {
        return contracts::OperationResult::fail(
            contracts::ErrorCode::InvalidInput,
            "Una receta debe contener al menos un ingrediente"
        );
    }

    for (const auto& it : items) {
        if (it.ingredient_id.empty()) {
            return contracts::OperationResult::fail(contracts::ErrorCode::InvalidInput, "ID de ingrediente inválido");
        }
        if (it.quantity_base_units <= 0) {
            return contracts::OperationResult::fail(
                contracts::ErrorCode::InvalidInput,
                "La cantidad de ingrediente por porción debe ser positiva"
            );
        }

        // Comprobar que el ingrediente existe
        auto prep_chk = db.prepare("SELECT COUNT(*) FROM ingredients WHERE id = ?;");
        if (!prep_chk.is_success()) {
            return contracts::OperationResult::fail(prep_chk.error_code(), prep_chk.error_message());
        }
        auto stmt_chk = std::move(prep_chk.value());
        stmt_chk.bind_text(1, it.ingredient_id);
        if (!stmt_chk.step().is_success() || stmt_chk.get_int64(0) == 0) {
            return contracts::OperationResult::fail(
                contracts::ErrorCode::NotFound,
                "Ingrediente no encontrado: " + it.ingredient_id
            );
        }
    }
    return contracts::OperationResult::ok();
}

contracts::OperationResult insert_recipe_version(storage::SqliteDatabase& db, const std::string& product_id,
                                                 const std::vector<contracts::RecipeItemDto>& items, int* version) {
    // Obtener versión anterior si existe para incrementar número de versión
    int new_version = 1;
    auto prep_v = db.prepare("SELECT version FROM recipes WHERE product_id = ? ORDER BY version DESC LIMIT 1;");
    if (prep_v.is_success()) {
        auto stmt_v = std::move(prep_v.value());
        stmt_v.bind_text(1, product_id);
        auto step_v = stmt_v.step();
        if (step_v.is_success() && step_v.value()) {
            new_version = static_cast<int>(stmt_v.get_int64(0)) + 1;
        }
    }

    const std::string recipe_id = generate_id("rcp");
    const auto ts = domain::now();

    auto prep_rcp = db.prepare("INSERT INTO recipes (id, product_id, version, created_at, updated_at, updated_at_utc) VALUES (?, ?, ?, ?, ?, ?);");
    if (!prep_rcp.is_success()) {
        return contracts::OperationResult::fail(prep_rcp.error_code(), prep_rcp.error_message());
    }
    auto stmt_rcp = std::move(prep_rcp.value());
    stmt_rcp.bind_text(1, recipe_id);
    stmt_rcp.bind_text(2, product_id);
    stmt_rcp.bind_int64(3, new_version);
    stmt_rcp.bind_text(4, ts.local);
    stmt_rcp.bind_text(5, ts.local);
    stmt_rcp.bind_text(6, ts.utc);
    auto step_rcp = stmt_rcp.step();
    if (!step_rcp.is_success()) {
        return contracts::OperationResult::fail(step_rcp.error_code(), step_rcp.error_message());
    }

    // Insertar cada item de la receta
    for (const auto& it : items) {
        auto prep_it = db.prepare(
            "INSERT INTO recipe_items (id, recipe_id, ingredient_id, quantity_base_units) "
            "VALUES (?, ?, ?, ?);"
        );
        if (!prep_it.is_success()) {
            return contracts::OperationResult::fail(prep_it.error_code(), prep_it.error_message());
        }
        auto stmt_it = std::move(prep_it.value());
        stmt_it.bind_text(1, generate_id("rcpit"));
        stmt_it.bind_text(2, recipe_id);
        stmt_it.bind_text(3, it.ingredient_id);
        stmt_it.bind_int64(4, it.quantity_base_units);
        auto step_it = stmt_it.step();
        if (!step_it.is_success()) {
            return contracts::OperationResult::fail(step_it.error_code(), step_it.error_message());
        }
    }
    if (version) *version = new_version;
    return contracts::OperationResult::ok();
}

} // namespace app::services::writes

