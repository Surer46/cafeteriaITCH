#include "app/services/sqlite_cart_service.hpp"
#include "app/domain/manual_discount.hpp"
#include "app/services/identifiers.hpp"
#include "app/services/sale_taxes.hpp"
#include "app/services/operating_context.hpp"
#include "app/domain/clock.hpp"
#include <chrono>
#include <iomanip>
#include <sstream>
#include <atomic>
#include <algorithm>
#include <limits>

namespace app::services {

namespace {

bool safe_multiply(std::int64_t a, std::int64_t b, std::int64_t& result) {
    if (a > 0 && b > 0 && a > std::numeric_limits<std::int64_t>::max() / b) return false;
    if (a < 0 && b < 0 && a < std::numeric_limits<std::int64_t>::max() / b) return false;
    if (a > 0 && b < 0 && b < std::numeric_limits<std::int64_t>::min() / a) return false;
    if (a < 0 && b > 0 && a < std::numeric_limits<std::int64_t>::min() / b) return false;
    result = a * b;
    return true;
}

bool safe_add(std::int64_t a, std::int64_t b, std::int64_t& result) {
    if (b > 0 && a > std::numeric_limits<std::int64_t>::max() - b) return false;
    if (b < 0 && a < std::numeric_limits<std::int64_t>::min() - b) return false;
    result = a + b;
    return true;
}

class TransactionScope {
public:
    explicit TransactionScope(storage::SqliteDatabase& db) : db_(db) {
        begin_res_ = db_.begin_transaction();
    }

    ~TransactionScope() {
        if (begin_res_.is_success() && !committed_) {
            db_.rollback_transaction();
        }
    }

    bool is_active() const { return begin_res_.is_success(); }
    const contracts::OperationResult& begin_result() const { return begin_res_; }

    contracts::OperationResult commit() {
        if (!begin_res_.is_success()) {
            return begin_res_;
        }
        auto res = db_.commit_transaction();
        if (res.is_success()) {
            committed_ = true;
        }
        return res;
    }

private:
    storage::SqliteDatabase& db_;
    contracts::OperationResult begin_res_;
    bool committed_{false};
};

#define CHECK_BIND_OP(expr) \
    do { \
        auto _b_res = (expr); \
        if (!_b_res.is_success()) { \
            return contracts::OperationResult::fail(_b_res.error_code(), _b_res.error_message()); \
        } \
    } while (0)

#define CHECK_BIND_RES(expr, T) \
    do { \
        auto _b_res = (expr); \
        if (!_b_res.is_success()) { \
            return contracts::Result<T>::fail(_b_res.error_code(), _b_res.error_message()); \
        } \
    } while (0)

} // namespace

SqliteCartService::SqliteCartService(
    storage::SqliteDatabase& db,
    std::shared_ptr<contracts::IAccountService> account_service,
    std::shared_ptr<contracts::ICatalogService> catalog_service,
    LocalClock clock
) : db_(db), account_service_(std::move(account_service)), catalog_service_(std::move(catalog_service)), clock_(std::move(clock)) {}

contracts::OperationResult SqliteCartService::check_permission_or_fail(std::string_view perm) const {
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

bool SqliteCartService::validate_line_notes(const std::string& notes, std::string& error) {
    if (notes.length() > 250) {
        error = "La nota de preparación no puede exceder 250 caracteres";
        return false;
    }
    for (char c : notes) {
        auto uc = static_cast<unsigned char>(c);
        if (uc < 32 || uc == 127) {
            error = "Caracteres de control no permitidos en la nota de preparación";
            return false;
        }
    }
    return true;
}

contracts::OperationResult SqliteCartService::touch_cart(const std::string& cart_id) {
    auto prep = db_.prepare("UPDATE carts SET updated_at = ? WHERE id = ?;");
    if (!prep.is_success()) {
        return contracts::OperationResult::fail(prep.error_code(), prep.error_message());
    }
    auto stmt = std::move(prep.value());
    CHECK_BIND_OP(stmt.bind_text(1, domain::now().local));
    CHECK_BIND_OP(stmt.bind_text(2, cart_id));
    auto step = stmt.step();
    if (!step.is_success()) {
        return contracts::OperationResult::fail(step.error_code(), step.error_message());
    }
    return contracts::OperationResult::ok();
}

contracts::Result<std::string> SqliteCartService::get_or_create_cart_id() {
    if (!account_service_ || !account_service_->is_authenticated()) {
        return contracts::Result<std::string>::fail(
            contracts::ErrorCode::Forbidden,
            "Se requiere inicio de sesión para operar el carrito"
        );
    }

    auto u = account_service_->current_user();
    if (!u.is_success()) {
        return contracts::Result<std::string>::fail(
            contracts::ErrorCode::Forbidden,
            "No hay una cuenta activa válida"
        );
    }
    const std::string user_id = u.value().id;
    // Caja del turno abierto del usuario (o la única caja registrada si aún no hay turno)
    auto ctx = resolve_operating_context(db_, user_id, /*allow_no_shift=*/true);
    if (!ctx.is_success()) {
        return contracts::Result<std::string>::fail(ctx.error_code(), ctx.error_message());
    }
    const std::string register_id = ctx.value().register_id;

    // 1. Buscar carrito existente para el usuario y caja actual
    {
        auto prep = db_.prepare("SELECT id FROM carts WHERE user_id = ? AND register_id = ? LIMIT 1;");
        if (!prep.is_success()) {
            return contracts::Result<std::string>::fail(prep.error_code(), prep.error_message());
        }
        auto stmt = std::move(prep.value());
        CHECK_BIND_RES(stmt.bind_text(1, user_id), std::string);
        CHECK_BIND_RES(stmt.bind_text(2, register_id), std::string);
        auto step = stmt.step();
        if (!step.is_success()) {
            return contracts::Result<std::string>::fail(step.error_code(), step.error_message());
        }
        if (step.value()) {
            return contracts::Result<std::string>::ok(stmt.get_text(0));
        }
    }

    // 2. Crear nuevo carrito si no existe
    std::string cart_id = generate_id("cart");
    std::string now = domain::now().local;
    {
        auto prep = db_.prepare("INSERT INTO carts (id, register_id, user_id, updated_at) VALUES (?, ?, ?, ?);");
        if (!prep.is_success()) {
            return contracts::Result<std::string>::fail(prep.error_code(), prep.error_message());
        }
        auto stmt = std::move(prep.value());
        CHECK_BIND_RES(stmt.bind_text(1, cart_id), std::string);
        CHECK_BIND_RES(stmt.bind_text(2, register_id), std::string);
        CHECK_BIND_RES(stmt.bind_text(3, user_id), std::string);
        CHECK_BIND_RES(stmt.bind_text(4, now), std::string);
        auto step = stmt.step();
        if (!step.is_success()) {
            return contracts::Result<std::string>::fail(step.error_code(), step.error_message());
        }
    }

    return contracts::Result<std::string>::ok(cart_id);
}

contracts::Result<contracts::CartSummaryDto> SqliteCartService::get_cart() {
    auto perm = check_permission_or_fail("pos.sell");
    if (!perm.is_success()) {
        return contracts::Result<contracts::CartSummaryDto>::fail(perm.error_code(), perm.error_message());
    }

    auto cart_id_res = get_or_create_cart_id();
    if (!cart_id_res.is_success()) {
        return contracts::Result<contracts::CartSummaryDto>::fail(cart_id_res.error_code(), cart_id_res.error_message());
    }
    const std::string& cart_id = cart_id_res.value();

    const char* sql =
        "SELECT ci.id, ci.product_id, p.sku, p.name, ci.unit_price_cents, ci.quantity, ci.notes "
        "FROM cart_items ci "
        "JOIN products p ON ci.product_id = p.id "
        "WHERE ci.cart_id = ? "
        "ORDER BY ci.rowid ASC;";

    auto prep = db_.prepare(sql);
    if (!prep.is_success()) {
        return contracts::Result<contracts::CartSummaryDto>::fail(prep.error_code(), prep.error_message());
    }

    auto stmt = std::move(prep.value());
    CHECK_BIND_RES(stmt.bind_text(1, cart_id), contracts::CartSummaryDto);

    contracts::CartSummaryDto summary;
    summary.total_items = 0;
    summary.subtotal = contracts::Money::zero();
    summary.discount = contracts::Money::zero();
    summary.total = contracts::Money::zero();

    while (true) {
        auto step = stmt.step();
        if (!step.is_success()) {
            return contracts::Result<contracts::CartSummaryDto>::fail(step.error_code(), step.error_message());
        }
        if (!step.value()) break;

        contracts::CartItemDto item;
        item.line_id = stmt.get_text(0);
        item.product_id = stmt.get_text(1);
        item.sku = stmt.get_text(2);
        item.name = stmt.get_text(3);
        std::int64_t unit_cents = stmt.get_int64(4);
        item.unit_price = contracts::Money(unit_cents);
        item.quantity = stmt.get_int64(5);
        item.notes = stmt.get_text(6);

        std::int64_t subtotal_cents = 0;
        if (!safe_multiply(item.quantity, unit_cents, subtotal_cents)) {
            return contracts::Result<contracts::CartSummaryDto>::fail(
                contracts::ErrorCode::InvalidInput,
                "Desbordamiento numérico al calcular el subtotal de la línea"
            );
        }
        item.subtotal = contracts::Money::from_cents(subtotal_cents);

        std::int64_t new_total_items = 0;
        if (!safe_add(summary.total_items, item.quantity, new_total_items)) {
            return contracts::Result<contracts::CartSummaryDto>::fail(
                contracts::ErrorCode::InvalidInput,
                "Desbordamiento numérico al calcular la cantidad total de artículos"
            );
        }
        summary.total_items = new_total_items;

        std::int64_t new_subtotal = 0;
        if (!safe_add(summary.subtotal.cents(), subtotal_cents, new_subtotal)) {
            return contracts::Result<contracts::CartSummaryDto>::fail(
                contracts::ErrorCode::InvalidInput,
                "Desbordamiento numérico al calcular el subtotal acumulado del carrito"
            );
        }
        summary.subtotal = contracts::Money::from_cents(new_subtotal);
        summary.items.push_back(std::move(item));
    }

    // Promociones (B14): vista previa con la hora local actual. Al cobrar, confirm_sale vuelve a calcular y compara
    // con el total neto que se guarda aquí.
    {
        std::vector<PromoLineIn> promo_in;
        promo_in.reserve(summary.items.size());
        for (const auto& it : summary.items) {
            promo_in.push_back(PromoLineIn{it.product_id, it.quantity, it.unit_price.cents()});
        }
        std::vector<PromoLineOut> promo_out;
        std::string promo_error;
        if (!compute_line_discounts(db_, clock_ ? clock_() : system_local_now(), promo_in, promo_out, promo_error)) {
            return contracts::Result<contracts::CartSummaryDto>::fail(contracts::ErrorCode::InvalidInput, promo_error);
        }
        std::int64_t total_discount = 0;
        for (std::size_t i = 0; i < summary.items.size(); ++i) {
            auto& it = summary.items[i];
            it.line_discount = contracts::Money::from_cents(promo_out[i].discount_cents);
            it.line_total = it.subtotal - it.line_discount;
            it.promotion_name = promo_out[i].promotion_name;
            if (!safe_add(total_discount, promo_out[i].discount_cents, total_discount)) {
                return contracts::Result<contracts::CartSummaryDto>::fail(
                    contracts::ErrorCode::InvalidInput, "Desbordamiento numérico al calcular el descuento total");
            }
        }
        summary.discount = contracts::Money::from_cents(total_discount);
    }

    summary.total = summary.subtotal - summary.discount;
    auto manual = apply_manual_discount(cart_id, summary);
    if (!manual.is_success()) {
        return contracts::Result<contracts::CartSummaryDto>::fail(manual.error_code(), manual.error_message());
    }
    // B25: con precios sin impuesto, el impuesto se suma al neto (la misma cuenta que hace confirm_sale al cobrar).
    summary.price_mode = read_price_tax_mode(db_);
    if (summary.price_mode == contracts::PriceTaxMode::Added) {
        std::int64_t tax = 0, total = 0;
        auto taxed = added_tax_of(summary, summary.manual_discount.cents(), tax);
        if (!taxed.is_success()) {
            return contracts::Result<contracts::CartSummaryDto>::fail(taxed.error_code(), taxed.error_message());
        }
        if (!safe_add(summary.total.cents(), tax, total)) {
            return contracts::Result<contracts::CartSummaryDto>::fail(
                contracts::ErrorCode::InvalidInput, "Desbordamiento numérico al sumar el impuesto al total");
        }
        summary.added_tax = contracts::Money::from_cents(tax);
        summary.total = contracts::Money::from_cents(total);
    }
    {
        auto prep_prev = db_.prepare("UPDATE carts SET last_preview_total_cents = ? WHERE id = ?;");
        if (prep_prev.is_success()) {
            auto stmt_prev = std::move(prep_prev.value());
            stmt_prev.bind_int64(1, summary.total.cents());
            stmt_prev.bind_text(2, cart_id);
            stmt_prev.step();
        }
    }
    return contracts::Result<contracts::CartSummaryDto>::ok(summary);
}

contracts::Result<contracts::CartSummaryDto> SqliteCartService::add_item(
    const std::string& product_id,
    std::int64_t quantity,
    const std::string& notes
) {
    auto perm_check = check_permission_or_fail("pos.sell");
    if (!perm_check.is_success()) {
        return contracts::Result<contracts::CartSummaryDto>::fail(perm_check.error_code(), perm_check.error_message());
    }
    if (!notes.empty()) {
        auto note_perm = check_permission_or_fail("pos.notes");
        if (!note_perm.is_success()) {
            return contracts::Result<contracts::CartSummaryDto>::fail(note_perm.error_code(), note_perm.error_message());
        }
    }

    if (quantity <= 0 || quantity > 1000000) {
        return contracts::Result<contracts::CartSummaryDto>::fail(
            contracts::ErrorCode::InvalidInput,
            "La cantidad debe ser mayor a 0 y menor o igual a 1,000,000"
        );
    }

    std::string note_err;
    if (!validate_line_notes(notes, note_err)) {
        return contracts::Result<contracts::CartSummaryDto>::fail(
            contracts::ErrorCode::InvalidInput,
            note_err
        );
    }

    // 1. Verificar producto y precio activo
    std::int64_t price_cents = 0;
    {
        auto prep = db_.prepare("SELECT price_cents, is_active FROM products WHERE id = ?;");
        if (!prep.is_success()) {
            return contracts::Result<contracts::CartSummaryDto>::fail(prep.error_code(), prep.error_message());
        }
        auto stmt = std::move(prep.value());
        CHECK_BIND_RES(stmt.bind_text(1, product_id), contracts::CartSummaryDto);
        auto step = stmt.step();
        if (!step.is_success()) {
            return contracts::Result<contracts::CartSummaryDto>::fail(step.error_code(), step.error_message());
        }
        if (!step.value()) {
            return contracts::Result<contracts::CartSummaryDto>::fail(
                contracts::ErrorCode::NotFound,
                "Producto no encontrado en catálogo"
            );
        }
        if (stmt.get_int64(1) != 1) {
            return contracts::Result<contracts::CartSummaryDto>::fail(
                contracts::ErrorCode::Conflict,
                "El producto está inactivo en catálogo"
            );
        }
        price_cents = stmt.get_int64(0);
    }

    auto cart_id_res = get_or_create_cart_id();
    if (!cart_id_res.is_success()) {
        return contracts::Result<contracts::CartSummaryDto>::fail(cart_id_res.error_code(), cart_id_res.error_message());
    }
    const std::string& cart_id = cart_id_res.value();

    // Iniciar transacción atómica para garantizar que ante cualquier error el borrador quede idéntico
    TransactionScope tx(db_);
    if (!tx.is_active()) {
        return contracts::Result<contracts::CartSummaryDto>::fail(
            tx.begin_result().error_code(),
            tx.begin_result().error_message()
        );
    }

    // 2. Regla de agrupación: agrupar productos iguales solo cuando coincidan exactamente la nota y el precio unitario
    std::string existing_line_id;
    std::int64_t existing_qty = 0;
    {
        auto prep = db_.prepare("SELECT id, quantity FROM cart_items WHERE cart_id = ? AND product_id = ? AND notes = ? AND unit_price_cents = ? LIMIT 1;");
        if (!prep.is_success()) {
            return contracts::Result<contracts::CartSummaryDto>::fail(prep.error_code(), prep.error_message());
        }
        auto stmt = std::move(prep.value());
        CHECK_BIND_RES(stmt.bind_text(1, cart_id), contracts::CartSummaryDto);
        CHECK_BIND_RES(stmt.bind_text(2, product_id), contracts::CartSummaryDto);
        CHECK_BIND_RES(stmt.bind_text(3, notes), contracts::CartSummaryDto);
        CHECK_BIND_RES(stmt.bind_int64(4, price_cents), contracts::CartSummaryDto);
        auto step = stmt.step();
        if (!step.is_success()) {
            return contracts::Result<contracts::CartSummaryDto>::fail(step.error_code(), step.error_message());
        }
        if (step.value()) {
            existing_line_id = stmt.get_text(0);
            existing_qty = stmt.get_int64(1);
        }
    }

    std::int64_t new_qty = quantity;
    if (!existing_line_id.empty()) {
        if (!safe_add(existing_qty, quantity, new_qty) || new_qty <= 0 || new_qty > 1000000) {
            return contracts::Result<contracts::CartSummaryDto>::fail(
                contracts::ErrorCode::InvalidInput,
                "Desbordamiento numérico en la cantidad acumulada del producto"
            );
        }
    }

    // Validar subtotal de la línea antes de escribir
    std::int64_t line_subtotal = 0;
    if (!safe_multiply(new_qty, price_cents, line_subtotal)) {
        return contracts::Result<contracts::CartSummaryDto>::fail(
            contracts::ErrorCode::InvalidInput,
            "Desbordamiento numérico al calcular el subtotal de la línea"
        );
    }

    if (!existing_line_id.empty()) {
        auto prep = db_.prepare("UPDATE cart_items SET quantity = ? WHERE id = ? AND cart_id = ?;");
        if (!prep.is_success()) {
            return contracts::Result<contracts::CartSummaryDto>::fail(prep.error_code(), prep.error_message());
        }
        auto stmt = std::move(prep.value());
        CHECK_BIND_RES(stmt.bind_int64(1, new_qty), contracts::CartSummaryDto);
        CHECK_BIND_RES(stmt.bind_text(2, existing_line_id), contracts::CartSummaryDto);
        CHECK_BIND_RES(stmt.bind_text(3, cart_id), contracts::CartSummaryDto);
        auto step = stmt.step();
        if (!step.is_success()) {
            return contracts::Result<contracts::CartSummaryDto>::fail(step.error_code(), step.error_message());
        }
    } else {
        std::string line_id = generate_id("line");
        auto prep = db_.prepare("INSERT INTO cart_items (id, cart_id, product_id, quantity, unit_price_cents, notes) VALUES (?, ?, ?, ?, ?, ?);");
        if (!prep.is_success()) {
            return contracts::Result<contracts::CartSummaryDto>::fail(prep.error_code(), prep.error_message());
        }
        auto stmt = std::move(prep.value());
        CHECK_BIND_RES(stmt.bind_text(1, line_id), contracts::CartSummaryDto);
        CHECK_BIND_RES(stmt.bind_text(2, cart_id), contracts::CartSummaryDto);
        CHECK_BIND_RES(stmt.bind_text(3, product_id), contracts::CartSummaryDto);
        CHECK_BIND_RES(stmt.bind_int64(4, quantity), contracts::CartSummaryDto);
        CHECK_BIND_RES(stmt.bind_int64(5, price_cents), contracts::CartSummaryDto);
        CHECK_BIND_RES(stmt.bind_text(6, notes), contracts::CartSummaryDto);
        auto step = stmt.step();
        if (!step.is_success()) {
            return contracts::Result<contracts::CartSummaryDto>::fail(step.error_code(), step.error_message());
        }
    }

    // Actualizar updated_at del carrito (comprobando prepare y step)
    auto touch_res = touch_cart(cart_id);
    if (!touch_res.is_success()) {
        return contracts::Result<contracts::CartSummaryDto>::fail(touch_res.error_code(), touch_res.error_message());
    }

    // Validar integridad completa del carrito (subtotales y acumulados) antes de confirmar transacción
    auto summary_res = get_cart();
    if (!summary_res.is_success()) {
        return summary_res;
    }

    auto commit_res = tx.commit();
    if (!commit_res.is_success()) {
        return contracts::Result<contracts::CartSummaryDto>::fail(commit_res.error_code(), commit_res.error_message());
    }

    return summary_res;
}

contracts::Result<contracts::CartSummaryDto> SqliteCartService::update_quantity(
    const std::string& line_id,
    std::int64_t new_quantity
) {
    auto perm_check = check_permission_or_fail("pos.sell");
    if (!perm_check.is_success()) {
        return contracts::Result<contracts::CartSummaryDto>::fail(perm_check.error_code(), perm_check.error_message());
    }

    auto cart_res = get_or_create_cart_id();
    if (!cart_res.is_success()) {
        return contracts::Result<contracts::CartSummaryDto>::fail(cart_res.error_code(), cart_res.error_message());
    }
    const std::string& cart_id = cart_res.value();

    if (new_quantity < 0) {
        return contracts::Result<contracts::CartSummaryDto>::fail(
            contracts::ErrorCode::InvalidInput,
            "La cantidad no puede ser negativa"
        );
    }

    if (new_quantity == 0) {
        return remove_item(line_id);
    }

    if (new_quantity > 1000000) {
        return contracts::Result<contracts::CartSummaryDto>::fail(
            contracts::ErrorCode::InvalidInput,
            "La cantidad no puede exceder 1,000,000"
        );
    }

    TransactionScope tx(db_);
    if (!tx.is_active()) {
        return contracts::Result<contracts::CartSummaryDto>::fail(
            tx.begin_result().error_code(),
            tx.begin_result().error_message()
        );
    }

    // Comprobar que la línea pertenezca estrictamente al carrito del usuario/caja actual y obtener precio unitario
    std::int64_t unit_price_cents = 0;
    {
        auto prep_chk = db_.prepare("SELECT unit_price_cents FROM cart_items WHERE id = ? AND cart_id = ?;");
        if (!prep_chk.is_success()) {
            return contracts::Result<contracts::CartSummaryDto>::fail(prep_chk.error_code(), prep_chk.error_message());
        }
        auto stmt_chk = std::move(prep_chk.value());
        CHECK_BIND_RES(stmt_chk.bind_text(1, line_id), contracts::CartSummaryDto);
        CHECK_BIND_RES(stmt_chk.bind_text(2, cart_id), contracts::CartSummaryDto);
        auto step_chk = stmt_chk.step();
        if (!step_chk.is_success()) {
            return contracts::Result<contracts::CartSummaryDto>::fail(step_chk.error_code(), step_chk.error_message());
        }
        if (!step_chk.value()) {
            return contracts::Result<contracts::CartSummaryDto>::fail(
                contracts::ErrorCode::NotFound,
                "La línea no pertenece al carrito activo del usuario actual"
            );
        }
        unit_price_cents = stmt_chk.get_int64(0);
    }

    // Pre-validar subtotal de la línea
    std::int64_t line_subtotal = 0;
    if (!safe_multiply(new_quantity, unit_price_cents, line_subtotal)) {
        return contracts::Result<contracts::CartSummaryDto>::fail(
            contracts::ErrorCode::InvalidInput,
            "Desbordamiento numérico al calcular el subtotal de la línea"
        );
    }

    auto prep = db_.prepare("UPDATE cart_items SET quantity = ? WHERE id = ? AND cart_id = ?;");
    if (!prep.is_success()) {
        return contracts::Result<contracts::CartSummaryDto>::fail(prep.error_code(), prep.error_message());
    }
    auto stmt = std::move(prep.value());
    CHECK_BIND_RES(stmt.bind_int64(1, new_quantity), contracts::CartSummaryDto);
    CHECK_BIND_RES(stmt.bind_text(2, line_id), contracts::CartSummaryDto);
    CHECK_BIND_RES(stmt.bind_text(3, cart_id), contracts::CartSummaryDto);
    auto step = stmt.step();
    if (!step.is_success()) {
        return contracts::Result<contracts::CartSummaryDto>::fail(step.error_code(), step.error_message());
    }

    // Actualizar updated_at del carrito
    auto touch_res = touch_cart(cart_id);
    if (!touch_res.is_success()) {
        return contracts::Result<contracts::CartSummaryDto>::fail(touch_res.error_code(), touch_res.error_message());
    }

    // Validar integridad acumulada del carrito antes de confirmar transacción
    auto summary_res = get_cart();
    if (!summary_res.is_success()) {
        return summary_res;
    }

    auto commit_res = tx.commit();
    if (!commit_res.is_success()) {
        return contracts::Result<contracts::CartSummaryDto>::fail(commit_res.error_code(), commit_res.error_message());
    }

    return summary_res;
}

contracts::Result<contracts::CartSummaryDto> SqliteCartService::update_item_notes(
    const std::string& line_id,
    const std::string& notes
) {
    auto perm_check = check_permission_or_fail("pos.notes");
    if (!perm_check.is_success()) {
        return contracts::Result<contracts::CartSummaryDto>::fail(perm_check.error_code(), perm_check.error_message());
    }

    std::string note_err;
    if (!validate_line_notes(notes, note_err)) {
        return contracts::Result<contracts::CartSummaryDto>::fail(
            contracts::ErrorCode::InvalidInput,
            note_err
        );
    }

    auto cart_res = get_or_create_cart_id();
    if (!cart_res.is_success()) {
        return contracts::Result<contracts::CartSummaryDto>::fail(cart_res.error_code(), cart_res.error_message());
    }
    const std::string& cart_id = cart_res.value();

    TransactionScope tx(db_);
    if (!tx.is_active()) {
        return contracts::Result<contracts::CartSummaryDto>::fail(
            tx.begin_result().error_code(),
            tx.begin_result().error_message()
        );
    }

    // Comprobar que la línea pertenezca estrictamente al carrito del usuario/caja actual
    std::string product_id;
    std::int64_t current_qty = 0;
    std::int64_t unit_price_cents = 0;
    {
        auto prep_chk = db_.prepare("SELECT id, product_id, quantity, unit_price_cents FROM cart_items WHERE id = ? AND cart_id = ?;");
        if (!prep_chk.is_success()) {
            return contracts::Result<contracts::CartSummaryDto>::fail(prep_chk.error_code(), prep_chk.error_message());
        }
        auto stmt_chk = std::move(prep_chk.value());
        CHECK_BIND_RES(stmt_chk.bind_text(1, line_id), contracts::CartSummaryDto);
        CHECK_BIND_RES(stmt_chk.bind_text(2, cart_id), contracts::CartSummaryDto);
        auto step_chk = stmt_chk.step();
        if (!step_chk.is_success()) {
            return contracts::Result<contracts::CartSummaryDto>::fail(step_chk.error_code(), step_chk.error_message());
        }
        if (!step_chk.value()) {
            return contracts::Result<contracts::CartSummaryDto>::fail(
                contracts::ErrorCode::NotFound,
                "La línea no pertenece al carrito activo del usuario actual"
            );
        }
        product_id = stmt_chk.get_text(1);
        current_qty = stmt_chk.get_int64(2);
        unit_price_cents = stmt_chk.get_int64(3);
    }

    // Regla de agrupación estricta: fusionar líneas ÚNICAMENTE cuando coincidan producto,
    // notas de preparación Y precio unitario aplicado. Si los precios difieren, no se fusionan.
    std::string other_line_id;
    std::int64_t other_qty = 0;
    {
        auto prep_other = db_.prepare(
            "SELECT id, quantity FROM cart_items "
            "WHERE cart_id = ? AND product_id = ? AND notes = ? AND unit_price_cents = ? AND id != ? LIMIT 1;"
        );
        if (!prep_other.is_success()) {
            return contracts::Result<contracts::CartSummaryDto>::fail(prep_other.error_code(), prep_other.error_message());
        }
        auto stmt_other = std::move(prep_other.value());
        CHECK_BIND_RES(stmt_other.bind_text(1, cart_id), contracts::CartSummaryDto);
        CHECK_BIND_RES(stmt_other.bind_text(2, product_id), contracts::CartSummaryDto);
        CHECK_BIND_RES(stmt_other.bind_text(3, notes), contracts::CartSummaryDto);
        CHECK_BIND_RES(stmt_other.bind_int64(4, unit_price_cents), contracts::CartSummaryDto);
        CHECK_BIND_RES(stmt_other.bind_text(5, line_id), contracts::CartSummaryDto);
        auto step_other = stmt_other.step();
        if (!step_other.is_success()) {
            return contracts::Result<contracts::CartSummaryDto>::fail(step_other.error_code(), step_other.error_message());
        }
        if (step_other.value()) {
            other_line_id = stmt_other.get_text(0);
            other_qty = stmt_other.get_int64(1);
        }
    }

    if (!other_line_id.empty()) {
        std::int64_t new_qty = 0;
        if (!safe_add(other_qty, current_qty, new_qty) || new_qty <= 0 || new_qty > 1000000) {
            return contracts::Result<contracts::CartSummaryDto>::fail(
                contracts::ErrorCode::InvalidInput,
                "Desbordamiento numérico al fusionar cantidades de la línea"
            );
        }

        std::int64_t line_subtotal = 0;
        if (!safe_multiply(new_qty, unit_price_cents, line_subtotal)) {
            return contracts::Result<contracts::CartSummaryDto>::fail(
                contracts::ErrorCode::InvalidInput,
                "Desbordamiento numérico al calcular el subtotal de la línea fusionada"
            );
        }

        // Ejecución transaccional atómica de la fusión (UPDATE + DELETE + updated_at)
        auto prep_upd = db_.prepare("UPDATE cart_items SET quantity = ? WHERE id = ? AND cart_id = ?;");
        if (!prep_upd.is_success()) {
            return contracts::Result<contracts::CartSummaryDto>::fail(prep_upd.error_code(), prep_upd.error_message());
        }
        auto stmt_upd = std::move(prep_upd.value());
        CHECK_BIND_RES(stmt_upd.bind_int64(1, new_qty), contracts::CartSummaryDto);
        CHECK_BIND_RES(stmt_upd.bind_text(2, other_line_id), contracts::CartSummaryDto);
        CHECK_BIND_RES(stmt_upd.bind_text(3, cart_id), contracts::CartSummaryDto);
        auto step_upd = stmt_upd.step();
        if (!step_upd.is_success()) {
            return contracts::Result<contracts::CartSummaryDto>::fail(step_upd.error_code(), step_upd.error_message());
        }

        auto prep_del = db_.prepare("DELETE FROM cart_items WHERE id = ? AND cart_id = ?;");
        if (!prep_del.is_success()) {
            return contracts::Result<contracts::CartSummaryDto>::fail(prep_del.error_code(), prep_del.error_message());
        }
        auto stmt_del = std::move(prep_del.value());
        CHECK_BIND_RES(stmt_del.bind_text(1, line_id), contracts::CartSummaryDto);
        CHECK_BIND_RES(stmt_del.bind_text(2, cart_id), contracts::CartSummaryDto);
        auto step_del = stmt_del.step();
        if (!step_del.is_success()) {
            return contracts::Result<contracts::CartSummaryDto>::fail(step_del.error_code(), step_del.error_message());
        }

        auto touch_res = touch_cart(cart_id);
        if (!touch_res.is_success()) {
            return contracts::Result<contracts::CartSummaryDto>::fail(touch_res.error_code(), touch_res.error_message());
        }
    } else {
        auto prep = db_.prepare("UPDATE cart_items SET notes = ? WHERE id = ? AND cart_id = ?;");
        if (!prep.is_success()) {
            return contracts::Result<contracts::CartSummaryDto>::fail(prep.error_code(), prep.error_message());
        }
        auto stmt = std::move(prep.value());
        CHECK_BIND_RES(stmt.bind_text(1, notes), contracts::CartSummaryDto);
        CHECK_BIND_RES(stmt.bind_text(2, line_id), contracts::CartSummaryDto);
        CHECK_BIND_RES(stmt.bind_text(3, cart_id), contracts::CartSummaryDto);
        auto step = stmt.step();
        if (!step.is_success()) {
            return contracts::Result<contracts::CartSummaryDto>::fail(step.error_code(), step.error_message());
        }

        auto touch_res = touch_cart(cart_id);
        if (!touch_res.is_success()) {
            return contracts::Result<contracts::CartSummaryDto>::fail(touch_res.error_code(), touch_res.error_message());
        }
    }

    // Validar integridad acumulada del carrito antes de confirmar transacción
    auto summary_res = get_cart();
    if (!summary_res.is_success()) {
        return summary_res;
    }

    auto commit_res = tx.commit();
    if (!commit_res.is_success()) {
        return contracts::Result<contracts::CartSummaryDto>::fail(commit_res.error_code(), commit_res.error_message());
    }

    return summary_res;
}

contracts::Result<contracts::CartSummaryDto> SqliteCartService::remove_item(const std::string& line_id) {
    auto perm_check = check_permission_or_fail("pos.sell");
    if (!perm_check.is_success()) {
        return contracts::Result<contracts::CartSummaryDto>::fail(perm_check.error_code(), perm_check.error_message());
    }

    auto cart_res = get_or_create_cart_id();
    if (!cart_res.is_success()) {
        return contracts::Result<contracts::CartSummaryDto>::fail(cart_res.error_code(), cart_res.error_message());
    }
    const std::string& cart_id = cart_res.value();

    TransactionScope tx(db_);
    if (!tx.is_active()) {
        return contracts::Result<contracts::CartSummaryDto>::fail(
            tx.begin_result().error_code(),
            tx.begin_result().error_message()
        );
    }

    // Comprobar que la línea pertenezca al carrito activo del usuario actual
    {
        auto prep_chk = db_.prepare("SELECT id FROM cart_items WHERE id = ? AND cart_id = ?;");
        if (!prep_chk.is_success()) {
            return contracts::Result<contracts::CartSummaryDto>::fail(prep_chk.error_code(), prep_chk.error_message());
        }
        auto stmt_chk = std::move(prep_chk.value());
        CHECK_BIND_RES(stmt_chk.bind_text(1, line_id), contracts::CartSummaryDto);
        CHECK_BIND_RES(stmt_chk.bind_text(2, cart_id), contracts::CartSummaryDto);
        auto step_chk = stmt_chk.step();
        if (!step_chk.is_success()) {
            return contracts::Result<contracts::CartSummaryDto>::fail(step_chk.error_code(), step_chk.error_message());
        }
        if (!step_chk.value()) {
            return contracts::Result<contracts::CartSummaryDto>::fail(
                contracts::ErrorCode::NotFound,
                "La línea no pertenece al carrito activo del usuario actual"
            );
        }
    }

    auto prep = db_.prepare("DELETE FROM cart_items WHERE id = ? AND cart_id = ?;");
    if (!prep.is_success()) {
        return contracts::Result<contracts::CartSummaryDto>::fail(prep.error_code(), prep.error_message());
    }
    auto stmt = std::move(prep.value());
    CHECK_BIND_RES(stmt.bind_text(1, line_id), contracts::CartSummaryDto);
    CHECK_BIND_RES(stmt.bind_text(2, cart_id), contracts::CartSummaryDto);
    auto step = stmt.step();
    if (!step.is_success()) {
        return contracts::Result<contracts::CartSummaryDto>::fail(step.error_code(), step.error_message());
    }

    auto touch_res = touch_cart(cart_id);
    if (!touch_res.is_success()) {
        return contracts::Result<contracts::CartSummaryDto>::fail(touch_res.error_code(), touch_res.error_message());
    }

    auto summary_res = get_cart();
    if (!summary_res.is_success()) {
        return summary_res;
    }

    auto commit_res = tx.commit();
    if (!commit_res.is_success()) {
        return contracts::Result<contracts::CartSummaryDto>::fail(commit_res.error_code(), commit_res.error_message());
    }

    return summary_res;
}

contracts::OperationResult SqliteCartService::clear_cart() {
    if (!account_service_ || !account_service_->is_authenticated()) {
        return contracts::OperationResult::fail(
            contracts::ErrorCode::Forbidden,
            "Se requiere inicio de sesión"
        );
    }
    if (!account_service_->has_permission("pos.cancel_order") && !account_service_->has_permission("pos.sell")) {
        return contracts::OperationResult::fail(
            contracts::ErrorCode::Forbidden,
            "Permiso insuficiente para vaciar o cancelar el carrito"
        );
    }

    auto cart_id_res = get_or_create_cart_id();
    if (!cart_id_res.is_success()) {
        return contracts::OperationResult::fail(cart_id_res.error_code(), cart_id_res.error_message());
    }
    const std::string& cart_id = cart_id_res.value();

    TransactionScope tx(db_);
    if (!tx.is_active()) {
        return tx.begin_result();
    }

    auto prep = db_.prepare("DELETE FROM cart_items WHERE cart_id = ?;");
    if (!prep.is_success()) {
        return contracts::OperationResult::fail(prep.error_code(), prep.error_message());
    }
    auto stmt = std::move(prep.value());
    CHECK_BIND_OP(stmt.bind_text(1, cart_id));
    auto step = stmt.step();
    if (!step.is_success()) {
        return contracts::OperationResult::fail(step.error_code(), step.error_message());
    }

    auto touch_res = touch_cart(cart_id);
    if (!touch_res.is_success()) {
        return touch_res;
    }

    // B21: cancelar el pedido quita el descuento manual (queda en la bitácora).
    std::string discount_authorizer;
    bool had_discount = false;
    {
        auto prep_d = db_.prepare("SELECT manual_kind, manual_authorized_name FROM carts WHERE id = ?;");
        if (!prep_d.is_success()) return contracts::OperationResult::fail(prep_d.error_code(), prep_d.error_message());
        auto stmt_d = std::move(prep_d.value());
        CHECK_BIND_OP(stmt_d.bind_text(1, cart_id));
        auto step_d = stmt_d.step();
        if (step_d.is_success() && step_d.value() && !stmt_d.get_text(0).empty()) {
            had_discount = true;
            discount_authorizer = stmt_d.get_text(1);
        }
    }
    auto reset = reset_manual_discount(cart_id, "");
    if (!reset.is_success()) {
        return reset;
    }

    auto commit_res = tx.commit();
    if (!commit_res.is_success()) {
        return commit_res;
    }
    if (had_discount) audit_removed_discount("pedido cancelado", discount_authorizer);

    return contracts::OperationResult::ok();
}

// ---------------------------------------------------------------------------------------------------------------
// B21: descuento manual de la cuenta.
// ---------------------------------------------------------------------------------------------------------------
namespace {

const char* const kRemovedByChange = "El descuento autorizado se quitó porque cambió el pedido. Vuelve a aplicarlo.";

std::size_t utf8_code_points(const std::string& text) {
    std::size_t n = 0;
    for (unsigned char c : text) {
        if ((c & 0xC0) != 0x80) ++n;
    }
    return n;
}

std::string trim_spaces(const std::string& text) {
    const std::size_t b = text.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    const std::size_t e = text.find_last_not_of(" \t\r\n");
    return text.substr(b, e - b + 1);
}

} // namespace

contracts::OperationResult SqliteCartService::reset_manual_discount(const std::string& cart_id, const std::string& notice) {
    auto prep = db_.prepare("UPDATE carts SET manual_kind = '', manual_value = 0, manual_reason = '', manual_applied_by = '', "
                            "manual_authorized_by = '', manual_authorized_name = '', manual_base_net_cents = 0, manual_notice = ? "
                            "WHERE id = ?;");
    if (!prep.is_success()) return contracts::OperationResult::fail(prep.error_code(), prep.error_message());
    auto st = std::move(prep.value());
    st.bind_text(1, notice);
    st.bind_text(2, cart_id);
    auto step = st.step();
    if (!step.is_success()) return contracts::OperationResult::fail(step.error_code(), step.error_message());
    return contracts::OperationResult::ok();
}

void SqliteCartService::audit_removed_discount(const std::string& why, const std::string& authorized_name) {
    if (account_service_) {
        account_service_->record_audit_event("SALE_MANUAL_DISCOUNT_REMOVED",
            "Descuento manual quitado antes de cobrar (" + why + "); lo había autorizado: " + authorized_name);
    }
}

contracts::OperationResult SqliteCartService::added_tax_of(const contracts::CartSummaryDto& summary, std::int64_t manual_cents,
                                                           std::int64_t& tax_total) {
    tax_total = 0;
    std::vector<std::int64_t> line_nets;
    line_nets.reserve(summary.items.size());
    for (const auto& it : summary.items) line_nets.push_back(it.subtotal.cents() - it.line_discount.cents());
    const auto shares = domain::distribute_discount(line_nets, manual_cents);
    for (std::size_t i = 0; i < summary.items.size(); ++i) {
        TaxSnapshot snap;
        const std::string error = snapshot_product_tax(db_, summary.items[i].product_id, line_nets[i] - shares[i], snap,
                                                       contracts::PriceTaxMode::Added);
        if (!error.empty()) return contracts::OperationResult::fail(contracts::ErrorCode::StorageFailure, error);
        if (!safe_add(tax_total, snap.added, tax_total)) {
            return contracts::OperationResult::fail(contracts::ErrorCode::InvalidInput, "Desbordamiento numérico al calcular el impuesto");
        }
    }
    return contracts::OperationResult::ok();
}

contracts::OperationResult SqliteCartService::apply_manual_discount(const std::string& cart_id, contracts::CartSummaryDto& summary) {
    std::string kind, reason, applied_by, authorized_by, authorized_name, notice;
    std::int64_t value = 0, base_net = 0;
    {
        auto prep = db_.prepare("SELECT manual_kind, manual_value, manual_reason, manual_applied_by, manual_authorized_by, "
                                "manual_authorized_name, manual_base_net_cents, manual_notice FROM carts WHERE id = ?;");
        if (!prep.is_success()) return contracts::OperationResult::fail(prep.error_code(), prep.error_message());
        auto st = std::move(prep.value());
        st.bind_text(1, cart_id);
        auto step = st.step();
        if (!step.is_success()) return contracts::OperationResult::fail(step.error_code(), step.error_message());
        if (!step.value()) return contracts::OperationResult::ok();
        kind = st.get_text(0);
        value = st.get_int64(1);
        reason = st.get_text(2);
        applied_by = st.get_text(3);
        authorized_by = st.get_text(4);
        authorized_name = st.get_text(5);
        base_net = st.get_int64(6);
        notice = st.get_text(7);
    }
    const std::int64_t net = summary.total.cents();   // neto con promociones

    if (summary.items.empty()) {
        if (!kind.empty() || !notice.empty()) {
            auto reset = reset_manual_discount(cart_id, "");
            if (!reset.is_success()) return reset;
            if (!kind.empty()) audit_removed_discount("el pedido quedó vacío", authorized_name);
        }
        return contracts::OperationResult::ok();
    }
    if (kind.empty()) {
        summary.manual_discount_notice = notice;
        return contracts::OperationResult::ok();
    }
    // Autorizado por otra cuenta: si el neto sube (se agregó algo, subió una cantidad o venció una promoción), se quita.
    if (applied_by != authorized_by && net > base_net) {
        auto reset = reset_manual_discount(cart_id, kRemovedByChange);
        if (!reset.is_success()) return reset;
        audit_removed_discount("cambió el pedido", authorized_name);
        summary.manual_discount_notice = kRemovedByChange;
        return contracts::OperationResult::ok();
    }
    if (net != base_net) {
        auto prep = db_.prepare("UPDATE carts SET manual_base_net_cents = ? WHERE id = ?;");
        if (!prep.is_success()) return contracts::OperationResult::fail(prep.error_code(), prep.error_message());
        auto st = std::move(prep.value());
        st.bind_int64(1, net);
        st.bind_text(2, cart_id);
        auto step = st.step();
        if (!step.is_success()) return contracts::OperationResult::fail(step.error_code(), step.error_message());
    }
    summary.has_manual_discount = true;
    summary.manual_discount_kind = kind == "PERCENT" ? contracts::ManualDiscountKind::Percent : contracts::ManualDiscountKind::Amount;
    summary.manual_discount_value = value;
    summary.manual_discount_reason = reason;
    summary.manual_discount_authorized_by = authorized_name;
    const std::int64_t amount = kind == "PERCENT" ? domain::manual_percent_amount(net, value) : value;
    if (amount > net) {
        summary.manual_discount_notice = "El descuento autorizado (" + contracts::Money::from_cents(amount).to_string() +
            ") es mayor que el total (" + contracts::Money::from_cents(net).to_string() + "). Quítalo o aplica otro.";
        return contracts::OperationResult::ok();
    }
    summary.manual_discount = contracts::Money::from_cents(amount);
    summary.total = contracts::Money::from_cents(net - amount);
    return contracts::OperationResult::ok();
}

contracts::Result<contracts::ManualDiscountPreviewDto> SqliteCartService::preview_manual_discount(
    contracts::ManualDiscountKind kind, std::int64_t value) {
    using R = contracts::Result<contracts::ManualDiscountPreviewDto>;
    auto cart = get_cart();
    if (!cart.is_success()) return R::fail(cart.error_code(), cart.error_message());
    if (cart.value().items.empty()) {
        return R::fail(contracts::ErrorCode::InvalidState, "Agregue productos antes de aplicar un descuento");
    }
    const std::int64_t net = cart.value().subtotal.cents() - cart.value().discount.cents();
    if (net <= 0) return R::fail(contracts::ErrorCode::InvalidState, "El total ya es $0.00");
    contracts::ManualDiscountPreviewDto dto;
    dto.net_before = contracts::Money::from_cents(net);
    std::int64_t amount = 0;
    if (kind == contracts::ManualDiscountKind::Percent) {
        if (value < domain::kManualPercentMin || value > domain::kManualPercentMax) {
            return R::fail(contracts::ErrorCode::InvalidInput, "El porcentaje debe estar entre 0.01 % y 100 %");
        }
        amount = domain::manual_percent_amount(net, value);
    } else {
        if (value <= 0) return R::fail(contracts::ErrorCode::InvalidInput, "El monto del descuento debe ser mayor que $0.00");
        if (value > net) {
            return R::fail(contracts::ErrorCode::InvalidInput,
                           "El descuento no puede ser mayor que el total (" + dto.net_before.to_string() + ")");
        }
        amount = value;
    }
    dto.amount = contracts::Money::from_cents(amount);
    dto.net_after = contracts::Money::from_cents(net - amount);
    dto.total_after = dto.net_after;
    if (cart.value().price_mode == contracts::PriceTaxMode::Added) {   // B25: el total final lleva el impuesto
        std::int64_t tax = 0;
        auto taxed = added_tax_of(cart.value(), amount, tax);
        if (!taxed.is_success()) return R::fail(taxed.error_code(), taxed.error_message());
        dto.added_tax_after = contracts::Money::from_cents(tax);
        dto.total_after = contracts::Money::from_cents(net - amount + tax);
    }
    return R::ok(dto);
}

contracts::Result<contracts::CartSummaryDto> SqliteCartService::set_manual_discount(const contracts::ManualDiscountRequestDto& request) {
    using R = contracts::Result<contracts::CartSummaryDto>;
    auto perm = check_permission_or_fail("pos.sell");
    if (!perm.is_success()) return R::fail(perm.error_code(), perm.error_message());

    // Primero las reglas de la solicitud (así un dato mal escrito no gasta intentos de autorización).
    const std::string reason = trim_spaces(request.reason);
    const std::size_t length = utf8_code_points(reason);
    if (length < 3 || length > 200) {
        return R::fail(contracts::ErrorCode::InvalidInput, "Escriba el motivo del descuento (de 3 a 200 caracteres)");
    }
    for (unsigned char c : reason) {
        if (c < 0x20 || c == 0x7F) return R::fail(contracts::ErrorCode::InvalidInput, "El motivo tiene caracteres no válidos");
    }
    auto preview = preview_manual_discount(request.kind, request.value);
    if (!preview.is_success()) return R::fail(preview.error_code(), preview.error_message());

    auto user = account_service_->current_user();
    if (!user.is_success()) return R::fail(contracts::ErrorCode::Forbidden, "Se requiere inicio de sesión");
    std::string authorized_by = user.value().id;
    std::string authorized_name = user.value().display_name.empty() ? user.value().username : user.value().display_name;
    if (!account_service_->has_permission("pos.manual_discount")) {
        if (!authorizer_ || request.authorizer_username.empty() || request.authorizer_password.empty()) {
            return R::fail(contracts::ErrorCode::Forbidden,
                           "Se necesita la autorización de una cuenta con permiso para hacer descuentos");
        }
        auto authorized = authorizer_->authorize_discount(request.authorizer_username, request.authorizer_password);
        if (!authorized.is_success()) return R::fail(authorized.error_code(), authorized.error_message());
        authorized_by = authorized.value().user_id;
        authorized_name = authorized.value().display_name;
    }

    auto cart_id = get_or_create_cart_id();
    if (!cart_id.is_success()) return R::fail(cart_id.error_code(), cart_id.error_message());
    auto prep = db_.prepare("UPDATE carts SET manual_kind = ?, manual_value = ?, manual_reason = ?, manual_applied_by = ?, "
                            "manual_authorized_by = ?, manual_authorized_name = ?, manual_base_net_cents = ?, manual_notice = '' "
                            "WHERE id = ?;");
    if (!prep.is_success()) return R::fail(prep.error_code(), prep.error_message());
    auto st = std::move(prep.value());
    st.bind_text(1, request.kind == contracts::ManualDiscountKind::Percent ? "PERCENT" : "AMOUNT");
    st.bind_int64(2, request.value);
    st.bind_text(3, reason);
    st.bind_text(4, user.value().id);
    st.bind_text(5, authorized_by);
    st.bind_text(6, authorized_name);
    st.bind_int64(7, preview.value().net_before.cents());
    st.bind_text(8, cart_id.value());
    auto step = st.step();
    if (!step.is_success()) return R::fail(step.error_code(), step.error_message());
    return get_cart();
}

contracts::Result<contracts::CartSummaryDto> SqliteCartService::clear_manual_discount() {
    using R = contracts::Result<contracts::CartSummaryDto>;
    auto perm = check_permission_or_fail("pos.sell");
    if (!perm.is_success()) return R::fail(perm.error_code(), perm.error_message());
    auto before = get_cart();
    if (!before.is_success()) return before;
    auto cart_id = get_or_create_cart_id();
    if (!cart_id.is_success()) return R::fail(cart_id.error_code(), cart_id.error_message());
    auto reset = reset_manual_discount(cart_id.value(), "");
    if (!reset.is_success()) return R::fail(reset.error_code(), reset.error_message());
    if (before.value().has_manual_discount) {
        audit_removed_discount("a mano", before.value().manual_discount_authorized_by);
    }
    return get_cart();
}

} // namespace app::services
