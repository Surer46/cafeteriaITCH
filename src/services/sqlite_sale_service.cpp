#include "app/services/sqlite_sale_service.hpp"
#include "app/services/sqlite_payment_settings_service.hpp"
#include "app/domain/card_surcharge.hpp"
#include "app/domain/manual_discount.hpp"
#include "app/services/identifiers.hpp"
#include "app/services/stock_ledger.hpp"
#include "app/services/operating_context.hpp"
#include "app/domain/clock.hpp"
#include "app/services/promotion_engine.hpp"
#include "app/services/sale_taxes.hpp"
#include <chrono>
#include <iomanip>
#include <sstream>
#include <atomic>
#include <limits>
#include <cstdio>
#include <unordered_map>
#include <algorithm>
#include <vector>

namespace app::services {

namespace {

contracts::PaymentMethod parse_payment_method(const std::string& str) {
    if (str == "TARJETA") return contracts::PaymentMethod::Tarjeta;
    if (str == "TRANSFERENCIA") return contracts::PaymentMethod::Transferencia;
    return contracts::PaymentMethod::Efectivo;
}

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

} // namespace

SqliteSaleService::SqliteSaleService(
    storage::SqliteDatabase& db,
    std::shared_ptr<contracts::IAccountService> account_service,
    std::shared_ptr<contracts::ICartService> cart_service,
    std::shared_ptr<contracts::IShiftService> shift_service,
    LocalClock clock
) : db_(db),
    account_service_(std::move(account_service)),
    cart_service_(std::move(cart_service)),
    shift_service_(std::move(shift_service)),
    clock_(std::move(clock)) {}

contracts::OperationResult SqliteSaleService::check_permission_or_fail(std::string_view perm) const {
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

// Normaliza un texto a un código de caja: solo A-Z0-9 en mayúsculas, máximo 4 caracteres.
static std::string sanitize_register_code(const std::string& raw) {
    std::string out;
    for (unsigned char ch : raw) {
        if (ch >= 'a' && ch <= 'z') ch = static_cast<unsigned char>(ch - 'a' + 'A');
        if ((ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')) {
            out.push_back(static_cast<char>(ch));
            if (out.size() == 4) break;
        }
    }
    return out;
}

std::string SqliteSaleService::folio_register_code(const std::string& register_id) {
    std::string code;
    auto prep = db_.prepare("SELECT code FROM cash_registers WHERE id = ?;");
    if (prep.is_success()) {
        auto stmt = std::move(prep.value());
        stmt.bind_text(1, register_id);
        auto step = stmt.step();
        if (step.is_success() && step.value()) {
            code = sanitize_register_code(stmt.get_text(0));
        }
    }
    // Respaldo para cajas sin código: se deriva del id con el mismo alfabeto y límite de 4.
    if (code.empty()) code = sanitize_register_code(register_id);
    if (code.empty()) code = "X";
    return code;
}

// Debe llamarse dentro de la transacción de la venta (BEGIN IMMEDIATE ya tomado), de modo
// que el número siguiente no pueda repetirse. Formato: V-<código>-<5 dígitos>, p. ej. V-C1-00001.
contracts::Result<std::string> SqliteSaleService::generate_next_folio(const std::string& register_id) {
    const std::string prefix = "V-" + folio_register_code(register_id) + "-";

    auto prep = db_.prepare(
        "SELECT COALESCE(MAX(CAST(substr(folio, ?) AS INTEGER)), 0) FROM sales WHERE folio >= ? AND folio < ?;"
    );
    if (!prep.is_success()) {
        return contracts::Result<std::string>::fail(prep.error_code(), prep.error_message());
    }
    auto stmt = std::move(prep.value());
    stmt.bind_int64(1, static_cast<std::int64_t>(prefix.size()) + 1);
    // Rango por el índice único de folio: todo folio que empieza con el prefijo
    // (el prefijo termina en '-', 0x2D; el límite superior cambia ese último byte por '.', 0x2E).
    std::string prefix_end = prefix;
    prefix_end.back() = '.';
    stmt.bind_text(2, prefix);
    stmt.bind_text(3, prefix_end);
    auto step = stmt.step();
    if (!step.is_success() || !step.value()) {
        return contracts::Result<std::string>::fail(
            contracts::ErrorCode::InvalidState, "No se pudo calcular el siguiente folio");
    }
    const std::int64_t last = stmt.get_int64(0);
    if (last >= std::numeric_limits<std::int64_t>::max() - 1) {
        return contracts::Result<std::string>::fail(
            contracts::ErrorCode::InvalidState, "Secuencia de folios agotada para la caja");
    }
    char num[24];
    std::snprintf(num, sizeof(num), "%05lld", static_cast<long long>(last + 1));
    return contracts::Result<std::string>::ok(prefix + num);
}

contracts::Result<contracts::SaleConfirmationDto> SqliteSaleService::find_sale_by_idempotency_key(const std::string& key) {
    if (key.empty()) {
        return contracts::Result<contracts::SaleConfirmationDto>::fail(
            contracts::ErrorCode::NotFound,
            "Clave vacía"
        );
    }

    const char* sql =
        "SELECT s.id, s.folio, s.total_cents, s.created_at, "
        "p.payment_method, p.cash_received_cents, p.change_cents, s.card_surcharge_cents "
        "FROM sales s "
        "LEFT JOIN payment_records p ON s.id = p.sale_id "
        "WHERE s.idempotency_key = ? LIMIT 1;";

    auto prep = db_.prepare(sql);
    if (!prep.is_success()) {
        return contracts::Result<contracts::SaleConfirmationDto>::fail(prep.error_code(), prep.error_message());
    }

    auto stmt = std::move(prep.value());
    stmt.bind_text(1, key);
    auto step = stmt.step();
    if (!step.is_success() || !step.value()) {
        return contracts::Result<contracts::SaleConfirmationDto>::fail(
            contracts::ErrorCode::NotFound,
            "Venta no encontrada para la clave de idempotencia especificada"
        );
    }

    contracts::SaleConfirmationDto dto;
    dto.sale_id = stmt.get_text(0);
    dto.folio = stmt.get_text(1);
    dto.products_total = contracts::Money(stmt.get_int64(2));
    dto.card_surcharge = contracts::Money(stmt.get_int64(7));
    dto.total = dto.products_total + dto.card_surcharge;   // B18: lo cobrado
    dto.created_at = stmt.get_text(3);
    dto.payment_method = parse_payment_method(stmt.is_null(4) ? "EFECTIVO" : stmt.get_text(4));
    dto.cash_received = stmt.is_null(5) ? dto.total : contracts::Money(stmt.get_int64(5));
    dto.change = stmt.is_null(6) ? contracts::Money::zero() : contracts::Money(stmt.get_int64(6));

    return contracts::Result<contracts::SaleConfirmationDto>::ok(dto);
}

contracts::Result<contracts::SaleConfirmationDto> SqliteSaleService::confirm_sale(
    contracts::PaymentMethod payment_method,
    contracts::Money cash_received,
    const std::string& idempotency_key
) {
    // 1. Exigir sesión y permiso en la capa de servicios
    auto perm_check = check_permission_or_fail("pos.sell");
    if (!perm_check.is_success()) {
        return contracts::Result<contracts::SaleConfirmationDto>::fail(
            perm_check.error_code(),
            perm_check.error_message()
        );
    }

    auto cur_user = account_service_->current_user();
    if (!cur_user.is_success()) {
        return contracts::Result<contracts::SaleConfirmationDto>::fail(
            contracts::ErrorCode::Forbidden,
            "Usuario no autenticado o sesión inválida"
        );
    }
    const std::string user_id = cur_user.value().id;
    const std::string cashier_name = cur_user.value().display_name;

    // 2. Control de idempotencia previo: Si ya existe una venta confirmada para esta clave,
    // se revalida que pertenezca al usuario y contexto de caja autorizados y se recupera de inmediato
    // (INCLUSO si el turno ya fue cerrado posteriormente).
    if (!idempotency_key.empty()) {
        const char* sql_chk =
            "SELECT s.id, s.folio, s.total_cents, s.created_at, "
            "p.payment_method, p.cash_received_cents, p.change_cents, "
            "s.user_id, sh.register_id, s.card_surcharge_cents "
            "FROM sales s "
            "JOIN shifts sh ON s.shift_id = sh.id "
            "LEFT JOIN payment_records p ON s.id = p.sale_id "
            "WHERE s.idempotency_key = ? LIMIT 1;";

        auto prep_chk = db_.prepare(sql_chk);
        if (prep_chk.is_success()) {
            auto stmt_chk = std::move(prep_chk.value());
            stmt_chk.bind_text(1, idempotency_key);
            auto step_chk = stmt_chk.step();
            if (step_chk.is_success() && step_chk.value()) {
                std::string owner_user_id = stmt_chk.get_text(7);
                std::string owner_register_id = stmt_chk.get_text(8);

                // Comprobar contexto de autorización:
                // Una cuenta o caja distinta NO puede apropiarse ni recuperar ventas con claves ajenas.
                // La caja se compara con la del contexto actual del usuario cuando se puede resolver
                // (el reintento puede llegar con el turno ya cerrado; entonces basta con el mismo usuario).
                auto retry_ctx = resolve_operating_context(db_, user_id, /*allow_no_shift=*/true);
                const bool register_mismatch = retry_ctx.is_success() && owner_register_id != retry_ctx.value().register_id;
                if (owner_user_id != user_id || register_mismatch) {
                    return contracts::Result<contracts::SaleConfirmationDto>::fail(
                        contracts::ErrorCode::Forbidden,
                        "La clave de idempotencia especificada pertenece a otro usuario o contexto de caja"
                    );
                }

                contracts::SaleConfirmationDto dto;
                dto.sale_id = stmt_chk.get_text(0);
                dto.folio = stmt_chk.get_text(1);
                dto.products_total = contracts::Money(stmt_chk.get_int64(2));
                dto.card_surcharge = contracts::Money(stmt_chk.get_int64(9));
                dto.total = dto.products_total + dto.card_surcharge;   // B18: lo cobrado
                dto.created_at = stmt_chk.get_text(3);
                dto.payment_method = parse_payment_method(stmt_chk.is_null(4) ? "EFECTIVO" : stmt_chk.get_text(4));
                dto.cash_received = stmt_chk.is_null(5) ? dto.total : contracts::Money(stmt_chk.get_int64(5));
                dto.change = stmt_chk.is_null(6) ? contracts::Money::zero() : contracts::Money(stmt_chk.get_int64(6));

                {
                    std::lock_guard<std::mutex> lock(last_confirmed_mutex_);
                    last_confirmed_folio_ = dto.folio;
                    last_confirmed_user_id_ = user_id;
                }

                return contracts::Result<contracts::SaleConfirmationDto>::ok(dto);
            }
        }
    }

    // 3. Bloqueo de confirmaciones simultáneas en curso con la misma clave
    if (!idempotency_key.empty()) {
        std::lock_guard<std::mutex> lock(in_flight_mutex_);
        if (in_flight_keys_.find(idempotency_key) != in_flight_keys_.end()) {
            return contracts::Result<contracts::SaleConfirmationDto>::fail(
                contracts::ErrorCode::Conflict,
                "Ya existe una confirmación de venta en curso con esta clave de idempotencia"
            );
        }
        in_flight_keys_.insert(idempotency_key);
    }

    struct KeyCleaner {
        std::mutex& mtx;
        std::unordered_set<std::string>& set;
        std::string key;
        ~KeyCleaner() {
            if (!key.empty()) {
                std::lock_guard<std::mutex> lock(mtx);
                set.erase(key);
            }
        }
    } cleaner{in_flight_mutex_, in_flight_keys_, idempotency_key};

    // 4. Iniciar transacción atómica estricta (BEGIN IMMEDIATE)
    auto tx_begin = db_.execute("BEGIN IMMEDIATE;");
    if (!tx_begin.is_success()) {
        return contracts::Result<contracts::SaleConfirmationDto>::fail(
            tx_begin.error_code(),
            "Error al iniciar transacción atómica de venta: " + tx_begin.error_message()
        );
    }

    // 5. Revalidar turno activo dentro de la transacción
    std::string shift_id;
    std::string shift_register_id;
    {
        auto ctx = resolve_operating_context(db_, user_id, /*allow_no_shift=*/false);
        if (!ctx.is_success()) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(ctx.error_code(), ctx.error_message());
        }
        shift_id = ctx.value().shift_id;
        shift_register_id = ctx.value().register_id;
    }

    // 6. Consultar carrito y líneas activas del usuario y caja actual
    std::string cart_id;
    {
        auto prep_c = db_.prepare("SELECT id FROM carts WHERE user_id = ? AND register_id = ? LIMIT 1;");
        if (!prep_c.is_success()) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(prep_c.error_code(), prep_c.error_message());
        }
        auto stmt_c = std::move(prep_c.value());
        stmt_c.bind_text(1, user_id);
        stmt_c.bind_text(2, shift_register_id);
        auto step_c = stmt_c.step();
        if (!step_c.is_success() || !step_c.value()) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(
                contracts::ErrorCode::InvalidState,
                "El carrito está vacío. Agregue productos antes de cobrar."
            );
        }
        cart_id = stmt_c.get_text(0);
    }

    struct ItemToConfirm {
        std::string line_id;
        std::string product_id;
        std::string product_name;
        std::int64_t quantity;
        std::int64_t unit_price_cents;
        std::int64_t subtotal_cents;
        std::string notes;
        bool is_combo{false};
        std::int64_t discount_cents{0};          // total de la línea (promoción + parte del manual)
        std::int64_t manual_cents{0};            // B21: parte del descuento manual incluida
        std::string promotion_id, promotion_name, promotion_kind, promotion_params;
        TaxSnapshot tax;                         // B22/B25: instantánea de impuesto de la línea
    };
    std::vector<ItemToConfirm> items;

    {
        auto prep_items = db_.prepare(
            "SELECT id, product_id, quantity, unit_price_cents, notes "
            "FROM cart_items WHERE cart_id = ? ORDER BY rowid ASC;"
        );
        if (!prep_items.is_success()) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(prep_items.error_code(), prep_items.error_message());
        }
        auto stmt_items = std::move(prep_items.value());
        stmt_items.bind_text(1, cart_id);
        while (true) {
            auto step = stmt_items.step();
            if (!step.is_success()) {
                db_.execute("ROLLBACK;");
                return contracts::Result<contracts::SaleConfirmationDto>::fail(step.error_code(), step.error_message());
            }
            if (!step.value()) break;

            ItemToConfirm it;
            it.line_id = stmt_items.get_text(0);
            it.product_id = stmt_items.get_text(1);
            it.quantity = stmt_items.get_int64(2);
            it.unit_price_cents = stmt_items.get_int64(3);
            it.notes = stmt_items.get_text(4);
            items.push_back(std::move(it));
        }
    }

    if (items.empty()) {
        db_.execute("ROLLBACK;");
        return contracts::Result<contracts::SaleConfirmationDto>::fail(
            contracts::ErrorCode::InvalidState,
            "El carrito está vacío. Agregue productos antes de cobrar."
        );
    }

    // 7. Revalidar productos, precios vigentes y desbordamientos aritméticos dentro de la transacción
    std::int64_t calculated_total_cents = 0;
    for (auto& it : items) {
        if (it.quantity <= 0) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(
                contracts::ErrorCode::InvalidInput,
                "La cantidad de productos debe ser positiva"
            );
        }

        auto prep_p = db_.prepare("SELECT name, price_cents, is_active, is_combo FROM products WHERE id = ?;");
        if (!prep_p.is_success()) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(prep_p.error_code(), prep_p.error_message());
        }
        auto stmt_p = std::move(prep_p.value());
        stmt_p.bind_text(1, it.product_id);
        auto step_p = stmt_p.step();
        if (!step_p.is_success() || !step_p.value()) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(
                contracts::ErrorCode::NotFound,
                "Producto no encontrado en catálogo: " + it.product_id
            );
        }

        it.product_name = stmt_p.get_text(0);
        std::int64_t catalog_price = stmt_p.get_int64(1);
        std::int64_t is_active = stmt_p.get_int64(2);
        it.is_combo = stmt_p.get_int64(3) != 0;
        stmt_p.reset();

        if (is_active != 1) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(
                contracts::ErrorCode::Conflict,
                "El producto '" + it.product_name + "' ha sido dado de baja en el catálogo."
            );
        }

        if (catalog_price != it.unit_price_cents) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(
                contracts::ErrorCode::Conflict,
                "El precio del producto '" + it.product_name + "' ha cambiado en el catálogo. Actualice su carrito."
            );
        }

        std::int64_t subtotal = 0;
        if (!safe_multiply(it.quantity, it.unit_price_cents, subtotal)) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(
                contracts::ErrorCode::InvalidInput,
                "Desbordamiento numérico al calcular subtotal de '" + it.product_name + "'"
            );
        }
        it.subtotal_cents = subtotal;

        if (!safe_add(calculated_total_cents, subtotal, calculated_total_cents)) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(
                contracts::ErrorCode::InvalidInput,
                "Desbordamiento numérico al calcular el total de la venta"
            );
        }
    }

    // 7b. Promociones (B14): el descuento se calcula AQUÍ, con la hora local de este momento y dentro de la transacción;
    // el carrito solo mostró una vista previa. Si el total neto no es el que el carrito mostró por última vez (una
    // promoción venció, empezó o se editó), no se guarda nada: el cajero ve el total nuevo y vuelve a cobrar.
    std::int64_t discount_total_cents = 0;
    {
        std::vector<PromoLineIn> promo_in;
        promo_in.reserve(items.size());
        for (const auto& it : items) promo_in.push_back(PromoLineIn{it.product_id, it.quantity, it.unit_price_cents});
        std::vector<PromoLineOut> promo_out;
        std::string promo_error;
        if (!compute_line_discounts(db_, clock_ ? clock_() : system_local_now(), promo_in, promo_out, promo_error)) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(contracts::ErrorCode::InvalidInput, promo_error);
        }
        for (std::size_t i = 0; i < items.size(); ++i) {
            items[i].discount_cents = promo_out[i].discount_cents;
            items[i].promotion_id = promo_out[i].promotion_id;
            items[i].promotion_name = promo_out[i].promotion_name;
            items[i].promotion_kind = promo_out[i].kind;
            items[i].promotion_params = promo_out[i].params;
            if (!safe_add(discount_total_cents, promo_out[i].discount_cents, discount_total_cents)) {
                db_.execute("ROLLBACK;");
                return contracts::Result<contracts::SaleConfirmationDto>::fail(
                    contracts::ErrorCode::InvalidInput, "Desbordamiento numérico al calcular el descuento total de la venta");
            }
        }
    }
    const std::int64_t gross_total_cents = calculated_total_cents;
    const std::int64_t promo_discount_cents = discount_total_cents;

    // 7c. B21: descuento manual del carrito, después de promociones y sobre el neto de productos.
    struct ManualDiscount {
        std::int64_t cents{0};
        std::int64_t value{0};
        std::string kind, reason, applied_by, authorized_by, authorized_name;
    } manual;
    {
        std::int64_t base_net = 0;
        auto prep_m = db_.prepare("SELECT manual_kind, manual_value, manual_reason, manual_applied_by, manual_authorized_by, "
                                  "manual_authorized_name, manual_base_net_cents FROM carts WHERE id = ?;");
        if (!prep_m.is_success()) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(prep_m.error_code(), prep_m.error_message());
        }
        {
            auto stmt_m = std::move(prep_m.value());
            stmt_m.bind_text(1, cart_id);
            auto step_m = stmt_m.step();
            if (!step_m.is_success()) {
                db_.execute("ROLLBACK;");
                return contracts::Result<contracts::SaleConfirmationDto>::fail(step_m.error_code(), step_m.error_message());
            }
            if (step_m.value()) {
                manual.kind = stmt_m.get_text(0);
                manual.value = stmt_m.get_int64(1);
                manual.reason = stmt_m.get_text(2);
                manual.applied_by = stmt_m.get_text(3);
                manual.authorized_by = stmt_m.get_text(4);
                manual.authorized_name = stmt_m.get_text(5);
                base_net = stmt_m.get_int64(6);
            }
        }
        if (!manual.kind.empty()) {
            const std::int64_t promo_net = gross_total_cents - promo_discount_cents;
            if (manual.applied_by != manual.authorized_by && promo_net > base_net) {
                // El pedido cambió después de que otra cuenta lo autorizó: se quita (fuera de esta transacción) y no se cobra.
                db_.execute("ROLLBACK;");
                const std::string notice = "El descuento autorizado se quitó porque cambió el pedido. Vuelve a aplicarlo.";
                auto reset = db_.prepare("UPDATE carts SET manual_kind = '', manual_value = 0, manual_reason = '', manual_applied_by = '', "
                                         "manual_authorized_by = '', manual_authorized_name = '', manual_base_net_cents = 0, manual_notice = ? "
                                         "WHERE id = ?;");
                if (reset.is_success()) {
                    auto stmt_r = std::move(reset.value());
                    stmt_r.bind_text(1, notice);
                    stmt_r.bind_text(2, cart_id);
                    stmt_r.step();
                    account_service_->record_audit_event("SALE_MANUAL_DISCOUNT_REMOVED",
                        "Descuento manual quitado antes de cobrar (cambió el pedido); lo había autorizado: " + manual.authorized_name);
                }
                return contracts::Result<contracts::SaleConfirmationDto>::fail(contracts::ErrorCode::InvalidState, notice);
            }
            // Quien autorizó debe seguir activo y con permiso en el momento de cobrar.
            bool still_allowed = false;
            auto prep_a = db_.prepare("SELECT 1 FROM users u JOIN role_permissions rp ON rp.role_id = u.role_id "
                                      "WHERE u.id = ? AND u.is_active = 1 AND rp.permission_id = 'pos.manual_discount';");
            if (prep_a.is_success()) {
                auto stmt_a = std::move(prep_a.value());
                stmt_a.bind_text(1, manual.authorized_by);
                auto step_a = stmt_a.step();
                still_allowed = step_a.is_success() && step_a.value();
            }
            if (!still_allowed) {
                db_.execute("ROLLBACK;");
                return contracts::Result<contracts::SaleConfirmationDto>::fail(contracts::ErrorCode::InvalidState,
                    "Quien autorizó el descuento ya no puede hacerlo. Quítalo y vuelve a aplicarlo.");
            }
            manual.cents = manual.kind == "PERCENT" ? domain::manual_percent_amount(promo_net, manual.value) : manual.value;
            if (manual.cents > promo_net) {
                db_.execute("ROLLBACK;");
                return contracts::Result<contracts::SaleConfirmationDto>::fail(contracts::ErrorCode::InvalidState,
                    "El descuento autorizado (" + contracts::Money::from_cents(manual.cents).to_string() + ") es mayor que el total (" +
                    contracts::Money::from_cents(promo_net).to_string() + "). Quítalo o aplica otro.");
            }
            std::vector<std::int64_t> line_nets;
            line_nets.reserve(items.size());
            for (const auto& it : items) line_nets.push_back(it.subtotal_cents - it.discount_cents);
            const auto shares = domain::distribute_discount(line_nets, manual.cents);
            for (std::size_t i = 0; i < items.size(); ++i) {
                items[i].manual_cents = shares[i];
                items[i].discount_cents += shares[i];
            }
            discount_total_cents += manual.cents;
        }
    }
    calculated_total_cents = gross_total_cents - discount_total_cents;

    // 7d. B25: modo de precios e impuesto de cada línea sobre su neto (promociones y descuento manual ya repartidos).
    // Con el impuesto incluido (por omisión) es la misma instantánea de siempre; con precios sin impuesto el impuesto se
    // suma al total, que es lo que se compara con el último que mostró el carrito.
    const contracts::PriceTaxMode price_mode = read_price_tax_mode(db_);
    std::int64_t tax_added_total = 0;
    for (auto& it : items) {
        const std::string tax_error = snapshot_product_tax(db_, it.product_id, it.subtotal_cents - it.discount_cents, it.tax, price_mode);
        if (!tax_error.empty()) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(contracts::ErrorCode::StorageFailure, tax_error);
        }
        if (!safe_add(tax_added_total, it.tax.added, tax_added_total)) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(
                contracts::ErrorCode::InvalidInput, "Desbordamiento numérico al calcular el impuesto de la venta");
        }
    }
    if (!safe_add(calculated_total_cents, tax_added_total, calculated_total_cents)) {
        db_.execute("ROLLBACK;");
        return contracts::Result<contracts::SaleConfirmationDto>::fail(
            contracts::ErrorCode::InvalidInput, "Desbordamiento numérico al sumar el impuesto al total de la venta");
    }
    {
        auto prep_prev = db_.prepare("SELECT last_preview_total_cents FROM carts WHERE id = ?;");
        if (prep_prev.is_success()) {
            auto stmt_prev = std::move(prep_prev.value());
            stmt_prev.bind_text(1, cart_id);
            auto step_prev = stmt_prev.step();
            if (step_prev.is_success() && step_prev.value() && !stmt_prev.is_null(0) &&
                stmt_prev.get_int64(0) != calculated_total_cents) {
                db_.execute("ROLLBACK;");
                return contracts::Result<contracts::SaleConfirmationDto>::fail(
                    contracts::ErrorCode::Conflict,
                    "Las promociones cambiaron desde que se armó la cuenta. Revise el total antes de cobrar."
                );
            }
        }
    }

    contracts::Money total = contracts::Money::from_cents(calculated_total_cents);
    contracts::Money change = contracts::Money::zero();

    // 8. Revalidar recetas y existencias de insumos agregadas para todo el pedido
    std::unordered_map<std::string, std::int64_t> ingredient_needed;
    std::unordered_map<std::string, std::string> ingredient_names;

    // Suma al consumo total lo que gasta la receta vigente de un producto (preparado, o directo con existencia
    // enlazada), multiplicado por `multiplier` piezas. Un producto sin receta no descuenta nada, como siempre.
    auto add_recipe_consumption = [&](const std::string& product_id, std::int64_t multiplier,
                                      contracts::ErrorCode& err_code, std::string& err_msg) -> bool {
        const char* sql_rec =
            "SELECT ri.ingredient_id, ri.quantity_base_units, i.name "
            "FROM recipes r "
            "JOIN recipe_items ri ON r.id = ri.recipe_id "
            "JOIN ingredients i ON ri.ingredient_id = i.id "
            "WHERE r.id = ("
            "    SELECT id FROM recipes WHERE product_id = ? ORDER BY version DESC LIMIT 1"
            ");";
        auto prep_rec = db_.prepare(sql_rec);
        if (!prep_rec.is_success()) { err_code = prep_rec.error_code(); err_msg = prep_rec.error_message(); return false; }
        auto stmt_rec = std::move(prep_rec.value());
        stmt_rec.bind_text(1, product_id);
        while (true) {
            auto step_rec = stmt_rec.step();
            if (!step_rec.is_success()) { err_code = step_rec.error_code(); err_msg = step_rec.error_message(); return false; }
            if (!step_rec.value()) break;

            std::string ing_id = stmt_rec.get_text(0);
            std::int64_t qty_per_portion = stmt_rec.get_int64(1);
            std::string ing_name = stmt_rec.get_text(2);

            std::int64_t consumed = 0;
            if (!safe_multiply(qty_per_portion, multiplier, consumed)) {
                err_code = contracts::ErrorCode::InvalidInput;
                err_msg = "Desbordamiento numérico en consumo de ingrediente: " + ing_name;
                return false;
            }
            std::int64_t cur_needed = ingredient_needed[ing_id];
            if (!safe_add(cur_needed, consumed, ingredient_needed[ing_id])) {
                err_code = contracts::ErrorCode::InvalidInput;
                err_msg = "Desbordamiento numérico en consumo total de ingrediente: " + ing_name;
                return false;
            }
            ingredient_names[ing_id] = ing_name;
        }
        return true;
    };

    for (const auto& it : items) {
        contracts::ErrorCode err_code = contracts::ErrorCode::InvalidInput;
        std::string err_msg;
        bool ok = true;
        if (it.is_combo) {
            // Un combo descuenta lo de cada parte (receta vigente de cada producto) por su cantidad.
            struct Part { std::string product_id, name; std::int64_t qty; bool active; };
            std::vector<Part> parts;
            {
                auto prep_c = db_.prepare(
                    "SELECT ci.component_product_id, p.name, ci.quantity, p.is_active "
                    "FROM combo_items ci JOIN products p ON p.id = ci.component_product_id "
                    "WHERE ci.combo_product_id = ? ORDER BY ci.rowid ASC;");
                if (!prep_c.is_success()) { db_.execute("ROLLBACK;"); return contracts::Result<contracts::SaleConfirmationDto>::fail(prep_c.error_code(), prep_c.error_message()); }
                auto stmt_c = std::move(prep_c.value());
                stmt_c.bind_text(1, it.product_id);
                while (true) {
                    auto step_c = stmt_c.step();
                    if (!step_c.is_success()) { db_.execute("ROLLBACK;"); return contracts::Result<contracts::SaleConfirmationDto>::fail(step_c.error_code(), step_c.error_message()); }
                    if (!step_c.value()) break;
                    parts.push_back(Part{stmt_c.get_text(0), stmt_c.get_text(1), stmt_c.get_int64(2), stmt_c.get_int64(3) != 0});
                }
            }
            if (parts.empty()) {
                db_.execute("ROLLBACK;");
                return contracts::Result<contracts::SaleConfirmationDto>::fail(
                    contracts::ErrorCode::Conflict, "El combo '" + it.product_name + "' no tiene productos y no se puede vender.");
            }
            for (const auto& part : parts) {
                if (!part.active) {
                    db_.execute("ROLLBACK;");
                    return contracts::Result<contracts::SaleConfirmationDto>::fail(
                        contracts::ErrorCode::Conflict,
                        "El combo '" + it.product_name + "' incluye '" + part.name + "', que está dado de baja en el catálogo.");
                }
                std::int64_t multiplier = 0;
                if (!safe_multiply(part.qty, it.quantity, multiplier)) {
                    db_.execute("ROLLBACK;");
                    return contracts::Result<contracts::SaleConfirmationDto>::fail(
                        contracts::ErrorCode::InvalidInput, "Desbordamiento numérico en consumo del combo '" + it.product_name + "'");
                }
                if (!add_recipe_consumption(part.product_id, multiplier, err_code, err_msg)) { ok = false; break; }
            }
        } else {
            ok = add_recipe_consumption(it.product_id, it.quantity, err_code, err_msg);
        }
        if (!ok) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(err_code, err_msg);
        }
    }

    // Comprobar existencias actuales de cada ingrediente contra el consumo total
    for (const auto& [ing_id, needed] : ingredient_needed) {
        auto prep_stk = db_.prepare("SELECT name, current_stock FROM ingredients WHERE id = ?;");
        if (!prep_stk.is_success()) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(prep_stk.error_code(), prep_stk.error_message());
        }
        auto stmt_stk = std::move(prep_stk.value());
        stmt_stk.bind_text(1, ing_id);
        auto step_stk = stmt_stk.step();
        if (!step_stk.is_success() || !step_stk.value()) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(
                contracts::ErrorCode::NotFound,
                "Insumo no encontrado: " + ing_id
            );
        }

        std::string name = stmt_stk.get_text(0);
        std::int64_t current_stock = stmt_stk.get_int64(1);
        stmt_stk.reset();

        if (current_stock < needed) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(
                contracts::ErrorCode::InsufficientStock,
                "Existencias insuficientes para '" + name + "'. Disponible: " +
                std::to_string(current_stock) + ", Requerido: " + std::to_string(needed)
            );
        }
    }

    // 9a. B18: cargo extra por pago con tarjeta, con la configuración vigente en este momento (la instantánea queda en la venta).
    contracts::Money charged = total;
    std::int64_t surcharge_cents = 0, surcharge_bp = 0, surcharge_fixed = 0;
    // B21: si el neto queda en $0.00 no hay nada que cobrar con tarjeta: sin cargo.
    if (payment_method == contracts::PaymentMethod::Tarjeta && total.cents() > 0) {
        const auto cfg = read_card_surcharge_config(db_);
        surcharge_bp = cfg.percent_hundredths;
        surcharge_fixed = cfg.fixed.cents();
        std::int64_t charged_cents = 0;
        if (!domain::card_surcharge_cents(total.cents(), surcharge_bp, surcharge_fixed, surcharge_cents) ||
            !safe_add(total.cents(), surcharge_cents, charged_cents)) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(
                contracts::ErrorCode::InvalidInput, "Desbordamiento numérico al calcular el cargo por pago con tarjeta");
        }
        charged = contracts::Money::from_cents(charged_cents);
    }

    // 9. Validar método de pago y monto recibido
    if (payment_method == contracts::PaymentMethod::Efectivo) {
        if (cash_received < total) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(
                contracts::ErrorCode::InvalidInput,
                "El monto recibido en efectivo (" + cash_received.to_string() + ") es menor al total (" + total.to_string() + ")"
            );
        }
        change = cash_received - total;
    } else {
        cash_received = charged;   // B18: tarjeta y transferencia se cobran por fuera; lo cobrado incluye el cargo
        change = contracts::Money::zero();
    }

    // 10. Inserciones atómicas de venta, líneas, inventario, pago, movimiento de caja y auditoría
    std::string sale_id = generate_id("sale");
    auto folio_res = generate_next_folio(shift_register_id);
    if (!folio_res.is_success()) {
        db_.execute("ROLLBACK;");
        return contracts::Result<contracts::SaleConfirmationDto>::fail(folio_res.error_code(), folio_res.error_message());
    }
    const std::string folio = folio_res.value();
    const auto ts = domain::now();
    const std::string& now = ts.local;

    // B22: instantánea del emisor y del desglose del cargo por tarjeta (cambiar la configuración después no altera la venta).
    const contracts::FiscalDataDto issuer = read_fiscal_data(db_);
    TaxSnapshot surcharge_tax;
    if (surcharge_cents > 0) {
        const std::string tax_error = snapshot_surcharge_tax(db_, surcharge_cents, surcharge_tax);
        if (!tax_error.empty()) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(contracts::ErrorCode::StorageFailure, tax_error);
        }
    }

    // 10.1 Inserción de venta
    {
        auto prep_sale = db_.prepare(
            "INSERT INTO sales (id, folio, shift_id, user_id, total_cents, idempotency_key, created_at, cashier_name, created_at_utc, discount_cents, "
            "card_surcharge_cents, card_surcharge_bp, card_surcharge_fixed_cents, manual_discount_cents, manual_discount_kind, "
            "manual_discount_value, manual_discount_reason, manual_discount_applied_by, manual_discount_authorized_by, "
            "manual_discount_authorized_name, issuer_tax_id_label, issuer_tax_id, issuer_legal_name, issuer_tax_regime, issuer_address, "
            "issuer_postal_code, surcharge_tax_name, surcharge_tax_rate_bp, surcharge_tax_base_cents, surcharge_tax_cents, "
            "surcharge_product_key, surcharge_unit_key, price_tax_mode, tax_added_cents) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);"
        );
        if (!prep_sale.is_success()) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(prep_sale.error_code(), prep_sale.error_message());
        }
        auto stmt_s = std::move(prep_sale.value());
        stmt_s.bind_text(1, sale_id);
        stmt_s.bind_text(2, folio);
        stmt_s.bind_text(3, shift_id);
        stmt_s.bind_text(4, user_id);
        stmt_s.bind_int64(5, total.cents());
        if (!idempotency_key.empty()) {
            stmt_s.bind_text(6, idempotency_key);
        } else {
            stmt_s.bind_null(6);
        }
        stmt_s.bind_text(7, now);
        stmt_s.bind_text(8, cashier_name);
        stmt_s.bind_text(9, ts.utc);
        stmt_s.bind_int64(10, discount_total_cents);
        stmt_s.bind_int64(11, surcharge_cents);
        stmt_s.bind_int64(12, payment_method == contracts::PaymentMethod::Tarjeta ? surcharge_bp : 0);
        stmt_s.bind_int64(13, payment_method == contracts::PaymentMethod::Tarjeta ? surcharge_fixed : 0);
        stmt_s.bind_int64(14, manual.cents);
        stmt_s.bind_text(15, manual.cents > 0 ? manual.kind : std::string());
        stmt_s.bind_int64(16, manual.cents > 0 ? manual.value : 0);
        stmt_s.bind_text(17, manual.cents > 0 ? manual.reason : std::string());
        stmt_s.bind_text(18, manual.cents > 0 ? manual.applied_by : std::string());
        stmt_s.bind_text(19, manual.cents > 0 ? manual.authorized_by : std::string());
        stmt_s.bind_text(20, manual.cents > 0 ? manual.authorized_name : std::string());
        stmt_s.bind_text(21, issuer.tax_id_label);
        stmt_s.bind_text(22, issuer.tax_id);
        stmt_s.bind_text(23, issuer.legal_name);
        stmt_s.bind_text(24, issuer.tax_regime);
        stmt_s.bind_text(25, issuer.address);
        stmt_s.bind_text(26, issuer.postal_code);
        stmt_s.bind_text(27, surcharge_tax.name);
        if (surcharge_tax.has_tax) {
            stmt_s.bind_int64(28, surcharge_tax.rate_bp);
            stmt_s.bind_int64(29, surcharge_tax.base);
            stmt_s.bind_int64(30, surcharge_tax.tax);
        } else {
            stmt_s.bind_null(28);
            stmt_s.bind_null(29);
            stmt_s.bind_null(30);
        }
        stmt_s.bind_text(31, surcharge_tax.product_key);
        stmt_s.bind_text(32, surcharge_tax.unit_key);
        stmt_s.bind_text(33, contracts::price_tax_mode_code(price_mode));
        stmt_s.bind_int64(34, tax_added_total);

        auto step = stmt_s.step();
        if (!step.is_success()) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(step.error_code(), step.error_message());
        }
    }

    // 10.2 Inserción de líneas de venta (instantánea inmutable)
    for (const auto& it : items) {
        std::string item_id = generate_id("sitem");
        // B22: desglose de la línea (con promoción y descuento autorizado ya repartidos), calculado antes en 7d.
        const TaxSnapshot& line_tax = it.tax;
        auto prep_item = db_.prepare(
            "INSERT INTO sale_items (id, sale_id, product_id, product_name, quantity, unit_price_cents, subtotal_cents, notes, "
            "discount_cents, promotion_id, promotion_name, promotion_kind, promotion_params, manual_discount_cents, "
            "tax_name, tax_rate_bp, tax_base_cents, tax_cents, tax_product_key, tax_unit_key, tax_added_cents) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);"
        );
        if (!prep_item.is_success()) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(prep_item.error_code(), prep_item.error_message());
        }
        auto stmt_it = std::move(prep_item.value());
        stmt_it.bind_text(1, item_id);
        stmt_it.bind_text(2, sale_id);
        stmt_it.bind_text(3, it.product_id);
        stmt_it.bind_text(4, it.product_name);
        stmt_it.bind_int64(5, it.quantity);
        stmt_it.bind_int64(6, it.unit_price_cents);
        stmt_it.bind_int64(7, it.subtotal_cents);
        stmt_it.bind_text(8, it.notes);
        stmt_it.bind_int64(9, it.discount_cents);
        if (it.promotion_id.empty()) stmt_it.bind_null(10); else stmt_it.bind_text(10, it.promotion_id);
        stmt_it.bind_text(11, it.promotion_name);
        stmt_it.bind_text(12, it.promotion_kind);
        stmt_it.bind_text(13, it.promotion_params);
        stmt_it.bind_int64(14, it.manual_cents);
        stmt_it.bind_text(15, line_tax.name);
        if (line_tax.has_tax) {
            stmt_it.bind_int64(16, line_tax.rate_bp);
            stmt_it.bind_int64(17, line_tax.base);
            stmt_it.bind_int64(18, line_tax.tax);
        } else {
            stmt_it.bind_null(16);
            stmt_it.bind_null(17);
            stmt_it.bind_null(18);
        }
        stmt_it.bind_text(19, line_tax.product_key);
        stmt_it.bind_text(20, line_tax.unit_key);
        stmt_it.bind_int64(21, line_tax.added);

        auto step = stmt_it.step();
        if (!step.is_success()) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(step.error_code(), step.error_message());
        }
    }

    // 10.3 Descuento de inventario y movimientos de insumos
    for (const auto& [ing_id, needed] : ingredient_needed) {
        std::string mov_id = generate_id("mov");
        auto prep_mov = db_.prepare(
            "INSERT INTO stock_movements (id, ingredient_id, movement_type, quantity_base_units, reason, created_at, created_at_utc, actor_user_id) "
            "VALUES (?, ?, 'SALE', ?, ?, ?, ?, ?);"
        );
        if (!prep_mov.is_success()) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(prep_mov.error_code(), prep_mov.error_message());
        }
        auto stmt_m = std::move(prep_mov.value());
        stmt_m.bind_text(1, mov_id);
        stmt_m.bind_text(2, ing_id);
        stmt_m.bind_int64(3, -needed);
        stmt_m.bind_text(4, "Venta " + folio);
        stmt_m.bind_text(5, now);
        stmt_m.bind_text(6, ts.utc);
        stmt_m.bind_text(7, user_id);

        auto step_m = stmt_m.step();
        if (!step_m.is_success()) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(step_m.error_code(), step_m.error_message());
        }

        // Existencias y valuación por la función compartida, dentro de la transacción de la venta
        auto ledger_res = apply_stock_change(db_, ing_id, StockChangeKind::Outflow, needed);
        if (!ledger_res.is_success()) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(ledger_res.error_code(), ledger_res.error_message());
        }
    }

    // 10.4 Inserción de pago declarado
    {
        std::string pay_id = generate_id("pay");
        auto prep_pay = db_.prepare(
            "INSERT INTO payment_records (id, sale_id, payment_method, amount_cents, cash_received_cents, change_cents, created_at, created_at_utc) "
            "VALUES (?, ?, ?, ?, ?, ?, ?, ?);"
        );
        if (!prep_pay.is_success()) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(prep_pay.error_code(), prep_pay.error_message());
        }
        auto stmt_p = std::move(prep_pay.value());
        stmt_p.bind_text(1, pay_id);
        stmt_p.bind_text(2, sale_id);
        stmt_p.bind_text(3, contracts::to_string(payment_method));
        stmt_p.bind_int64(4, charged.cents());   // B18: lo pagado (con tarjeta incluye el cargo)
        stmt_p.bind_int64(5, cash_received.cents());
        stmt_p.bind_int64(6, change.cents());
        stmt_p.bind_text(7, now);
        stmt_p.bind_text(8, ts.utc);

        auto step = stmt_p.step();
        if (!step.is_success()) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(step.error_code(), step.error_message());
        }
    }

    // 10.5 Inserción de movimiento de caja en cash_movements
    {
        std::string cmov_id = generate_id("cmov");
        std::int64_t cash_impact = (payment_method == contracts::PaymentMethod::Efectivo) ? total.cents() : 0;
        std::string desc = "Venta " + folio + " [" + contracts::to_string(payment_method) + "]";

        auto prep_cmov = db_.prepare(
            "INSERT INTO cash_movements (id, shift_id, movement_type, amount_cents, description, created_at, created_at_utc) "
            "VALUES (?, ?, 'SALE', ?, ?, ?, ?);"
        );
        if (!prep_cmov.is_success()) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(prep_cmov.error_code(), prep_cmov.error_message());
        }
        auto stmt_cm = std::move(prep_cmov.value());
        stmt_cm.bind_text(1, cmov_id);
        stmt_cm.bind_text(2, shift_id);
        stmt_cm.bind_int64(3, cash_impact);
        stmt_cm.bind_text(4, desc);
        stmt_cm.bind_text(5, now);
        stmt_cm.bind_text(6, ts.utc);

        auto step = stmt_cm.step();
        if (!step.is_success()) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(step.error_code(), step.error_message());
        }
    }

    // 10.6 Vaciar carrito de la base de datos (borrador se limpia solo ante éxito)
    {
        auto prep_clear = db_.prepare("DELETE FROM cart_items WHERE cart_id = ?;");
        if (!prep_clear.is_success()) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(prep_clear.error_code(), prep_clear.error_message());
        }
        auto stmt_cl = std::move(prep_clear.value());
        stmt_cl.bind_text(1, cart_id);
        auto step = stmt_cl.step();
        if (!step.is_success()) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(step.error_code(), step.error_message());
        }
        auto prep_md = db_.prepare("UPDATE carts SET manual_kind = '', manual_value = 0, manual_reason = '', manual_applied_by = '', "
                                   "manual_authorized_by = '', manual_authorized_name = '', manual_base_net_cents = 0, manual_notice = '' "
                                   "WHERE id = ?;");
        if (!prep_md.is_success()) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(prep_md.error_code(), prep_md.error_message());
        }
        auto stmt_md = std::move(prep_md.value());
        stmt_md.bind_text(1, cart_id);
        auto step_md = stmt_md.step();
        if (!step_md.is_success()) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(step_md.error_code(), step_md.error_message());
        }
    }

    // B21: bitácora del descuento manual, dentro de la transacción de la venta.
    if (manual.cents > 0) {
        auto audit_md = account_service_->record_audit_event("SALE_MANUAL_DISCOUNT",
            "Venta " + folio + ": descuento autorizado de " + contracts::Money::from_cents(manual.cents).to_string() +
            "; cajero: " + cashier_name + "; autorizó: " + manual.authorized_name + "; motivo: " + manual.reason);
        if (!audit_md.is_success()) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(audit_md.error_code(), audit_md.error_message());
        }
    }

    // 10.7 Registrar auditoría (sin secretos) dentro de la misma transacción
    {
        std::string audit_id = generate_id("audit");
        std::string details = "Venta confirmada folio " + folio + " por " + charged.to_string() + " [" + contracts::to_string(payment_method) + "]";
        if (surcharge_cents > 0) details += " con cargo por tarjeta de " + contracts::Money::from_cents(surcharge_cents).to_string();
        if (promo_discount_cents > 0) {
            // El descuento de promociones y las promociones aplicadas, por nombre (sin repetir).
            std::vector<std::string> promo_names;
            for (const auto& it : items) {
                if (it.discount_cents - it.manual_cents > 0 && std::find(promo_names.begin(), promo_names.end(), it.promotion_name) == promo_names.end()) {
                    promo_names.push_back(it.promotion_name);
                }
            }
            details += " con descuento de " + contracts::Money::from_cents(promo_discount_cents).to_string() + " (";
            for (std::size_t pi = 0; pi < promo_names.size(); ++pi) details += (pi ? ", " : "") + promo_names[pi];
            details += ")";
        }
        auto prep_aud = db_.prepare(
            "INSERT INTO audit_events (id, event_type, user_id, details, created_at, created_at_utc) "
            "VALUES (?, 'SALE_CONFIRMED', ?, ?, ?, ?);"
        );
        if (!prep_aud.is_success()) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(prep_aud.error_code(), prep_aud.error_message());
        }
        auto stmt_a = std::move(prep_aud.value());
        stmt_a.bind_text(1, audit_id);
        stmt_a.bind_text(2, user_id);
        stmt_a.bind_text(3, details);
        stmt_a.bind_text(4, now);
        stmt_a.bind_text(5, ts.utc);

        auto step = stmt_a.step();
        if (!step.is_success()) {
            db_.execute("ROLLBACK;");
            return contracts::Result<contracts::SaleConfirmationDto>::fail(step.error_code(), step.error_message());
        }
    }

    // 11. Confirmar transacción
    auto tx_commit = db_.execute("COMMIT;");
    if (!tx_commit.is_success()) {
        db_.execute("ROLLBACK;");
        return contracts::Result<contracts::SaleConfirmationDto>::fail(tx_commit.error_code(), tx_commit.error_message());
    }

    {
        std::lock_guard<std::mutex> lock(last_confirmed_mutex_);
        last_confirmed_folio_ = folio;
        last_confirmed_user_id_ = user_id;
    }

    contracts::SaleConfirmationDto result;
    result.sale_id = sale_id;
    result.folio = folio;
    result.total = charged;
    result.products_total = total;
    result.added_tax = contracts::Money::from_cents(tax_added_total);
    result.card_surcharge = contracts::Money::from_cents(surcharge_cents);
    result.cash_received = cash_received;
    result.change = change;
    result.payment_method = payment_method;
    result.created_at = now;

    return contracts::Result<contracts::SaleConfirmationDto>::ok(result);
}

contracts::Result<contracts::SaleConfirmationDto> SqliteSaleService::get_sale_by_folio(const std::string& folio) {
    auto perm_check = check_permission_or_fail("pos.sell");
    if (!perm_check.is_success()) {
        return contracts::Result<contracts::SaleConfirmationDto>::fail(perm_check.error_code(), perm_check.error_message());
    }

    const char* sql =
        "SELECT s.id, s.folio, s.total_cents, s.created_at, "
        "p.payment_method, p.cash_received_cents, p.change_cents, s.card_surcharge_cents "
        "FROM sales s "
        "LEFT JOIN payment_records p ON s.id = p.sale_id "
        "WHERE s.folio = ? LIMIT 1;";

    auto prep = db_.prepare(sql);
    if (!prep.is_success()) {
        return contracts::Result<contracts::SaleConfirmationDto>::fail(prep.error_code(), prep.error_message());
    }

    auto stmt = std::move(prep.value());
    stmt.bind_text(1, folio);
    auto step = stmt.step();
    if (!step.is_success() || !step.value()) {
        return contracts::Result<contracts::SaleConfirmationDto>::fail(
            contracts::ErrorCode::NotFound,
            "Venta no encontrada con folio: " + folio
        );
    }

    contracts::SaleConfirmationDto dto;
    dto.sale_id = stmt.get_text(0);
    dto.folio = stmt.get_text(1);
    dto.products_total = contracts::Money(stmt.get_int64(2));
    dto.card_surcharge = contracts::Money(stmt.get_int64(7));
    dto.total = dto.products_total + dto.card_surcharge;   // B18: lo cobrado
    dto.created_at = stmt.get_text(3);
    dto.payment_method = parse_payment_method(stmt.is_null(4) ? "EFECTIVO" : stmt.get_text(4));
    dto.cash_received = stmt.is_null(5) ? dto.total : contracts::Money(stmt.get_int64(5));
    dto.change = stmt.is_null(6) ? contracts::Money::zero() : contracts::Money(stmt.get_int64(6));

    return contracts::Result<contracts::SaleConfirmationDto>::ok(dto);
}

void SqliteSaleService::invalidate_session_state() {
    std::lock_guard<std::mutex> lock(last_confirmed_mutex_);
    last_confirmed_folio_.clear();
    last_confirmed_user_id_.clear();
}

contracts::Result<contracts::TicketDto> SqliteSaleService::get_ticket(const std::string& folio) {
    if (!account_service_ || !account_service_->is_authenticated()) {
        return contracts::Result<contracts::TicketDto>::fail(
            contracts::ErrorCode::Forbidden,
            "Se requiere inicio de sesión"
        );
    }
    auto cur_user = account_service_->current_user();
    if (!cur_user.is_success()) {
        return contracts::Result<contracts::TicketDto>::fail(
            contracts::ErrorCode::Forbidden,
            "Usuario no autenticado o sesión inválida"
        );
    }

    bool has_reprint = account_service_->has_permission("pos.reprint");
    bool is_recent_seller = false;
    {
        std::lock_guard<std::mutex> lock(last_confirmed_mutex_);
        if (!last_confirmed_folio_.empty() && folio == last_confirmed_folio_ && cur_user.value().id == last_confirmed_user_id_) {
            is_recent_seller = account_service_->has_permission("pos.sell");
        }
    }

    if (!has_reprint && !is_recent_seller) {
        return contracts::Result<contracts::TicketDto>::fail(
            contracts::ErrorCode::Forbidden,
            "Permiso insuficiente: pos.reprint"
        );
    }

    const char* sql_sale =
        "SELECT s.id, s.folio, s.total_cents, s.created_at, "
        "p.payment_method, p.cash_received_cents, p.change_cents, "
        "CASE "
        "    WHEN s.cashier_name IS NOT NULL AND LENGTH(s.cashier_name) > 0 THEN s.cashier_name "
        "    WHEN s.user_id IS NOT NULL AND LENGTH(s.user_id) > 0 THEN ('Nombre histórico no disponible (' || s.user_id || ')') "
        "    ELSE 'Nombre histórico no disponible' "
        "END, s.discount_cents, s.card_surcharge_cents, s.manual_discount_cents, s.manual_discount_reason, "
        "s.issuer_tax_id_label, s.issuer_tax_id, s.surcharge_tax_name, s.surcharge_tax_rate_bp, s.surcharge_tax_cents, "
        "s.price_tax_mode, s.tax_added_cents "
        "FROM sales s "
        "LEFT JOIN payment_records p ON s.id = p.sale_id "
        "WHERE s.folio = ? LIMIT 1;";

    auto prep_s = db_.prepare(sql_sale);
    if (!prep_s.is_success()) {
        return contracts::Result<contracts::TicketDto>::fail(prep_s.error_code(), prep_s.error_message());
    }

    auto stmt_s = std::move(prep_s.value());
    stmt_s.bind_text(1, folio);
    auto step_s = stmt_s.step();
    if (!step_s.is_success() || !step_s.value()) {
        return contracts::Result<contracts::TicketDto>::fail(
            contracts::ErrorCode::NotFound,
            "Venta no encontrada para ticket con folio: " + folio
        );
    }

    std::string sale_id = stmt_s.get_text(0);
    contracts::TicketDto ticket;
    ticket.folio = stmt_s.get_text(1);
    ticket.business_name = "Cafetería ITCH II";
    ticket.created_at = stmt_s.get_text(3);
    ticket.cashier_name = stmt_s.is_null(7) ? "" : stmt_s.get_text(7);
    
    std::string pm_str = stmt_s.is_null(4) ? "EFECTIVO" : stmt_s.get_text(4);
    if (pm_str == "TARJETA") {
        ticket.payment_method = contracts::PaymentMethod::Tarjeta;
    } else if (pm_str == "TRANSFERENCIA") {
        ticket.payment_method = contracts::PaymentMethod::Transferencia;
    } else {
        ticket.payment_method = contracts::PaymentMethod::Efectivo;
    }

    ticket.products_total = contracts::Money(stmt_s.get_int64(2));
    ticket.card_surcharge = contracts::Money(stmt_s.get_int64(9));
    ticket.total = ticket.products_total + ticket.card_surcharge;   // B18: lo cobrado
    ticket.discount = contracts::Money(stmt_s.get_int64(8));
    ticket.subtotal = ticket.products_total + ticket.discount;
    // B25: con precios sin impuesto, products_total ya trae el impuesto sumado: el subtotal es antes de impuesto.
    ticket.taxes_added = stmt_s.get_text(17) == "ADDED";
    if (ticket.taxes_added) ticket.subtotal = ticket.subtotal - contracts::Money(stmt_s.get_int64(18));
    ticket.manual_discount = contracts::Money(stmt_s.get_int64(10));
    ticket.manual_discount_reason = stmt_s.get_text(11);
    // B22: emisor guardado en la venta e impuestos por (nombre, tasa).
    ticket.issuer_tax_label = stmt_s.get_text(12);
    ticket.issuer_tax_id = stmt_s.get_text(13);
    std::int64_t untaxed_cents = 0;
    auto add_tax = [&ticket](const std::string& name, std::int64_t rate_bp, std::int64_t cents) {
        for (auto& line : ticket.tax_lines) {
            if (line.name == name && line.rate_bp == rate_bp) {
                line.tax = line.tax + contracts::Money::from_cents(cents);
                return;
            }
        }
        ticket.tax_lines.push_back(contracts::TicketTaxLineDto{name, rate_bp, contracts::Money::from_cents(cents)});
    };
    const std::int64_t ticket_surcharge = ticket.card_surcharge.cents();
    const bool surcharge_taxed = !stmt_s.is_null(15);
    const std::string surcharge_tax_name = stmt_s.get_text(14);
    const std::int64_t surcharge_rate = surcharge_taxed ? stmt_s.get_int64(15) : 0;
    const std::int64_t surcharge_tax_cents = surcharge_taxed ? stmt_s.get_int64(16) : 0;
    ticket.cash_received = stmt_s.is_null(5) ? ticket.total : contracts::Money(stmt_s.get_int64(5));
    ticket.change = stmt_s.is_null(6) ? contracts::Money::zero() : contracts::Money(stmt_s.get_int64(6));

    // Consultar líneas inmutables de la venta
    const char* sql_items =
        "SELECT product_name, quantity, unit_price_cents, subtotal_cents, notes, discount_cents, promotion_name, manual_discount_cents, "
        "tax_name, tax_rate_bp, tax_cents FROM sale_items WHERE sale_id = ? ORDER BY rowid ASC;";

    auto prep_it = db_.prepare(sql_items);
    if (!prep_it.is_success()) {
        return contracts::Result<contracts::TicketDto>::fail(prep_it.error_code(), prep_it.error_message());
    }

    auto stmt_it = std::move(prep_it.value());
    stmt_it.bind_text(1, sale_id);
    while (true) {
        auto step = stmt_it.step();
        if (!step.is_success()) {
            return contracts::Result<contracts::TicketDto>::fail(step.error_code(), step.error_message());
        }
        if (!step.value()) break;

        contracts::TicketLineItemDto it;
        it.product_name = stmt_it.get_text(0);
        it.quantity = stmt_it.get_int64(1);
        it.unit_price = contracts::Money(stmt_it.get_int64(2));
        it.subtotal = contracts::Money(stmt_it.get_int64(3));
        it.notes = stmt_it.get_text(4);
        // En el ticket, el descuento de la línea es solo el de promoción; el autorizado va aparte.
        it.discount = contracts::Money(stmt_it.get_int64(5) - stmt_it.get_int64(7));
        it.promotion_name = stmt_it.get_text(6);
        if (stmt_it.is_null(9)) {
            untaxed_cents += stmt_it.get_int64(3) - stmt_it.get_int64(5);
        } else {
            add_tax(stmt_it.get_text(8), stmt_it.get_int64(9), stmt_it.get_int64(10));
        }
        ticket.items.push_back(std::move(it));
    }
    if (ticket_surcharge > 0 && !ticket.taxes_added) {   // con precios sin impuesto el cargo ya trae el suyo y no se suma a las líneas
        if (surcharge_taxed) add_tax(surcharge_tax_name, surcharge_rate, surcharge_tax_cents);
        else untaxed_cents += ticket_surcharge;
    }
    ticket.untaxed_total = contracts::Money::from_cents(untaxed_cents);
    std::sort(ticket.tax_lines.begin(), ticket.tax_lines.end(),
              [](const contracts::TicketTaxLineDto& a, const contracts::TicketTaxLineDto& b) {
                  return a.rate_bp != b.rate_bp ? a.rate_bp > b.rate_bp : a.name < b.name;
              });

    // B18: reembolsos de la venta (los importes devueltos y el motivo)
    {
        auto prep_r = db_.prepare("SELECT id, folio, created_at, amount_cents, reason FROM refunds WHERE sale_id = ? ORDER BY created_at, rowid;");
        if (prep_r.is_success()) {
            auto stmt_r = std::move(prep_r.value());
            stmt_r.bind_text(1, sale_id);
            std::vector<std::string> refund_ids;
            while (true) {
                auto step = stmt_r.step();
                if (!step.is_success() || !step.value()) break;
                contracts::TicketRefundDto rf;
                refund_ids.push_back(stmt_r.get_text(0));
                rf.refund_folio = stmt_r.get_text(1);
                rf.created_at = stmt_r.get_text(2);
                rf.amount = contracts::Money(stmt_r.get_int64(3));
                rf.reason = stmt_r.get_text(4);
                ticket.refunded_total = ticket.refunded_total + rf.amount;
                ticket.refunds.push_back(std::move(rf));
            }
            for (std::size_t i = 0; i < refund_ids.size(); ++i) {
                auto prep_l = db_.prepare("SELECT product_name, quantity, amount_cents FROM refund_items WHERE refund_id = ? ORDER BY rowid;");
                if (!prep_l.is_success()) break;
                auto stmt_l = std::move(prep_l.value());
                stmt_l.bind_text(1, refund_ids[i]);
                while (true) {
                    auto step = stmt_l.step();
                    if (!step.is_success() || !step.value()) break;
                    ticket.refunds[i].lines.push_back(contracts::TicketRefundLineDto{
                        stmt_l.get_text(0), stmt_l.get_int64(1), contracts::Money(stmt_l.get_int64(2))});
                }
            }
        }
    }

    return contracts::Result<contracts::TicketDto>::ok(ticket);
}

contracts::Result<std::vector<contracts::TicketSummaryDto>> SqliteSaleService::get_recent_tickets(int limit) {
    auto perm_check = check_permission_or_fail("pos.reprint");
    if (!perm_check.is_success()) {
        return contracts::Result<std::vector<contracts::TicketSummaryDto>>::fail(perm_check.error_code(), perm_check.error_message());
    }

    if (limit <= 0) limit = 50;

    const char* sql =
        "SELECT s.folio, s.created_at, s.total_cents + s.card_surcharge_cents, "
        "CASE "
        "    WHEN s.cashier_name IS NOT NULL AND LENGTH(s.cashier_name) > 0 THEN s.cashier_name "
        "    WHEN s.user_id IS NOT NULL AND LENGTH(s.user_id) > 0 THEN ('Nombre histórico no disponible (' || s.user_id || ')') "
        "    ELSE 'Nombre histórico no disponible' "
        "END, "
        "p.payment_method, "
        "(SELECT COALESCE(SUM(si.quantity), 0) FROM sale_items si WHERE si.sale_id = s.id), "
        "s.card_surcharge_cents, "
        "COALESCE((SELECT SUM(r.amount_cents) FROM refunds r WHERE r.sale_id = s.id), 0) "
        "FROM sales s "
        "LEFT JOIN payment_records p ON s.id = p.sale_id "
        "ORDER BY s.created_at DESC LIMIT ?;";

    auto prep = db_.prepare(sql);
    if (!prep.is_success()) {
        return contracts::Result<std::vector<contracts::TicketSummaryDto>>::fail(prep.error_code(), prep.error_message());
    }

    auto stmt = std::move(prep.value());
    stmt.bind_int64(1, limit);

    std::vector<contracts::TicketSummaryDto> result;
    while (true) {
        auto step = stmt.step();
        if (!step.is_success()) {
            return contracts::Result<std::vector<contracts::TicketSummaryDto>>::fail(step.error_code(), step.error_message());
        }
        if (!step.value()) break;

        contracts::TicketSummaryDto item;
        item.folio = stmt.get_text(0);
        item.created_at = stmt.get_text(1);
        item.total = contracts::Money(stmt.get_int64(2));
        item.cashier_name = stmt.is_null(3) ? "" : stmt.get_text(3);
        item.payment_method = parse_payment_method(stmt.is_null(4) ? "EFECTIVO" : stmt.get_text(4));
        item.items_count = stmt.get_int64(5);
        item.card_surcharge = contracts::Money(stmt.get_int64(6));
        item.refunded_total = contracts::Money(stmt.get_int64(7));

        result.push_back(std::move(item));
    }

    return contracts::Result<std::vector<contracts::TicketSummaryDto>>::ok(result);
}

contracts::Result<contracts::CheckoutPreviewDto> SqliteSaleService::preview_checkout(contracts::PaymentMethod payment_method) {
    using R = contracts::Result<contracts::CheckoutPreviewDto>;
    auto perm_check = check_permission_or_fail("pos.sell");
    if (!perm_check.is_success()) return R::fail(perm_check.error_code(), perm_check.error_message());
    auto cart = cart_service_->get_cart();
    if (!cart.is_success()) return R::fail(cart.error_code(), cart.error_message());

    contracts::CheckoutPreviewDto dto;
    dto.payment_method = payment_method;
    dto.products_total = cart.value().total;
    dto.discount = cart.value().discount;
    dto.manual_discount = cart.value().manual_discount;
    dto.price_mode = cart.value().price_mode;   // B25
    dto.added_tax = cart.value().added_tax;
    dto.products_net = cart.value().total - cart.value().added_tax;
    dto.charged_total = dto.products_total;
    if (payment_method == contracts::PaymentMethod::Tarjeta) {
        const auto cfg = read_card_surcharge_config(db_);
        dto.percent_hundredths = cfg.percent_hundredths;
        dto.fixed = cfg.fixed;
        std::int64_t surcharge = 0, charged = 0;
        // B21: con un total de $0.00 no hay cargo por tarjeta.
        if ((dto.products_total.cents() > 0 &&
             !domain::card_surcharge_cents(dto.products_total.cents(), cfg.percent_hundredths, cfg.fixed.cents(), surcharge)) ||
            !safe_add(dto.products_total.cents(), surcharge, charged)) {
            return R::fail(contracts::ErrorCode::InvalidInput, "Desbordamiento numérico al calcular el cargo por pago con tarjeta");
        }
        dto.card_surcharge = contracts::Money::from_cents(surcharge);
        dto.charged_total = contracts::Money::from_cents(charged);
    }
    return R::ok(dto);
}

} // namespace app::services
