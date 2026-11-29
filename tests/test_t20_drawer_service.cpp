#include "app/contracts/print_config_service.hpp"
#include "app/domain/clock.hpp"
#include "app/services/sqlite_account_service.hpp"
#include "app/services/sqlite_cart_service.hpp"
#include "app/services/sqlite_catalog_service.hpp"
#include "app/services/sqlite_print_config_service.hpp"
#include "app/services/sqlite_refund_service.hpp"
#include "app/services/sqlite_sale_service.hpp"
#include "app/services/sqlite_shift_service.hpp"
#include "app/storage/migration_runner.hpp"
#include "app/storage/sqlite_database.hpp"

#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

void check(bool cond, const std::string& msg) {
    if (!cond) {
        std::cerr << "[FAIL] " << msg << "\n";
        ++g_failures;
    }
}

void set_env_var(const char* name, const std::string& value) {
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    if (value.empty()) unsetenv(name);
    else setenv(name, value.c_str(), 1);
#endif
}

std::vector<std::uint8_t> read_file_bytes(const std::filesystem::path& p) {
    std::ifstream f(p, std::ios::binary);
    if (!f.is_open()) return {};
    return std::vector<std::uint8_t>((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
}

int count_drawer_audits(app::storage::SqliteDatabase& db, const std::string& substr) {
    auto prep = db.prepare("SELECT COUNT(*) FROM audit_events WHERE event_type = 'CASH_DRAWER_OPENED' AND details LIKE ?;");
    if (!prep.is_success()) return -1;
    auto stmt = std::move(prep.value());
    stmt.bind_text(1, "%" + substr + "%");
    auto st = stmt.step();
    if (!st.is_success() || !st.value()) return -1;
    return static_cast<int>(stmt.get_int64(0));
}

} // namespace

int main() {
    namespace fs = std::filesystem;
    using namespace app::contracts;
    using namespace app::services;
    using namespace app::storage;

    const fs::path tmp_dir = fs::temp_directory_path() /
        ("cafeteria_t20_drawer_test_" + std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code ec;
    fs::create_directories(tmp_dir, ec);
    const fs::path db_path = tmp_dir / "test.db";
    const fs::path out_bytes_path = tmp_dir / "drawer_pulse.bin";

    {
        SqliteDatabase db;
        check(db.open(db_path.string()).is_success(), "Abrir SQLite de prueba");
        MigrationRunner runner(db);
        auto mig = runner.run_pending_migrations_from_dir(std::string(SOURCE_MIGRATIONS_DIR));
        check(mig.is_success(), "Aplicar migraciones hasta 025: " + mig.error_message());

        auto acc = std::make_shared<SqliteAccountService>(db);
        auto cat = std::make_shared<SqliteCatalogService>(db, acc);
        auto shift = std::make_shared<SqliteShiftService>(db, acc);
        auto cart = std::make_shared<SqliteCartService>(db, acc, cat);
        auto sale = std::make_shared<SqliteSaleService>(db, acc, cart, shift);
        auto refund = std::make_shared<SqliteRefundService>(db, acc);
        auto print_cfg = std::make_shared<SqlitePrintConfigService>(db, acc, tmp_dir.string());

        // 1. Alta de Dueño y login
        check(acc->create_initial_owner("owner", "Dueño Test", "OwnerPass123!", "owner@test.local").is_success(),
              "Crear Dueño inicial");
        check(acc->login("owner", "OwnerPass123!").is_success(), "Login Dueño");

        // 2. Verificar permiso cash.open_drawer: solo Dueño por omisión (Cajero no)
        check(acc->has_permission("cash.open_drawer"), "Dueño debe tener cash.open_drawer por omisión");

        // Crear cajero
        CreateUserDto cashier_in;
        cashier_in.username = "cajero1";
        cashier_in.display_name = "Cajero Uno";
        cashier_in.raw_password = "CashierPass123!";
        cashier_in.email = "cajero1@test.local";
        cashier_in.role_id = "role-cashier";
        check(acc->create_user(cashier_in).is_success(), "Crear cuenta Cajero");

        // 3. Configuración por omisión: cajón apagado y pulso ESC p 0 25 250
        auto cfg0 = print_cfg->get_station_config();
        check(cfg0.is_success(), "Leer configuración inicial");
        check(!cfg0.value().open_cash_drawer_on_cash, "Cajón debe iniciar apagado por omisión");
        check(cfg0.value().cash_drawer_pulse_command == "27 112 0 25 250", "Pulso por omisión ESC p 0 25 250");

        // Validar rechazo de pulso inválido
        PrinterStationConfig bad_cfg = cfg0.value();
        bad_cfg.cash_drawer_pulse_command = "27 999 0";
        auto bad_res = print_cfg->set_station_config(bad_cfg);
        check(!bad_res.is_success() && bad_res.error_code() == ErrorCode::InvalidInput,
              "Pulso con byte > 255 debe rechazarse con InvalidInput");

        bad_cfg.cash_drawer_pulse_command = "";
        // Cadena vacía normaliza al valor por omisión, mientras que basura alfabética falla
        bad_cfg.cash_drawer_pulse_command = "ESC p";
        check(!print_cfg->set_station_config(bad_cfg).is_success(), "Pulso no numérico debe rechazarse");

        // Guardar con cajón encendido (impresora ficticia para nunca tocar hardware real durante CTest)
        PrinterStationConfig on_cfg = cfg0.value();
        on_cfg.printer_name = "__NONEXISTENT_TEST_PRINTER_T20__";
        on_cfg.open_cash_drawer_on_cash = true;
        on_cfg.cash_drawer_pulse_command = "27 112 0 25 250";
        check(print_cfg->set_station_config(on_cfg).is_success(), "Guardar config con cajón encendido");

        auto print_cfg_reloaded = std::make_shared<SqlitePrintConfigService>(db, acc, tmp_dir.string());
        auto cfg1 = print_cfg_reloaded->get_station_config();
        check(cfg1.is_success() && cfg1.value().open_cash_drawer_on_cash,
              "open_cash_drawer_on_cash debe persistir al recargar");

        // 4. Sembrar producto y abrir turno del Dueño
        CreateProductDto prod_in;
        prod_in.sku = "SKU-DRW-1";
        prod_in.barcode = "7501234567890";
        prod_in.name = "Café Americano";
        prod_in.category = "Bebidas";
        prod_in.price = Money::from_major_minor(30, 0);
        prod_in.is_prepared = true;
        auto prod_res = cat->create_product(prod_in);
        check(prod_res.is_success(), "Crear producto para prueba");

        auto sh1 = shift->open_shift("reg-01", Money::from_major_minor(500, 0));
        check(sh1.is_success(), "Abrir turno Dueño: " + sh1.error_message());
        if (!sh1.is_success()) return 1;

        // Venta en EFECTIVO
        check(cart->add_item(prod_res.value().id, 2, "").is_success(), "Agregar al carrito (efectivo)");
        auto sale_cash = sale->confirm_sale(PaymentMethod::Efectivo, Money::from_major_minor(100, 0), "k-cash-1");
        check(sale_cash.is_success(), "Confirmar venta en efectivo: " + sale_cash.error_message());
        if (!sale_cash.is_success()) return 1;
        const std::string folio_cash = sale_cash.value().folio;

        // Venta en TARJETA
        check(cart->add_item(prod_res.value().id, 1, "").is_success(), "Agregar al carrito (tarjeta)");
        auto sale_card = sale->confirm_sale(PaymentMethod::Tarjeta, Money::zero(), "k-card-1");
        check(sale_card.is_success(), "Confirmar venta con tarjeta: " + sale_card.error_message());
        if (!sale_card.is_success()) return 1;
        const std::string folio_card = sale_card.value().folio;

        // Venta vencida (> 2 minutos)
        check(cart->add_item(prod_res.value().id, 1, "").is_success(), "Agregar al carrito (vencida)");
        auto sale_old = sale->confirm_sale(PaymentMethod::Efectivo, Money::from_major_minor(50, 0), "k-old-1");
        check(sale_old.is_success(), "Confirmar venta para envejecer: " + sale_old.error_message());
        if (!sale_old.is_success()) return 1;
        const std::string folio_old = sale_old.value().folio;
        {
            const auto old_tp = std::chrono::system_clock::now() - std::chrono::minutes(5);
            const std::string old_ts = app::domain::timestamp_from(old_tp).local;
            auto prep = db.prepare("UPDATE sales SET created_at = ? WHERE folio = ?;");
            check(prep.is_success(), "Preparar UPDATE de venta vencida");
            auto st = std::move(prep.value());
            st.bind_text(1, old_ts);
            st.bind_text(2, folio_old);
            check(st.step().is_success(), "Envejecer venta 5 minutos");
        }

        // Reembolso en EFECTIVO de la venta folio_cash (1 pieza)
        auto detail_res = refund->get_sale_for_refund(folio_cash);
        check(detail_res.is_success() && !detail_res.value().lines.empty(), "Consultar detalle para reembolso");
        RefundRequestDto ref_req;
        ref_req.folio = folio_cash;
        ref_req.reason = "Error de captura";
        ref_req.idempotency_key = "k-ref-1";
        ref_req.lines.push_back(RefundLineRequestDto{detail_res.value().lines[0].sale_item_id, 1, false});
        auto ref_res = refund->refund_sale(ref_req);
        check(ref_res.is_success(), "Confirmar reembolso en efectivo");
        const std::string folio_refund = ref_res.value().refund_folio;

        // 5. Probar rechazos de open_cash_drawer en servicio (no deben enviar bytes ni aunque no exista gancho)
        // 5a. Folio inexistente
        auto r_notfound = print_cfg->open_cash_drawer(CashDrawerTrigger::Sale, "V-NO-EXISTE");
        check(!r_notfound.is_success() && r_notfound.error_code() == ErrorCode::NotFound,
              "Folio inexistente debe dar NotFound");

        // 5b. Pagado con tarjeta
        auto r_card = print_cfg->open_cash_drawer(CashDrawerTrigger::Sale, folio_card);
        check(!r_card.is_success() && r_card.error_code() == ErrorCode::InvalidInput,
              "Venta con tarjeta debe dar InvalidInput");

        // 5c. Venta vencida (> 2 minutos)
        auto r_old = print_cfg->open_cash_drawer(CashDrawerTrigger::Sale, folio_old);
        check(!r_old.is_success() && r_old.error_code() == ErrorCode::InvalidInput,
              "Venta vencida (>2 min) debe dar InvalidInput");

        // 5d. Folio de reembolso inexistente
        auto r_ref_nf = print_cfg->open_cash_drawer(CashDrawerTrigger::Refund, "R-NO-EXISTE");
        check(!r_ref_nf.is_success() && r_ref_nf.error_code() == ErrorCode::NotFound,
              "Reembolso inexistente debe dar NotFound");

        // Verificar que todos los rechazos quedaron en bitácora con estado=rechazado
        check(count_drawer_audits(db, "estado=rechazado") >= 4,
              "Los 4 rechazos anteriores deben quedar en bitácora con estado=rechazado");

        // 6. Probar rechazo por otro turno y por permiso manual sin cash.open_drawer (sesión Cajero)
        check(acc->login("cajero1", "CashierPass123!").is_success(), "Login Cajero");
        check(!acc->has_permission("cash.open_drawer"), "Cajero NO debe tener cash.open_drawer por omisión");

        auto r_manual_denied = print_cfg->open_cash_drawer(CashDrawerTrigger::Manual);
        check(!r_manual_denied.is_success() && r_manual_denied.error_code() == ErrorCode::Forbidden,
              "Cajero sin permiso no puede abrir cajón manual (Forbidden)");

        auto r_other_shift = print_cfg->open_cash_drawer(CashDrawerTrigger::Sale, folio_cash);
        check(!r_other_shift.is_success() && r_other_shift.error_code() == ErrorCode::Forbidden,
              "Folio de otro turno (turno del Dueño, sesión Cajero) debe dar Forbidden");

        // Volver a sesión Dueño
        check(acc->login("owner", "OwnerPass123!").is_success(), "Re-login Dueño");

#ifdef CAFETERIA_TEST_HOOKS
        // 7. Con CAFETERIA_TEST_HOOKS: comprobar bytes exactos y rechazo por folio repetido (Conflict)
        set_env_var("CAFETERIA_TEST_DRAWER_FAIL", "");
        set_env_var("CAFETERIA_TEST_DRAWER_OUT", out_bytes_path.string());

        auto r_sale_ok = print_cfg->open_cash_drawer(CashDrawerTrigger::Sale, folio_cash);
        check(r_sale_ok.is_success(), "Apertura por venta en efectivo válida debe triunfar");

        auto bytes = read_file_bytes(out_bytes_path);
        const std::vector<std::uint8_t> expected{27, 112, 0, 25, 250};
        check(bytes == expected, "Bytes escritos deben ser exactamente 27 112 0 25 250");

        // Repetir el mismo folio de venta -> Conflict y sin bytes adicionales
        auto r_sale_dup = print_cfg->open_cash_drawer(CashDrawerTrigger::Sale, folio_cash);
        check(!r_sale_dup.is_success() && r_sale_dup.error_code() == ErrorCode::Conflict,
              "Segundo intento con el mismo folio de venta debe dar Conflict");
        check(read_file_bytes(out_bytes_path).size() == 5,
              "El segundo intento rechazado no debe escribir bytes");

        // Reembolso en efectivo válido -> escribe 5 bytes más, y segundo intento da Conflict
        auto r_ref_ok = print_cfg->open_cash_drawer(CashDrawerTrigger::Refund, folio_refund);
        check(r_ref_ok.is_success(), "Apertura por reembolso en efectivo válido debe triunfar");
        check(read_file_bytes(out_bytes_path).size() == 10,
              "Reembolso válido debe escribir 5 bytes adicionales");
        auto r_ref_dup = print_cfg->open_cash_drawer(CashDrawerTrigger::Refund, folio_refund);
        check(!r_ref_dup.is_success() && r_ref_dup.error_code() == ErrorCode::Conflict,
              "Segundo intento con el mismo folio de reembolso debe dar Conflict");

        // Apertura manual con Dueño -> éxito
        auto r_manual_ok = print_cfg->open_cash_drawer(CashDrawerTrigger::Manual);
        check(r_manual_ok.is_success(), "Apertura manual con Dueño debe triunfar");
        check(read_file_bytes(out_bytes_path).size() == 15,
              "Apertura manual debe escribir 5 bytes adicionales");

        // Fallo simulado -> StorageFailure y bitácora con estado=falló
        set_env_var("CAFETERIA_TEST_DRAWER_FAIL", "1");
        auto r_fail = print_cfg->open_cash_drawer(CashDrawerTrigger::Manual);
        check(!r_fail.is_success() && r_fail.error_code() == ErrorCode::StorageFailure,
              "Fallo simulado debe devolver StorageFailure");
        check(count_drawer_audits(db, "estado=falló") >= 1,
              "Fallo simulado debe registrarse en bitácora con estado=falló");

        set_env_var("CAFETERIA_TEST_DRAWER_FAIL", "");
        set_env_var("CAFETERIA_TEST_DRAWER_OUT", "");
#else
        // En builds normales sin hooks: verificar que un segundo intento sobre folio_cash también se rechaza con Conflict
        // aunque el primer intento falle al no haber impresora física configurada (el registro de folio es único).
        auto r_first = print_cfg->open_cash_drawer(CashDrawerTrigger::Sale, folio_cash);
        (void)r_first;
        auto r_second = print_cfg->open_cash_drawer(CashDrawerTrigger::Sale, folio_cash);
        check(!r_second.is_success() && r_second.error_code() == ErrorCode::Conflict,
              "Segundo intento con el mismo folio de venta debe dar Conflict incluso sin hooks");

        auto r_ref_first = print_cfg->open_cash_drawer(CashDrawerTrigger::Refund, folio_refund);
        (void)r_ref_first;
        auto r_ref_second = print_cfg->open_cash_drawer(CashDrawerTrigger::Refund, folio_refund);
        check(!r_ref_second.is_success() && r_ref_second.error_code() == ErrorCode::Conflict,
              "Segundo intento con el mismo folio de reembolso debe dar Conflict incluso sin hooks");
#endif

        // 8. Con cajón apagado, Sale/Refund devuelven ok sin error ni rechazo
        on_cfg.open_cash_drawer_on_cash = false;
        check(print_cfg->set_station_config(on_cfg).is_success(), "Apagar cajón en configuración");
        check(print_cfg->open_cash_drawer(CashDrawerTrigger::Sale, "V-APAGADO").is_success(),
              "Con cajón apagado, Sale devuelve ok sin enviar ni fallar");
        check(print_cfg->open_cash_drawer(CashDrawerTrigger::Refund, "R-APAGADO").is_success(),
              "Con cajón apagado, Refund devuelve ok sin enviar ni fallar");
    }

    fs::remove_all(tmp_dir, ec);
    if (g_failures > 0) {
        std::cerr << "DrawerServiceTest FALLÓ con " << g_failures << " errores.\n";
        return 1;
    }
    std::cout << "[OK] DrawerServiceTest superado.\n";
    return 0;
}
