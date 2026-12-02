#include "app/services/sale_taxes.hpp"

#include <algorithm>
#include "app/domain/tax_breakdown.hpp"

namespace app::services {

namespace {

// Prepara, enlaza textos y recorre. Devuelve "" o el mensaje de error.
template <typename Fn>
std::string each_row(storage::SqliteDatabase& db, const char* sql, const std::vector<std::string>& params, Fn fn) {
    auto prep = db.prepare(sql);
    if (!prep.is_success()) return prep.error_message();
    auto st = std::move(prep.value());
    for (std::size_t i = 0; i < params.size(); ++i) st.bind_text(static_cast<int>(i) + 1, params[i]);
    while (true) {
        auto step = st.step();
        if (!step.is_success()) return step.error_message();
        if (!step.value()) return "";
        fn(st);
    }
}

// Regla única del impuesto de un producto: el suyo o, si no tiene, el de su categoría.
constexpr const char* kProductTaxFrom =
    "FROM products p "
    "LEFT JOIN category_tax_defaults c ON c.category = p.category "
    "LEFT JOIN taxes t ON t.id = COALESCE(p.tax_id, c.tax_id)";

void apply_rate(TaxSnapshot& out, const std::string& name, std::int64_t rate_bp, std::int64_t amount, contracts::PriceTaxMode mode) {
    out.has_tax = true;
    out.name = name;
    out.rate_bp = rate_bp;
    if (mode == contracts::PriceTaxMode::Added) {
        out.base = amount;
        out.tax = domain::added_tax(amount, rate_bp);
        out.added = out.tax;
        return;
    }
    const auto split = domain::split_included_tax(amount, rate_bp);
    out.base = split.base;
    out.tax = split.tax;
}

contracts::ShiftTaxRowDto& shift_row(ShiftTaxTotals& totals, const std::string& name, std::int64_t rate_bp) {
    for (auto& r : totals.rows) {
        if (r.name == name && r.rate_bp == rate_bp) return r;
    }
    contracts::ShiftTaxRowDto row;
    row.name = name;
    row.rate_bp = rate_bp;
    totals.rows.push_back(row);
    return totals.rows.back();
}

} // namespace

contracts::FiscalDataDto read_fiscal_data(storage::SqliteDatabase& db) {
    contracts::FiscalDataDto out;
    each_row(db, "SELECT tax_id_label, tax_id, legal_name, tax_regime, address, postal_code, updated_at FROM business_fiscal WHERE id = 1;",
             {}, [&](storage::SqliteStatement& st) {
        out.tax_id_label = st.get_text(0);
        out.tax_id = st.get_text(1);
        out.legal_name = st.get_text(2);
        out.tax_regime = st.get_text(3);
        out.address = st.get_text(4);
        out.postal_code = st.get_text(5);
        out.updated_at = st.get_text(6);
    });
    return out;
}

contracts::PriceTaxMode read_price_tax_mode(storage::SqliteDatabase& db) {
    contracts::PriceTaxMode mode = contracts::PriceTaxMode::Included;
    each_row(db, "SELECT price_tax_mode FROM tax_settings WHERE id = 1;", {}, [&](storage::SqliteStatement& st) {
        if (st.get_text(0) == "ADDED") mode = contracts::PriceTaxMode::Added;
    });
    return mode;
}

std::string snapshot_product_tax(storage::SqliteDatabase& db, const std::string& product_id, std::int64_t amount, TaxSnapshot& out,
                                 contracts::PriceTaxMode mode) {
    out = TaxSnapshot{};
    return each_row(db,
        (std::string("SELECT p.tax_product_key, p.tax_unit_key, t.name, t.rate_bp ") + kProductTaxFrom + " WHERE p.id = ?;").c_str(),
        {product_id}, [&](storage::SqliteStatement& st) {
            out.product_key = st.get_text(0);
            out.unit_key = st.get_text(1);
            if (!st.is_null(2)) apply_rate(out, st.get_text(2), st.get_int64(3), amount, mode);
        });
}

std::string product_tax_rates(storage::SqliteDatabase& db, const std::vector<std::string>& ids,
                              std::map<std::string, std::int64_t>& out) {
    constexpr std::size_t kChunk = 900;   // por debajo del límite de 999 variables de SQLite: 500 productos son una sola consulta
    for (std::size_t i = 0; i < ids.size(); i += kChunk) {
        const std::size_t n = std::min(kChunk, ids.size() - i);
        std::string marks;
        for (std::size_t k = 0; k < n; ++k) marks += (k ? ",?" : "?");
        const std::vector<std::string> chunk(ids.begin() + static_cast<std::ptrdiff_t>(i),
                                             ids.begin() + static_cast<std::ptrdiff_t>(i + n));
        const std::string err = each_row(db,
            (std::string("SELECT p.id, t.rate_bp ") + kProductTaxFrom + " WHERE t.id IS NOT NULL AND p.id IN (" + marks + ");").c_str(),
            chunk, [&](storage::SqliteStatement& st) { out[st.get_text(0)] = st.get_int64(1); });
        if (!err.empty()) return err;
    }
    return "";
}

std::string snapshot_surcharge_tax(storage::SqliteDatabase& db, std::int64_t amount, TaxSnapshot& out) {
    out = TaxSnapshot{};
    return each_row(db,
        "SELECT s.surcharge_product_key, s.surcharge_unit_key, t.name, t.rate_bp FROM payment_settings s "
        "LEFT JOIN taxes t ON t.id = s.surcharge_tax_id WHERE s.id = 1;",
        {}, [&](storage::SqliteStatement& st) {
            out.product_key = st.get_text(0);
            out.unit_key = st.get_text(1);
            // El cargo por tarjeta es un monto final con su impuesto incluido en ambos modos.
            if (!st.is_null(2)) apply_rate(out, st.get_text(2), st.get_int64(3), amount, contracts::PriceTaxMode::Included);
        });
}

std::string compute_shift_taxes(storage::SqliteDatabase& db, const std::string& shift_id, ShiftTaxTotals& out) {
    out = ShiftTaxTotals{};
    // Conceptos de las ventas del turno: líneas y cargos por tarjeta.
    std::string err = each_row(db,
        "SELECT si.tax_name, si.tax_rate_bp, COALESCE(SUM(si.tax_base_cents), 0), COALESCE(SUM(si.tax_cents), 0), "
        "COALESCE(SUM(si.subtotal_cents - si.discount_cents), 0) "
        "FROM sale_items si JOIN sales s ON s.id = si.sale_id WHERE s.shift_id = ? GROUP BY si.tax_name, si.tax_rate_bp;",
        {shift_id}, [&](storage::SqliteStatement& st) {
            if (st.is_null(1)) {
                out.untaxed_sales += st.get_int64(4);
                return;
            }
            auto& row = shift_row(out, st.get_text(0), st.get_int64(1));
            row.base = row.base + contracts::Money::from_cents(st.get_int64(2));
            row.tax = row.tax + contracts::Money::from_cents(st.get_int64(3));
        });
    if (!err.empty()) return err;
    err = each_row(db,
        "SELECT surcharge_tax_name, surcharge_tax_rate_bp, COALESCE(SUM(surcharge_tax_base_cents), 0), COALESCE(SUM(surcharge_tax_cents), 0), "
        "COALESCE(SUM(card_surcharge_cents), 0) FROM sales WHERE shift_id = ? AND card_surcharge_cents > 0 "
        "GROUP BY surcharge_tax_name, surcharge_tax_rate_bp;",
        {shift_id}, [&](storage::SqliteStatement& st) {
            if (st.is_null(1)) {
                out.untaxed_sales += st.get_int64(4);
                return;
            }
            auto& row = shift_row(out, st.get_text(0), st.get_int64(1));
            row.base = row.base + contracts::Money::from_cents(st.get_int64(2));
            row.tax = row.tax + contracts::Money::from_cents(st.get_int64(3));
        });
    if (!err.empty()) return err;
    err = each_row(db,
        "SELECT si.tax_name, si.tax_rate_bp, COALESCE(SUM(ri.tax_base_cents), 0), COALESCE(SUM(ri.tax_cents), 0), "
        "COALESCE(SUM(ri.amount_cents), 0), CASE WHEN ri.tax_base_cents IS NULL THEN 1 ELSE 0 END AS untaxed "
        "FROM refund_items ri JOIN refunds r ON r.id = ri.refund_id JOIN sale_items si ON si.id = ri.sale_item_id "
        "WHERE r.shift_id = ? GROUP BY si.tax_name, si.tax_rate_bp, untaxed;",
        {shift_id}, [&](storage::SqliteStatement& st) {
            if (st.get_int64(5) != 0) {
                out.untaxed_refunds += st.get_int64(4);
                return;
            }
            auto& row = shift_row(out, st.get_text(0), st.get_int64(1));
            row.refunded_base = row.refunded_base + contracts::Money::from_cents(st.get_int64(2));
            row.refunded_tax = row.refunded_tax + contracts::Money::from_cents(st.get_int64(3));
        });
    if (!err.empty()) return err;
    std::sort(out.rows.begin(), out.rows.end(), [](const contracts::ShiftTaxRowDto& a, const contracts::ShiftTaxRowDto& b) {
        return a.rate_bp != b.rate_bp ? a.rate_bp > b.rate_bp : a.name < b.name;
    });
    return "";
}

} // namespace app::services
