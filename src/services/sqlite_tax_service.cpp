#include "app/services/sqlite_tax_service.hpp"

#include <vector>
#include "app/domain/clock.hpp"
#include "app/domain/tax_breakdown.hpp"
#include "app/services/catalog_writes.hpp"
#include "app/services/fiscal_text.hpp"
#include "app/services/identifiers.hpp"
#include "app/services/sale_taxes.hpp"

namespace app::services {

using contracts::ErrorCode;
using contracts::OperationResult;

namespace {

const char* const kNoConfig = "No tienes permiso para cambiar los datos fiscales y los impuestos.";
const char* const kNoProducts = "No tienes permiso para cambiar el impuesto de los productos.";

std::string trim(const std::string& s) {
    const std::size_t b = s.find_first_not_of(" \t");
    if (b == std::string::npos) return "";
    const std::size_t e = s.find_last_not_of(" \t");
    return s.substr(b, e - b + 1);
}

std::string describe(const contracts::FiscalDataDto& d) {
    if (d.empty()) return "sin datos";
    return d.tax_id_label + ": " + d.tax_id + "; razón social: " + d.legal_name + "; régimen: " + d.tax_regime +
           "; dirección: " + d.address + "; código postal: " + d.postal_code;
}

struct TaxRow {
    bool found{false};
    std::string name;
    std::int64_t rate_bp{0};
    bool active{false};
};

TaxRow find_tax(storage::SqliteDatabase& db, const std::string& id) {
    TaxRow out;
    auto prep = db.prepare("SELECT name, rate_bp, is_active FROM taxes WHERE id = ?;");
    if (!prep.is_success()) return out;
    auto st = std::move(prep.value());
    st.bind_text(1, id);
    auto step = st.step();
    if (step.is_success() && step.value()) {
        out.found = true;
        out.name = st.get_text(0);
        out.rate_bp = st.get_int64(1);
        out.active = st.get_int64(2) != 0;
    }
    return out;
}

std::int64_t count_of(storage::SqliteDatabase& db, const char* sql, const std::string& param) {
    auto prep = db.prepare(sql);
    if (!prep.is_success()) return 0;
    auto st = std::move(prep.value());
    st.bind_text(1, param);
    auto step = st.step();
    return step.is_success() && step.value() ? st.get_int64(0) : 0;
}

contracts::TaxUsageDto usage_of(storage::SqliteDatabase& db, const std::string& id) {
    contracts::TaxUsageDto u;
    u.products = count_of(db, "SELECT COUNT(*) FROM products WHERE tax_id = ? AND is_combo = 0;", id);
    u.combos = count_of(db, "SELECT COUNT(*) FROM products WHERE tax_id = ? AND is_combo = 1;", id);
    u.categories = count_of(db, "SELECT COUNT(*) FROM category_tax_defaults WHERE tax_id = ?;", id);
    u.card_surcharge = count_of(db, "SELECT COUNT(*) FROM payment_settings WHERE surcharge_tax_id = ?;", id) > 0;
    return u;
}

std::string counted(std::int64_t n, const char* one, const char* many) {
    return std::to_string(n) + " " + (n == 1 ? one : many);
}

// «3 productos, 1 categoría, 2 combos y el cargo por tarjeta»
std::string usage_text(const contracts::TaxUsageDto& u) {
    std::vector<std::string> parts;
    if (u.products > 0) parts.push_back(counted(u.products, "producto", "productos"));
    if (u.categories > 0) parts.push_back(counted(u.categories, "categoría", "categorías"));
    if (u.combos > 0) parts.push_back(counted(u.combos, "combo", "combos"));
    if (u.card_surcharge) parts.push_back("el cargo por tarjeta");
    std::string out;
    for (std::size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) out += (i + 1 == parts.size()) ? " y " : ", ";
        out += parts[i];
    }
    return out;
}

OperationResult run(storage::SqliteDatabase& db, const char* sql, const std::vector<std::string>& texts) {
    auto prep = db.prepare(sql);
    if (!prep.is_success()) return OperationResult::fail(prep.error_code(), prep.error_message());
    auto st = std::move(prep.value());
    for (std::size_t i = 0; i < texts.size(); ++i) st.bind_text(static_cast<int>(i) + 1, texts[i]);
    auto step = st.step();
    if (!step.is_success()) return OperationResult::fail(step.error_code(), step.error_message());
    return OperationResult::ok();
}

// Nombre y tasa válidos y sin otro impuesto igual (sin distinguir mayúsculas).
OperationResult check_tax(storage::SqliteDatabase& db, const std::string& name, std::int64_t rate_bp, const std::string& own_id) {
    const std::string bad = check_fiscal_text(name, "El nombre del impuesto", 1, 30);
    if (!bad.empty()) return OperationResult::fail(ErrorCode::InvalidInput, bad);
    if (rate_bp < 0 || rate_bp > 10000) return OperationResult::fail(ErrorCode::InvalidInput, "La tasa debe estar entre 0 % y 100 %.");
    auto prep = db.prepare("SELECT COUNT(*) FROM taxes WHERE lower(name) = lower(?) AND rate_bp = ? AND id <> ?;");
    if (!prep.is_success()) return OperationResult::fail(prep.error_code(), prep.error_message());
    auto st = std::move(prep.value());
    st.bind_text(1, name);
    st.bind_int64(2, rate_bp);
    st.bind_text(3, own_id);
    auto step = st.step();
    if (!step.is_success()) return OperationResult::fail(step.error_code(), step.error_message());
    if (step.value() && st.get_int64(0) > 0) return OperationResult::fail(ErrorCode::Conflict, "Ya existe un impuesto con ese nombre y esa tasa.");
    return OperationResult::ok();
}

// El impuesto elegido existe y está activo (vacío = ninguno).
OperationResult check_assignable(storage::SqliteDatabase& db, const std::string& tax_id, std::string& label) {
    label = "ninguno";
    if (tax_id.empty()) return OperationResult::ok();
    const TaxRow row = find_tax(db, tax_id);
    if (!row.found) return OperationResult::fail(ErrorCode::NotFound, "Ese impuesto no existe.");
    if (!row.active) return OperationResult::fail(ErrorCode::InvalidState, "Ese impuesto está desactivado.");
    label = contracts::tax_label(row.name, row.rate_bp);
    return OperationResult::ok();
}

} // namespace

SqliteTaxService::SqliteTaxService(storage::SqliteDatabase& db, std::shared_ptr<contracts::IAccountService> account_service)
    : db_(db), account_service_(std::move(account_service)) {}

OperationResult SqliteTaxService::require(const char* permission, const char* message) const {
    if (!account_service_ || !account_service_->is_authenticated()) return OperationResult::fail(ErrorCode::Forbidden, "Se requiere inicio de sesión");
    if (!account_service_->has_permission(permission)) return OperationResult::fail(ErrorCode::Forbidden, message);
    return OperationResult::ok();
}

OperationResult SqliteTaxService::write(const char* event, const std::function<OperationResult(std::string&)>& work) {
    auto begin = db_.execute("BEGIN IMMEDIATE;");
    if (!begin.is_success()) return OperationResult::fail(begin.error_code(), "No se pudo guardar: " + begin.error_message());
    std::string details;
    OperationResult result = work(details);
    if (result.is_success() && !details.empty()) {
        auto audit = account_service_->record_audit_event(event, details);
        if (!audit.is_success()) result = OperationResult::fail(audit.error_code(), "No se pudo registrar en la bitácora: " + audit.error_message());
    }
    if (result.is_success()) {
        auto commit = db_.execute("COMMIT;");
        if (!commit.is_success()) result = OperationResult::fail(commit.error_code(), commit.error_message());
    }
    if (!result.is_success()) db_.execute("ROLLBACK;");
    return result;
}

contracts::Result<contracts::FiscalDataDto> SqliteTaxService::get_fiscal_data() {
    using R = contracts::Result<contracts::FiscalDataDto>;
    auto perm = require("config.manage", kNoConfig);
    if (!perm.is_success()) return R::fail(perm.error_code(), perm.error_message());
    return R::ok(read_fiscal_data(db_));
}

OperationResult SqliteTaxService::set_fiscal_data(const contracts::FiscalDataDto& input) {
    auto perm = require("config.manage", kNoConfig);
    if (!perm.is_success()) return perm;
    contracts::FiscalDataDto d;
    d.tax_id_label = trim(input.tax_id_label);
    d.tax_id = trim(input.tax_id);
    d.legal_name = trim(input.legal_name);
    d.tax_regime = trim(input.tax_regime);
    d.address = trim(input.address);
    d.postal_code = trim(input.postal_code);
    if (!d.empty()) {
        if (d.tax_id_label.empty() || d.tax_id.empty() || d.legal_name.empty()) {
            return OperationResult::fail(ErrorCode::InvalidInput,
                                         "Escriba el nombre del identificador, su valor y la razón social (o deje todo vacío para quitar los datos).");
        }
        const std::string errors[] = {
            check_fiscal_text(d.tax_id_label, "El nombre del identificador", 2, 20),
            check_fiscal_text(d.tax_id, "El identificador", 3, 30, " -./&"),
            check_fiscal_text(d.legal_name, "La razón social", 1, 150),
            check_fiscal_text(d.tax_regime, "El régimen", 0, 100),
            check_fiscal_text(d.address, "La dirección", 0, 200),
            check_fiscal_text(d.postal_code, "El código postal", 0, 12, " -"),
        };
        for (const auto& e : errors) {
            if (!e.empty()) return OperationResult::fail(ErrorCode::InvalidInput, e);
        }
    }
    auto user = account_service_->current_user();
    if (!user.is_success()) return OperationResult::fail(ErrorCode::Forbidden, "No hay usuario activo");
    return write("FISCAL_DATA_UPDATED", [&](std::string& details) {
        const auto before = read_fiscal_data(db_);
        const auto ts = domain::now();
        auto saved = run(db_,
            "UPDATE business_fiscal SET tax_id_label = ?, tax_id = ?, legal_name = ?, tax_regime = ?, address = ?, postal_code = ?, "
            "updated_at = ?, updated_by = ? WHERE id = 1;",
            {d.tax_id_label, d.tax_id, d.legal_name, d.tax_regime, d.address, d.postal_code, ts.local, user.value().id});
        details = "Datos fiscales: antes [" + describe(before) + "]; ahora [" + describe(d) + "]";
        return saved;
    });
}

contracts::Result<std::vector<contracts::TaxDto>> SqliteTaxService::list_taxes(bool include_inactive) {
    using R = contracts::Result<std::vector<contracts::TaxDto>>;
    if (!account_service_ || !account_service_->is_authenticated()) return R::fail(ErrorCode::Forbidden, "Se requiere inicio de sesión");
    if (!account_service_->has_permission("config.manage") && !account_service_->has_permission("inventory.manage_products")) {
        return R::fail(ErrorCode::Forbidden, "No tienes permiso para ver los impuestos.");
    }
    auto prep = db_.prepare(std::string("SELECT id, name, rate_bp, is_active FROM taxes ") +
                            (include_inactive ? "" : "WHERE is_active = 1 ") + "ORDER BY name COLLATE NOCASE, rate_bp DESC;");
    if (!prep.is_success()) return R::fail(prep.error_code(), prep.error_message());
    auto st = std::move(prep.value());
    std::vector<contracts::TaxDto> out;
    while (true) {
        auto step = st.step();
        if (!step.is_success()) return R::fail(step.error_code(), step.error_message());
        if (!step.value()) break;
        out.push_back(contracts::TaxDto{st.get_text(0), st.get_text(1), st.get_int64(2), st.get_int64(3) != 0});
    }
    return R::ok(std::move(out));
}

contracts::Result<contracts::TaxDto> SqliteTaxService::create_tax(const std::string& name_in, std::int64_t rate_bp) {
    using R = contracts::Result<contracts::TaxDto>;
    auto perm = require("config.manage", kNoConfig);
    if (!perm.is_success()) return R::fail(perm.error_code(), perm.error_message());
    const std::string name = trim(name_in);
    const std::string id = generate_id("tax");
    auto done = write("TAX_CREATED", [&](std::string& details) {
        auto ok = check_tax(db_, name, rate_bp, "");
        if (!ok.is_success()) return ok;
        const auto ts = domain::now();
        auto prep = db_.prepare("INSERT INTO taxes (id, name, rate_bp, is_active, created_at, updated_at) VALUES (?, ?, ?, 1, ?, ?);");
        if (!prep.is_success()) return OperationResult::fail(prep.error_code(), prep.error_message());
        auto st = std::move(prep.value());
        st.bind_text(1, id);
        st.bind_text(2, name);
        st.bind_int64(3, rate_bp);
        st.bind_text(4, ts.local);
        st.bind_text(5, ts.local);
        auto step = st.step();
        if (!step.is_success()) return OperationResult::fail(step.error_code(), step.error_message());
        details = "Impuesto creado: " + contracts::tax_label(name, rate_bp);
        return OperationResult::ok();
    });
    if (!done.is_success()) return R::fail(done.error_code(), done.error_message());
    return R::ok(contracts::TaxDto{id, name, rate_bp, true});
}

OperationResult SqliteTaxService::update_tax(const std::string& tax_id, const std::string& name_in, std::int64_t rate_bp) {
    auto perm = require("config.manage", kNoConfig);
    if (!perm.is_success()) return perm;
    const std::string name = trim(name_in);
    return write("TAX_UPDATED", [&](std::string& details) {
        const TaxRow before = find_tax(db_, tax_id);
        if (!before.found) return OperationResult::fail(ErrorCode::NotFound, "Ese impuesto no existe.");
        auto ok = check_tax(db_, name, rate_bp, tax_id);
        if (!ok.is_success()) return ok;
        if (before.name == name && before.rate_bp == rate_bp) return OperationResult::ok();   // sin cambios
        const auto ts = domain::now();
        auto prep = db_.prepare("UPDATE taxes SET name = ?, rate_bp = ?, updated_at = ? WHERE id = ?;");
        if (!prep.is_success()) return OperationResult::fail(prep.error_code(), prep.error_message());
        auto st = std::move(prep.value());
        st.bind_text(1, name);
        st.bind_int64(2, rate_bp);
        st.bind_text(3, ts.local);
        st.bind_text(4, tax_id);
        auto step = st.step();
        if (!step.is_success()) return OperationResult::fail(step.error_code(), step.error_message());
        details = "Impuesto cambiado: antes " + contracts::tax_label(before.name, before.rate_bp) + "; ahora " +
                  contracts::tax_label(name, rate_bp) + " (solo afecta ventas futuras)";
        return OperationResult::ok();
    });
}

OperationResult SqliteTaxService::set_tax_active(const std::string& tax_id, bool active) {
    auto perm = require("config.manage", kNoConfig);
    if (!perm.is_success()) return perm;
    return write(active ? "TAX_ACTIVATED" : "TAX_DEACTIVATED", [&](std::string& details) {
        const TaxRow row = find_tax(db_, tax_id);
        if (!row.found) return OperationResult::fail(ErrorCode::NotFound, "Ese impuesto no existe.");
        if (row.active == active) return OperationResult::ok();
        if (!active) {
            const auto usage = usage_of(db_, tax_id);
            if (usage.in_use()) {
                return OperationResult::fail(ErrorCode::InvalidState,
                    "No se puede desactivar «" + contracts::tax_label(row.name, row.rate_bp) + "»: está en uso en " + usage_text(usage) +
                    ". Cambie primero esas asignaciones.");
            }
        }
        const auto ts = domain::now();
        auto saved = run(db_, active ? "UPDATE taxes SET is_active = 1, updated_at = ? WHERE id = ?;"
                                     : "UPDATE taxes SET is_active = 0, updated_at = ? WHERE id = ?;", {ts.local, tax_id});
        details = std::string(active ? "Impuesto activado: " : "Impuesto desactivado: ") + contracts::tax_label(row.name, row.rate_bp);
        return saved;
    });
}

contracts::Result<contracts::TaxUsageDto> SqliteTaxService::get_tax_usage(const std::string& tax_id) {
    using R = contracts::Result<contracts::TaxUsageDto>;
    auto perm = require("config.manage", kNoConfig);
    if (!perm.is_success()) return R::fail(perm.error_code(), perm.error_message());
    if (!find_tax(db_, tax_id).found) return R::fail(ErrorCode::NotFound, "Ese impuesto no existe.");
    return R::ok(usage_of(db_, tax_id));
}

contracts::Result<std::vector<contracts::CategoryTaxDto>> SqliteTaxService::list_category_taxes() {
    using R = contracts::Result<std::vector<contracts::CategoryTaxDto>>;
    auto perm = require("config.manage", kNoConfig);
    if (!perm.is_success()) return R::fail(perm.error_code(), perm.error_message());
    auto prep = db_.prepare(
        "SELECT x.category, COALESCE(c.tax_id, '') FROM "
        "(SELECT category FROM products WHERE category <> '' UNION SELECT category FROM category_tax_defaults) x "
        "LEFT JOIN category_tax_defaults c ON c.category = x.category ORDER BY x.category COLLATE NOCASE;");
    if (!prep.is_success()) return R::fail(prep.error_code(), prep.error_message());
    auto st = std::move(prep.value());
    std::vector<contracts::CategoryTaxDto> out;
    while (true) {
        auto step = st.step();
        if (!step.is_success()) return R::fail(step.error_code(), step.error_message());
        if (!step.value()) break;
        out.push_back(contracts::CategoryTaxDto{st.get_text(0), st.get_text(1)});
    }
    return R::ok(std::move(out));
}

OperationResult SqliteTaxService::set_category_tax(const std::string& category, const std::string& tax_id) {
    auto perm = require("config.manage", kNoConfig);
    if (!perm.is_success()) return perm;
    return write("CATEGORY_TAX_SET", [&](std::string& details) {
        if (count_of(db_, "SELECT (SELECT COUNT(*) FROM products WHERE category = ?1) + "
                          "(SELECT COUNT(*) FROM category_tax_defaults WHERE category = ?1);", category) == 0) {
            return OperationResult::fail(ErrorCode::NotFound, "No hay productos en esa categoría.");
        }
        std::string label;
        auto ok = check_assignable(db_, tax_id, label);
        if (!ok.is_success()) return ok;
        auto saved = tax_id.empty()
            ? run(db_, "DELETE FROM category_tax_defaults WHERE category = ?;", {category})
            : run(db_, "INSERT INTO category_tax_defaults (category, tax_id) VALUES (?, ?) "
                       "ON CONFLICT(category) DO UPDATE SET tax_id = excluded.tax_id;", {category, tax_id});
        details = "Impuesto de la categoría «" + category + "»: " + label;
        return saved;
    });
}

contracts::Result<contracts::ProductTaxDto> SqliteTaxService::get_product_tax(const std::string& product_id) {
    using R = contracts::Result<contracts::ProductTaxDto>;
    auto perm = require("inventory.manage_products", kNoProducts);
    if (!perm.is_success()) return R::fail(perm.error_code(), perm.error_message());
    auto prep = db_.prepare(
        "SELECT p.category, COALESCE(p.tax_id, ''), p.tax_product_key, p.tax_unit_key, o.name, o.rate_bp, t.name, t.rate_bp "
        "FROM products p LEFT JOIN taxes o ON o.id = p.tax_id "
        "LEFT JOIN category_tax_defaults c ON c.category = p.category LEFT JOIN taxes t ON t.id = c.tax_id WHERE p.id = ?;");
    if (!prep.is_success()) return R::fail(prep.error_code(), prep.error_message());
    auto st = std::move(prep.value());
    st.bind_text(1, product_id);
    auto step = st.step();
    if (!step.is_success()) return R::fail(step.error_code(), step.error_message());
    if (!step.value()) return R::fail(ErrorCode::NotFound, "No se encontró el producto.");
    contracts::ProductTaxDto out;
    out.product_id = product_id;
    out.category = st.get_text(0);
    out.tax_id = st.get_text(1);
    out.product_key = st.get_text(2);
    out.unit_key = st.get_text(3);
    if (!st.is_null(6)) out.category_tax_label = contracts::tax_label(st.get_text(6), st.get_int64(7));
    out.effective_tax_label = !st.is_null(4) ? contracts::tax_label(st.get_text(4), st.get_int64(5)) : out.category_tax_label;
    return R::ok(std::move(out));
}

OperationResult SqliteTaxService::set_product_tax(const std::string& product_id, const std::string& tax_id,
                                                  const std::string& product_key_in, const std::string& unit_key_in) {
    auto perm = require("inventory.manage_products", kNoProducts);
    if (!perm.is_success()) return perm;
    const std::string product_key = trim(product_key_in), unit_key = trim(unit_key_in);
    for (const auto& e : {check_fiscal_text(product_key, "La clave de producto", 0, kMaxTaxKeyChars),
                          check_fiscal_text(unit_key, "La clave de unidad", 0, kMaxTaxKeyChars)}) {
        if (!e.empty()) return OperationResult::fail(ErrorCode::InvalidInput, e);
    }
    return write("PRODUCT_TAX_SET", [&](std::string& details) {
        auto prep = db_.prepare("SELECT name FROM products WHERE id = ?;");
        if (!prep.is_success()) return OperationResult::fail(prep.error_code(), prep.error_message());
        auto st = std::move(prep.value());
        st.bind_text(1, product_id);
        auto step = st.step();
        if (!step.is_success()) return OperationResult::fail(step.error_code(), step.error_message());
        if (!step.value()) return OperationResult::fail(ErrorCode::NotFound, "No se encontró el producto.");
        const std::string name = st.get_text(0);
        std::string label;
        auto ok = check_assignable(db_, tax_id, label);
        if (!ok.is_success()) return ok;
        auto stored = writes::store_product_tax(db_, product_id, tax_id, product_key, unit_key);
        if (!stored.is_success()) return stored;
        details = "Producto «" + name + "»: impuesto " + (tax_id.empty() ? std::string("según su categoría") : label) +
                  "; clave de producto «" + product_key + "»; clave de unidad «" + unit_key + "»";
        return OperationResult::ok();
    });
}

contracts::Result<contracts::SurchargeTaxDto> SqliteTaxService::get_surcharge_tax() {
    using R = contracts::Result<contracts::SurchargeTaxDto>;
    auto perm = require("config.manage", kNoConfig);
    if (!perm.is_success()) return R::fail(perm.error_code(), perm.error_message());
    auto prep = db_.prepare("SELECT COALESCE(surcharge_tax_id, ''), surcharge_product_key, surcharge_unit_key FROM payment_settings WHERE id = 1;");
    if (!prep.is_success()) return R::fail(prep.error_code(), prep.error_message());
    auto st = std::move(prep.value());
    auto step = st.step();
    if (!step.is_success()) return R::fail(step.error_code(), step.error_message());
    contracts::SurchargeTaxDto out;
    if (step.value()) { out.tax_id = st.get_text(0); out.product_key = st.get_text(1); out.unit_key = st.get_text(2); }
    return R::ok(std::move(out));
}

OperationResult SqliteTaxService::set_surcharge_tax(const contracts::SurchargeTaxDto& data) {
    auto perm = require("config.manage", kNoConfig);
    if (!perm.is_success()) return perm;
    const std::string product_key = trim(data.product_key), unit_key = trim(data.unit_key);
    for (const auto& e : {check_fiscal_text(product_key, "La clave de producto", 0, kMaxTaxKeyChars),
                          check_fiscal_text(unit_key, "La clave de unidad", 0, kMaxTaxKeyChars)}) {
        if (!e.empty()) return OperationResult::fail(ErrorCode::InvalidInput, e);
    }
    return write("SURCHARGE_TAX_SET", [&](std::string& details) {
        std::string label;
        auto ok = check_assignable(db_, data.tax_id, label);
        if (!ok.is_success()) return ok;
        auto prep = db_.prepare("UPDATE payment_settings SET surcharge_tax_id = ?, surcharge_product_key = ?, surcharge_unit_key = ? WHERE id = 1;");
        if (!prep.is_success()) return OperationResult::fail(prep.error_code(), prep.error_message());
        auto st = std::move(prep.value());
        if (data.tax_id.empty()) st.bind_null(1); else st.bind_text(1, data.tax_id);
        st.bind_text(2, product_key);
        st.bind_text(3, unit_key);
        auto step = st.step();
        if (!step.is_success()) return OperationResult::fail(step.error_code(), step.error_message());
        details = "Cargo por tarjeta: impuesto " + label + "; clave de producto «" + product_key + "»; clave de unidad «" + unit_key + "»";
        return OperationResult::ok();
    });
}

contracts::Result<contracts::PriceTaxMode> SqliteTaxService::get_price_tax_mode() {
    using R = contracts::Result<contracts::PriceTaxMode>;
    if (!account_service_ || !account_service_->is_authenticated()) return R::fail(ErrorCode::Forbidden, "Se requiere inicio de sesión");
    return R::ok(read_price_tax_mode(db_));
}

contracts::Result<contracts::PriceModeExampleDto> SqliteTaxService::preview_price_tax_mode(contracts::PriceTaxMode target) {
    using R = contracts::Result<contracts::PriceModeExampleDto>;
    auto perm = require("config.manage", kNoConfig);
    if (!perm.is_success()) return R::fail(perm.error_code(), perm.error_message());
    contracts::PriceModeExampleDto out;
    const contracts::PriceTaxMode current = read_price_tax_mode(db_);
    if (current == target) return R::ok(out);
    // El primer producto activo (por nombre) con precio e impuesto con tasa mayor que 0.
    auto prep = db_.prepare(
        "SELECT p.name, p.price_cents, t.name, t.rate_bp FROM products p "
        "LEFT JOIN category_tax_defaults c ON c.category = p.category JOIN taxes t ON t.id = COALESCE(p.tax_id, c.tax_id) "
        "WHERE p.is_active = 1 AND p.price_cents > 0 AND t.is_active = 1 AND t.rate_bp > 0 "
        "ORDER BY p.name COLLATE NOCASE, p.rowid LIMIT 1;");
    if (!prep.is_success()) return R::fail(prep.error_code(), prep.error_message());
    auto st = std::move(prep.value());
    auto step = st.step();
    if (!step.is_success()) return R::fail(step.error_code(), step.error_message());
    if (!step.value()) return R::ok(out);
    const std::int64_t price = st.get_int64(1), tax = domain::added_tax(price, st.get_int64(3));
    out.available = true;
    out.product_name = st.get_text(0);
    out.tax_label = contracts::tax_label(st.get_text(2), st.get_int64(3));
    // Incluido -> agregado: el cliente pasa de pagar el precio a pagar precio + impuesto; al revés, al contrario.
    out.before = contracts::Money::from_cents(target == contracts::PriceTaxMode::Added ? price : price + tax);
    out.after = contracts::Money::from_cents(target == contracts::PriceTaxMode::Added ? price + tax : price);
    return R::ok(out);
}

OperationResult SqliteTaxService::set_price_tax_mode(contracts::PriceTaxMode mode) {
    auto perm = require("config.manage", kNoConfig);
    if (!perm.is_success()) return perm;
    auto user = account_service_->current_user();
    if (!user.is_success()) return OperationResult::fail(ErrorCode::Forbidden, "No hay usuario activo");
    return write("PRICE_TAX_MODE_SET", [&](std::string& details) {
        const contracts::PriceTaxMode before = read_price_tax_mode(db_);
        if (before == mode) return OperationResult::ok();   // sin cambios
        auto open = db_.prepare("SELECT COUNT(*) FROM shifts WHERE is_open = 1;");
        if (!open.is_success()) return OperationResult::fail(open.error_code(), open.error_message());
        auto open_st = std::move(open.value());
        auto open_step = open_st.step();
        if (!open_step.is_success()) return OperationResult::fail(open_step.error_code(), open_step.error_message());
        if (open_step.value() && open_st.get_int64(0) > 0) {
            return OperationResult::fail(ErrorCode::InvalidState,
                "No se puede cambiar el modo de precios con un turno abierto. Cierra el turno primero y vuelve a intentarlo.");
        }
        const auto ts = domain::now();
        auto saved = run(db_, "UPDATE tax_settings SET price_tax_mode = ?, updated_at = ?, updated_by = ? WHERE id = 1;",
                         {contracts::price_tax_mode_code(mode), ts.local, user.value().id});
        if (!saved.is_success()) return saved;
        // Las cuentas abiertas siguen; sus totales se recalculan con el modo nuevo y la última vista previa ya no vale.
        saved = run(db_, "UPDATE carts SET last_preview_total_cents = NULL;", {});
        if (!saved.is_success()) return saved;
        details = std::string("Modo de precios: de ") + contracts::price_tax_mode_label(before) + " a " + contracts::price_tax_mode_label(mode);
        return OperationResult::ok();
    });
}

} // namespace app::services

namespace app::services::writes {

contracts::OperationResult check_tax_assignable(storage::SqliteDatabase& db, const std::string& tax_id) {
    std::string label;
    return check_assignable(db, tax_id, label);
}

contracts::OperationResult store_product_tax(storage::SqliteDatabase& db, const std::string& product_id, const std::string& tax_id,
                                             const std::string& product_key, const std::string& unit_key) {
    using contracts::OperationResult;
    auto prep = db.prepare("UPDATE products SET tax_id = ?, tax_product_key = ?, tax_unit_key = ? WHERE id = ?;");
    if (!prep.is_success()) return OperationResult::fail(prep.error_code(), prep.error_message());
    auto st = std::move(prep.value());
    if (tax_id.empty()) st.bind_null(1); else st.bind_text(1, tax_id);
    st.bind_text(2, product_key);
    st.bind_text(3, unit_key);
    st.bind_text(4, product_id);
    auto step = st.step();
    if (!step.is_success()) return OperationResult::fail(step.error_code(), step.error_message());
    return OperationResult::ok();
}

} // namespace app::services::writes
