// Pruebas B21: descuento manual autorizado en el cobro. Sin GUI, sin red y sin escribir ningún .exe.
// Uso: test_b21 domain | test_b21 auth | test_b21 sale
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <random>
#include <sstream>
#include <string>
#include <vector>
#include "app/domain/manual_discount.hpp"
#include "app/storage/migration_runner.hpp"
#include "app/storage/sqlite_database.hpp"
#include "app/services/sqlite_account_service.hpp"
#include "app/services/sqlite_cart_service.hpp"
#include "app/services/sqlite_catalog_service.hpp"
#include "app/services/sqlite_inventory_service.hpp"
#include "app/services/sqlite_payment_settings_service.hpp"
#include "app/services/sqlite_promotion_service.hpp"
#include "app/services/sqlite_refund_service.hpp"
#include "app/services/sqlite_report_service.hpp"
#include "app/services/sqlite_sale_service.hpp"
#include "app/services/sqlite_shift_service.hpp"

#define TEST_CHECK(condition, message) \
    do { \
        if (!(condition)) { \
            std::cerr << "\n[FALLO DE PRUEBA B21] " << (message) \
                      << "\n  Condicion: " << #condition \
                      << "\n  Archivo:   " << __FILE__ \
                      << "\n  Linea:     " << __LINE__ << "\n" << std::endl; \
            std::exit(1); \
        } \
    } while (0)

using namespace app::storage;
using namespace app::services;
using namespace app::contracts;
namespace fs = std::filesystem;
namespace domain = app::domain;

namespace {

const char* kOwnerPwd = "Clave-Prueba-Dueno-1";
const char* kCashierPwd = "Clave-Cajero-1";
const std::string kRemoved = "El descuento autorizado se quitó porque cambió el pedido. Vuelve a aplicarlo.";

bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

// ---------------------------------------------------------------------------------------------------- dominio
void test_domain() {
    using domain::distribute_discount;
    TEST_CHECK(domain::manual_percent_amount(11050, 1250) == 1381, "12.5 % de $110.50 = $13.81 (mitad arriba)");
    TEST_CHECK(domain::manual_percent_amount(50, 100) == 1, "1 % de $0.50 = 0.5 centavos -> 1");
    TEST_CHECK(domain::manual_percent_amount(49, 100) == 0, "1 % de $0.49 -> 0");
    TEST_CHECK(domain::manual_percent_amount(10000, 10000) == 10000, "100 %");
    TEST_CHECK(domain::manual_percent_amount(INT64_C(9000000000000000), 10000) == INT64_C(9000000000000000), "Sin desbordar");
    // Ejemplo del plan
    TEST_CHECK((distribute_discount({7000, 1850, 2200}, 1000) == std::vector<std::int64_t>{633, 167, 200}), "Reparto del ejemplo");
    // Residuo a la última con neto, y lo que no le quepa a la anterior
    const auto tiny = distribute_discount({100, 100, 100, 1}, 150);
    TEST_CHECK((tiny == std::vector<std::int64_t>{49, 49, 51, 1}), "Residuo que pasa a la línea anterior");
    TEST_CHECK((distribute_discount({500, 0, 300, 0}, 800) == std::vector<std::int64_t>{500, 0, 300, 0}), "100 % con líneas en cero");
    TEST_CHECK((distribute_discount({100, 200}, 0) == std::vector<std::int64_t>{0, 0}), "Sin descuento");
    std::mt19937_64 gen(21);
    for (int round = 0; round < 2000; ++round) {
        std::vector<std::int64_t> nets(1 + gen() % 6);
        std::int64_t total = 0;
        for (auto& n : nets) { n = static_cast<std::int64_t>(gen() % (round % 2 ? 5 : 100000)); total += n; }
        const std::int64_t d = total ? static_cast<std::int64_t>(gen() % (total + 1)) : 0;
        const auto shares = distribute_discount(nets, d);
        std::int64_t sum = 0;
        for (std::size_t i = 0; i < nets.size(); ++i) {
            TEST_CHECK(shares[i] >= 0 && shares[i] <= nets[i], "Ninguna línea queda negativa ni recibe de más");
            sum += shares[i];
        }
        TEST_CHECK(sum == d, "La suma de las partes es el descuento");
    }
    std::int64_t v = 0;
    TEST_CHECK(domain::parse_percent_hundredths("10", v) && v == 1000, "10");
    TEST_CHECK(domain::parse_percent_hundredths("12.5", v) && v == 1250, "12.5");
    TEST_CHECK(domain::parse_percent_hundredths("0,01", v) && v == 1, "0,01");
    TEST_CHECK(domain::parse_percent_hundredths(" 100 % ", v) && v == 10000, "100 %");
    for (const char* bad : {"", "0", "0.00", "100.01", "101", "1.234", "-1", "abc", "1.2.3", "5.", "1000"}) {
        TEST_CHECK(!domain::parse_percent_hundredths(bad, v), std::string("Porcentaje inválido: ") + bad);
    }
    std::cout << "ManualDiscountDomainTest correcto." << std::endl;
}

// ---------------------------------------------------------------------------------------------------- entorno
struct Env {
    fs::path root;
    SqliteDatabase db;
    std::shared_ptr<SqliteAccountService> account;
    std::shared_ptr<SqliteCatalogService> catalog;
    std::shared_ptr<SqliteInventoryService> inventory;
    std::shared_ptr<SqliteShiftService> shift;
    std::shared_ptr<SqliteCartService> cart;
    std::shared_ptr<SqliteSaleService> sale;
    std::shared_ptr<SqliteReportService> report;
    std::shared_ptr<SqlitePromotionService> promo;
    std::shared_ptr<SqliteRefundService> refund;
    std::shared_ptr<SqlitePaymentSettingsService> settings;
    std::chrono::system_clock::time_point now = std::chrono::system_clock::now();
    std::string cafe, pan, refresco, owner_id;
    int seq{0};

    Env() {
        std::random_device rd;
        std::mt19937_64 gen(rd());
        root = fs::temp_directory_path() / fs::u8path("itch_b21_" + std::to_string(gen()));
        fs::create_directories(root);
        TEST_CHECK(db.open(root / "cafeteria.db").is_success(), "Abrir base");
        MigrationRunner runner(db);
        auto m = runner.run_pending_migrations_from_dir(fs::u8path(SOURCE_MIGRATIONS_DIR));
        TEST_CHECK(m.is_success(), "Migraciones: " + m.error_message());
        account = std::make_shared<SqliteAccountService>(db);
        account->configure_login_lockout(LoginLockoutPolicy{}, [this]() { return now; });
        catalog = std::make_shared<SqliteCatalogService>(db, account);
        inventory = std::make_shared<SqliteInventoryService>(db, account);
        shift = std::make_shared<SqliteShiftService>(db, account);
        cart = std::make_shared<SqliteCartService>(db, account, catalog);
        cart->set_discount_authorizer(account);
        sale = std::make_shared<SqliteSaleService>(db, account, cart, shift);
        report = std::make_shared<SqliteReportService>(db, account);
        promo = std::make_shared<SqlitePromotionService>(db, account, catalog);
        refund = std::make_shared<SqliteRefundService>(db, account);
        settings = std::make_shared<SqlitePaymentSettingsService>(db, account);
        TEST_CHECK(account->create_initial_owner("dueno_b21", "Dueño B21", kOwnerPwd, "dueno@cafeteria-itch.edu.mx").is_success(), "Alta del Dueño");
        for (const char* u : {"cajero_b21", "cajero2_b21"}) {
            CreateUserDto c{u, std::string("Cajero ") + u, kCashierPwd, "role-cashier", std::string(u) + "@cafeteria-itch.edu.mx"};
            TEST_CHECK(account->create_user(c).is_success(), "Alta de cajero");
        }
        login("dueno_b21", kOwnerPwd);
        owner_id = account->current_user().value().id;
        cafe = product("Café", 3500);
        pan = product("Pan", 1850);
        refresco = product("Refresco", 2200);
    }
    ~Env() {
        db.close();
        std::error_code ec;
        fs::remove_all(root, ec);
    }
    void login(const std::string& user, const std::string& pwd) {
        account->logout();
        auto r = account->login(user, pwd);
        TEST_CHECK(r.is_success(), "Login " + user + ": " + r.error_message());
    }
    void owner() { login("dueno_b21", kOwnerPwd); }
    void cashier() { login("cajero_b21", kCashierPwd); }
    std::string product(const std::string& name, std::int64_t price) {
        CreateProductDto p;
        p.sku = "B21-" + std::to_string(++seq); p.name = name; p.category = "Pruebas"; p.price = Money::from_cents(price); p.track_stock = false;
        auto r = catalog->create_product(p);
        TEST_CHECK(r.is_success(), "Producto: " + r.error_message());
        return r.value().id;
    }
    void open_shift() { TEST_CHECK(shift->open_shift("reg-01", Money::from_cents(50000)).is_success(), "Abrir turno"); }
    void exec(const std::string& sql) {
        auto r = db.execute(sql);
        TEST_CHECK(r.is_success(), "SQL: " + sql + " -> " + r.error_message());
    }
    std::int64_t num(const std::string& sql) {
        auto prep = db.prepare(sql);
        TEST_CHECK(prep.is_success(), "Preparar: " + sql);
        auto st = std::move(prep.value());
        auto step = st.step();
        TEST_CHECK(step.is_success() && step.value(), "Sin fila: " + sql);
        return st.get_int64(0);
    }
    std::string text(const std::string& sql) {
        auto prep = db.prepare(sql);
        TEST_CHECK(prep.is_success(), "Preparar: " + sql);
        auto st = std::move(prep.value());
        auto step = st.step();
        TEST_CHECK(step.is_success(), "Paso: " + sql);
        return step.value() && !st.is_null(0) ? st.get_text(0) : "";
    }
    CartSummaryDto add(const std::string& product_id, std::int64_t qty = 1) {
        auto r = cart->add_item(product_id, qty, "");
        TEST_CHECK(r.is_success(), "Agregar: " + r.error_message());
        return r.value();
    }
    CartSummaryDto current() {
        auto r = cart->get_cart();
        TEST_CHECK(r.is_success(), "Carrito: " + r.error_message());
        return r.value();
    }
    Result<CartSummaryDto> discount(ManualDiscountKind kind, std::int64_t value, const std::string& reason = "Cliente frecuente",
                                    const std::string& user = "", const std::string& pwd = "") {
        return cart->set_manual_discount(ManualDiscountRequestDto{kind, value, reason, user, pwd});
    }
    CartSummaryDto must_discount(ManualDiscountKind kind, std::int64_t value, const std::string& user = "", const std::string& pwd = "") {
        auto r = discount(kind, value, "Cliente frecuente", user, pwd);
        TEST_CHECK(r.is_success(), "Descuento: " + r.error_message());
        return r.value();
    }
    std::int64_t audits(const std::string& type) { return num("SELECT COUNT(*) FROM audit_events WHERE event_type='" + type + "'"); }
    std::string last_audit(const std::string& type) {
        return text("SELECT details FROM audit_events WHERE event_type='" + type + "' ORDER BY rowid DESC LIMIT 1");
    }
};

// ---------------------------------------------------------------------------------------------------- permiso y autorización
void test_auth() {
    Env e;
    TEST_CHECK(e.num("SELECT COUNT(*) FROM role_permissions WHERE permission_id='pos.manual_discount'") == 1
                   && e.num("SELECT COUNT(*) FROM role_permissions WHERE permission_id='pos.manual_discount' AND role_id='role-owner'") == 1,
               "Solo el Dueño tiene pos.manual_discount por omisión");
    e.owner();
    e.open_shift();
    // Reglas de la solicitud
    TEST_CHECK(!e.discount(ManualDiscountKind::Amount, 100).is_success(), "Carrito vacío");
    e.add(e.cafe);
    for (const std::string& reason : {std::string(""), std::string("ab"), std::string("   a   "), std::string(201, 'x'), std::string("linea\x01")}) {
        TEST_CHECK(e.discount(ManualDiscountKind::Amount, 100, reason).error_code() == ErrorCode::InvalidInput, "Motivo inválido");
    }
    TEST_CHECK(e.discount(ManualDiscountKind::Amount, 100, std::string(200, 'x')).is_success(), "200 caracteres");
    std::string accents;
    for (int i = 0; i < 200; ++i) accents += "\xC3\xA1";
    TEST_CHECK(e.discount(ManualDiscountKind::Amount, 100, accents).is_success(), "200 caracteres con tilde (400 bytes)");
    for (std::int64_t bad : {std::int64_t(0), std::int64_t(-1), std::int64_t(3501)}) {
        TEST_CHECK(!e.discount(ManualDiscountKind::Amount, bad).is_success(), "Monto inválido");
    }
    for (std::int64_t bad : {std::int64_t(0), std::int64_t(10001)}) {
        TEST_CHECK(!e.discount(ManualDiscountKind::Percent, bad).is_success(), "Porcentaje inválido");
    }
    auto preview = e.cart->preview_manual_discount(ManualDiscountKind::Percent, 1000);
    TEST_CHECK(preview.is_success() && preview.value().amount.cents() == 350 && preview.value().net_after.cents() == 3150, "Vista previa");
    // El Dueño aplica directo y el suyo se recalcula sin pedir nada
    auto c = e.must_discount(ManualDiscountKind::Percent, 1000);
    TEST_CHECK(c.has_manual_discount && c.manual_discount.cents() == 350 && c.total.cents() == 3150
                   && c.manual_discount_authorized_by == "Dueño B21", "Aplicado por el Dueño");
    c = e.add(e.pan);
    TEST_CHECK(c.manual_discount.cents() == 535 && c.total.cents() == 5350 - 535 && c.manual_discount_notice.empty(), "Porcentaje propio recalculado");
    auto removed = e.cart->clear_manual_discount();
    TEST_CHECK(removed.is_success() && !removed.value().has_manual_discount && removed.value().total.cents() == 5350, "Quitar sin autorización");
    TEST_CHECK(e.audits("SALE_MANUAL_DISCOUNT_REMOVED") == 1 && has(e.last_audit("SALE_MANUAL_DISCOUNT_REMOVED"), "a mano"), "Bitácora de quitar");
    TEST_CHECK(e.cart->clear_cart().is_success(), "Vaciar");

    // Cajero: sin credenciales y con credenciales
    e.cashier();
    e.add(e.cafe);
    auto no_creds = e.discount(ManualDiscountKind::Amount, 500);
    TEST_CHECK(no_creds.error_code() == ErrorCode::Forbidden && !e.current().has_manual_discount, "Sin autorización no se aplica");
    const auto failed_before = e.audits("SALE_MANUAL_DISCOUNT_AUTH_FAILED");
    auto wrong = e.discount(ManualDiscountKind::Amount, 500, "Cliente", "dueno_b21", "mala-clave-secreta");
    auto ghost = e.discount(ManualDiscountKind::Amount, 500, "Cliente", "no_existe", "mala-clave-secreta");
    TEST_CHECK(wrong.error_code() == ErrorCode::Forbidden && wrong.error_message() == "Usuario o contraseña incorrectos"
                   && ghost.error_message() == wrong.error_message(), "Mismo mensaje exista o no la cuenta: " + ghost.error_message());
    TEST_CHECK(e.audits("SALE_MANUAL_DISCOUNT_AUTH_FAILED") == failed_before + 2, "Cada fallo en bitácora");
    const std::string audit = e.last_audit("SALE_MANUAL_DISCOUNT_AUTH_FAILED");
    TEST_CHECK(has(audit, "cajero_b21") && has(audit, "no_existe"), "Cajero y cuenta intentada: " + audit);
    TEST_CHECK(e.num("SELECT COUNT(*) FROM audit_events WHERE details LIKE '%mala-clave-secreta%'") == 0, "La contraseña nunca se registra");
    TEST_CHECK(e.account->current_user().value().username == "cajero_b21", "La sesión del cajero no cambia");
    // Cuenta correcta sin permiso: se rechaza y no cuenta como fallo
    auto noperm = e.discount(ManualDiscountKind::Amount, 500, "Cliente", "cajero2_b21", kCashierPwd);
    TEST_CHECK(noperm.error_message() == "Esa cuenta no puede autorizar descuentos"
                   && e.num("SELECT COUNT(*) FROM authorization_attempts WHERE login_key='cajero2_b21'") == 0, "Sin permiso: " + noperm.error_message());
    // 5 fallos bloquean la autorización de esa cuenta, sin tocar su inicio de sesión
    for (int i = 0; i < 4; ++i) e.discount(ManualDiscountKind::Amount, 500, "Cliente", "dueno_b21", "otra-mala");
    TEST_CHECK(e.audits("SALE_MANUAL_DISCOUNT_AUTH_LOCKED") == 1 && has(e.last_audit("SALE_MANUAL_DISCOUNT_AUTH_LOCKED"), "dueno_b21"), "Bloqueo en bitácora");
    auto locked = e.discount(ManualDiscountKind::Amount, 500, "Cliente", "dueno_b21", kOwnerPwd);
    TEST_CHECK(locked.error_code() == ErrorCode::Forbidden && has(locked.error_message(), "Demasiados intentos para autorizar"), "Bloqueada aun con la clave correcta: " + locked.error_message());
    TEST_CHECK(e.num("SELECT COUNT(*) FROM login_attempts WHERE login_key='dueno_b21'") == 0, "El contador de inicio de sesión no se toca");
    e.owner();   // el bloqueo de autorización NO impide iniciar sesión
    e.cashier();
    e.now += std::chrono::minutes(6);
    auto ok = e.discount(ManualDiscountKind::Amount, 500, "Cliente", "dueno_b21", kOwnerPwd);
    TEST_CHECK(ok.is_success() && ok.value().manual_discount.cents() == 500 && ok.value().total.cents() == 3000
                   && ok.value().manual_discount_authorized_by == "Dueño B21", "Tras 5 minutos autoriza: " + ok.error_message());
    TEST_CHECK(e.cart->clear_manual_discount().is_success(), "Quitar");
    // El bloqueo de inicio de sesión no se salta por la autorización
    e.account->logout();
    for (int i = 0; i < 5; ++i) e.account->login("dueno_b21", "clave-equivocada");
    TEST_CHECK(!e.account->login("dueno_b21", kOwnerPwd).is_success(), "Inicio de sesión bloqueado");
    e.cashier();
    auto skip = e.discount(ManualDiscountKind::Amount, 500, "Cliente", "dueno_b21", kOwnerPwd);
    TEST_CHECK(!skip.is_success() && skip.error_message() == "Usuario o contraseña incorrectos" && !e.current().has_manual_discount,
               "Una cuenta bloqueada para entrar no autoriza: " + skip.error_message());
    e.now += std::chrono::minutes(6);

    // Carrito que crece con autorización de otra cuenta
    e.must_discount(ManualDiscountKind::Percent, 1000, "dueno_b21", kOwnerPwd);
    const auto removed_before = e.audits("SALE_MANUAL_DISCOUNT_REMOVED");
    auto grown = e.add(e.pan);
    TEST_CHECK(!grown.has_manual_discount && grown.total.cents() == 5350 && grown.manual_discount_notice == kRemoved, "Agregar quita el descuento");
    TEST_CHECK(e.current().manual_discount_notice == kRemoved, "El aviso sigue visible");
    TEST_CHECK(e.audits("SALE_MANUAL_DISCOUNT_REMOVED") == removed_before + 1, "Bitácora al quitarse solo");
    auto again = e.must_discount(ManualDiscountKind::Percent, 1000, "dueno_b21", kOwnerPwd);
    TEST_CHECK(again.manual_discount_notice.empty() && again.manual_discount.cents() == 535, "Volver a aplicar limpia el aviso");
    // Subir cantidad también lo quita
    auto qty = e.cart->update_quantity(again.items[0].line_id, 2);
    TEST_CHECK(qty.is_success() && !qty.value().has_manual_discount && qty.value().manual_discount_notice == kRemoved, "Subir cantidad lo quita");
    // Bajar el neto recalcula el porcentaje
    again = e.must_discount(ManualDiscountKind::Percent, 1000, "dueno_b21", kOwnerPwd);
    auto lower = e.cart->update_quantity(again.items[0].line_id, 1);
    TEST_CHECK(lower.is_success() && lower.value().has_manual_discount && lower.value().manual_discount.cents() == 535, "Bajar recalcula");
    // y volver a subir (respecto de lo último visto) lo quita
    auto raise = e.cart->update_quantity(again.items[0].line_id, 2);
    TEST_CHECK(raise.is_success() && !raise.value().has_manual_discount, "Subir tras bajar también lo quita");
    // Monto fijo mayor que el nuevo neto: aviso y no se cobra
    e.must_discount(ManualDiscountKind::Amount, 8000, "dueno_b21", kOwnerPwd);
    auto smaller = e.cart->update_quantity(again.items[0].line_id, 1);
    TEST_CHECK(smaller.is_success() && smaller.value().has_manual_discount && smaller.value().manual_discount.cents() == 0
                   && smaller.value().total.cents() == 5350 && has(smaller.value().manual_discount_notice, "es mayor que el total"), "Monto que ya no cabe");
    auto reject = e.sale->confirm_sale(PaymentMethod::Efectivo, Money::from_cents(10000), "k-grande");
    TEST_CHECK(!reject.is_success() && has(reject.error_message(), "es mayor que el total ($53.50)"), "Se rechaza al cobrar: " + reject.error_message());
    // Cancelar pedido lo quita
    const auto before_cancel = e.audits("SALE_MANUAL_DISCOUNT_REMOVED");
    TEST_CHECK(e.cart->clear_cart().is_success() && !e.current().has_manual_discount && e.current().manual_discount_notice.empty(), "Cancelar");
    TEST_CHECK(e.audits("SALE_MANUAL_DISCOUNT_REMOVED") == before_cancel + 1, "Bitácora al cancelar");
    // Vaciar el carrito línea por línea también
    auto one = e.add(e.cafe);
    e.must_discount(ManualDiscountKind::Amount, 100, "dueno_b21", kOwnerPwd);
    auto emptied = e.cart->remove_item(one.items[0].line_id);
    TEST_CHECK(emptied.is_success() && !emptied.value().has_manual_discount, "Carrito vacío sin descuento");

    // Un rol propio con el permiso aplica directo
    e.owner();
    auto role = e.account->create_role({"Encargado B21", "Descuentos", {"pos.manual_discount", "pos.sell", "shift.operate"}});
    TEST_CHECK(role.is_success(), "Rol con el permiso");
    TEST_CHECK(e.account->create_user({"encargado_b21", "Encargado", kCashierPwd, role.value().id, "enc@cafeteria-itch.edu.mx"}).is_success(), "Encargado");
    e.login("encargado_b21", kCashierPwd);
    e.add(e.cafe);
    TEST_CHECK(e.discount(ManualDiscountKind::Amount, 100).is_success(), "Aplica directo con el permiso");
    std::cout << "ManualDiscountAuthTest correcto." << std::endl;
}

// ---------------------------------------------------------------------------------------------------- venta, ticket, reembolso, corte y reportes
std::vector<std::string> split_lines(const std::string& text) {
    std::vector<std::string> lines;
    std::istringstream in(text);
    std::string l;
    while (std::getline(in, l)) lines.push_back(l);
    return lines;
}

void test_sale() {
    Env e;
    e.owner();
    CreatePromotionDto promo;
    promo.name = "2x1 Refresco"; promo.kind = "NXM"; promo.buy_qty = 2; promo.pay_qty = 1;
    promo.scope_kind = "PRODUCT"; promo.product_ids = {e.refresco};
    TEST_CHECK(e.promo->create_promotion(promo).is_success(), "Promoción");
    TEST_CHECK(e.settings->set_card_surcharge_config(406, Money::from_cents(400)).is_success(), "Cargo por tarjeta");
    TEST_CHECK(e.account->logout().is_success(), "Salir");
    e.cashier();
    TEST_CHECK(e.shift->open_shift("reg-01", Money::from_cents(50000)).is_success(), "Turno del cajero");

    // Ejemplo del plan: 2 cafés, 1 pan y 2 refrescos (2x1) = 132.50 - 22.00 = 110.50; descuento $10.00
    e.add(e.cafe, 2);
    e.add(e.pan);
    e.add(e.refresco, 2);
    auto cart = e.must_discount(ManualDiscountKind::Amount, 1000, "dueno_b21", kOwnerPwd);
    TEST_CHECK(cart.subtotal.cents() == 13250 && cart.discount.cents() == 2200 && cart.manual_discount.cents() == 1000 && cart.total.cents() == 10050, "Cuenta");
    auto pv = e.sale->preview_checkout(PaymentMethod::Tarjeta);
    TEST_CHECK(pv.is_success() && pv.value().products_total.cents() == 10050 && pv.value().manual_discount.cents() == 1000
                   && pv.value().card_surcharge.cents() == 808 && pv.value().charged_total.cents() == 10858, "Cargo sobre el neto con descuento");
    auto sold = e.sale->confirm_sale(PaymentMethod::Tarjeta, Money::zero(), "k-1");
    TEST_CHECK(sold.is_success() && sold.value().total.cents() == 10858 && sold.value().products_total.cents() == 10050, "Venta: " + sold.error_message());
    const std::string folio = sold.value().folio;
    auto replay = e.sale->confirm_sale(PaymentMethod::Tarjeta, Money::zero(), "k-1");
    TEST_CHECK(replay.is_success() && replay.value().folio == folio && e.num("SELECT COUNT(*) FROM sales") == 1, "Idempotencia");
    TEST_CHECK(e.num("SELECT total_cents FROM sales") == 10050 && e.num("SELECT discount_cents FROM sales") == 3200
                   && e.num("SELECT manual_discount_cents FROM sales") == 1000, "Importes guardados");
    TEST_CHECK(e.text("SELECT manual_discount_kind || '|' || manual_discount_value || '|' || manual_discount_reason || '|' || manual_discount_authorized_name FROM sales")
                   == "AMOUNT|1000|Cliente frecuente|Dueño B21", "Tipo, valor, motivo y autorizador");
    TEST_CHECK(e.text("SELECT manual_discount_applied_by <> manual_discount_authorized_by FROM sales") == "1", "Quién aplicó y quién autorizó");
    TEST_CHECK(e.text("SELECT group_concat(manual_discount_cents, ',') FROM (SELECT manual_discount_cents FROM sale_items ORDER BY rowid)") == "633,167,200", "Reparto por línea");
    TEST_CHECK(e.num("SELECT SUM(subtotal_cents - discount_cents) FROM sale_items") == 10050, "Suma de netos por línea");
    TEST_CHECK(e.num("SELECT amount_cents FROM payment_records") == 10858, "Pago");
    const std::string audit = e.last_audit("SALE_MANUAL_DISCOUNT");
    TEST_CHECK(has(audit, folio) && has(audit, "$10.00") && has(audit, "cajero_b21") && has(audit, "Dueño B21") && has(audit, "Cliente frecuente"), "Bitácora: " + audit);
    TEST_CHECK(has(e.last_audit("SALE_CONFIRMED"), "descuento de $22.00 (2x1 Refresco)"), "SALE_CONFIRMED sigue hablando de promociones");
    TEST_CHECK(!e.current().has_manual_discount, "Tras la venta el carrito no tiene descuento");

    // Ticket
    auto ticket = e.sale->get_ticket(folio);
    TEST_CHECK(ticket.is_success() && ticket.value().discount.cents() == 3200 && ticket.value().manual_discount.cents() == 1000
                   && ticket.value().subtotal.cents() == 13250, "Ticket");
    for (const auto& line : ticket.value().items) TEST_CHECK(line.discount.cents() == (line.product_name == "Refresco" ? 2200 : 0), "En el ticket la línea solo muestra la promoción");
    for (size_t cols : {size_t(32), size_t(42)}) {
        const std::string txt = ticket.value().to_formatted_text(cols);
        for (const auto& l : split_lines(txt)) TEST_CHECK(TicketDto::utf8_column_width(l) <= cols, "Ancho: " + l);
        TEST_CHECK(has(txt, "Descuento autorizado:") && has(txt, "$10.00") && has(txt, "Motivo: Cliente frecuente")
                       && has(txt, "$22.00") && !has(txt, "$32.00"), "Líneas del ticket:\n" + txt);
        TEST_CHECK(txt.find("Descuento autorizado:") < txt.find("TOTAL:"), "Antes del total");
    }
    {
        TicketDto t = ticket.value();
        t.manual_discount_reason = "Reposición por un pedido que salió mal y el cliente esperó demasiado tiempo en la barra";
        const std::string txt = t.to_formatted_text(32);
        for (const auto& l : split_lines(txt)) TEST_CHECK(TicketDto::utf8_column_width(l) <= 32, "Motivo largo envuelto: " + l);
        TEST_CHECK(has(txt, "demasiado") && has(txt, "$10.00"), "Ni el motivo ni el importe se cortan");
    }

    // Reembolso de una pieza (regla de B18 sin cambios): 63.67 / 2 = 31.83 y 31.84
    e.owner();
    auto detail = e.refund->get_sale_for_refund(folio);
    TEST_CHECK(detail.is_success(), "Detalle");
    const std::string cafe_line = detail.value().lines[0].sale_item_id;
    TEST_CHECK(detail.value().lines[0].net_paid.cents() == 6367, "Neto pagado del café");
    RefundRequestDto r1; r1.folio = folio; r1.lines = {{cafe_line, 1, false}}; r1.reason = "Pedido equivocado";
    auto first = e.refund->refund_sale(r1);
    TEST_CHECK(first.is_success() && first.value().amount.cents() == 3183, "Primera pieza: " + first.error_message());
    auto second = e.refund->refund_sale(r1);
    TEST_CHECK(second.is_success() && second.value().amount.cents() == 3184, "Segunda pieza: " + second.error_message());

    // Porcentaje sobre todo y total $0.00 con tarjeta: sin cargo
    e.cashier();
    e.add(e.pan);
    e.must_discount(ManualDiscountKind::Percent, 10000, "dueno_b21", kOwnerPwd);
    auto zero_pv = e.sale->preview_checkout(PaymentMethod::Tarjeta);
    TEST_CHECK(zero_pv.is_success() && zero_pv.value().products_total.cents() == 0 && zero_pv.value().card_surcharge.cents() == 0
                   && zero_pv.value().charged_total.cents() == 0, "Vista previa sin cargo");
    auto zero = e.sale->confirm_sale(PaymentMethod::Tarjeta, Money::zero(), "k-cero");
    TEST_CHECK(zero.is_success() && zero.value().total.cents() == 0 && zero.value().card_surcharge.cents() == 0, "Venta en cero: " + zero.error_message());
    TEST_CHECK(e.num("SELECT card_surcharge_cents + card_surcharge_bp + card_surcharge_fixed_cents + total_cents FROM sales WHERE folio='" + zero.value().folio + "'") == 0, "Sin cargo guardado");

    // El pedido cambia sin que la interfaz vuelva a leer el carrito: el cobro quita el descuento y no vende
    e.add(e.cafe);
    e.must_discount(ManualDiscountKind::Percent, 500, "dueno_b21", kOwnerPwd);
    e.exec("UPDATE cart_items SET quantity = 3");
    const auto sales_before = e.num("SELECT COUNT(*) FROM sales");
    auto changed = e.sale->confirm_sale(PaymentMethod::Efectivo, Money::from_cents(100000), "k-cambio");
    TEST_CHECK(!changed.is_success() && changed.error_message() == kRemoved && e.num("SELECT COUNT(*) FROM sales") == sales_before, "No se cobra: " + changed.error_message());
    TEST_CHECK(!e.current().has_manual_discount && e.current().manual_discount_notice == kRemoved, "Quitado con aviso");
    // Quien autorizó deja de poder (cuenta desactivada) antes de cobrar
    e.owner();
    auto role = e.account->create_role({"Autoriza B21", "Solo autoriza", {"pos.manual_discount"}});
    auto helper = e.account->create_user({"autoriza_b21", "Autoriza", kCashierPwd, role.value().id, "aut@cafeteria-itch.edu.mx"});
    TEST_CHECK(role.is_success() && helper.is_success(), "Autorizador");
    e.cashier();
    e.must_discount(ManualDiscountKind::Amount, 100, "autoriza_b21", kCashierPwd);
    e.owner();
    TEST_CHECK(e.account->deactivate_user(e.text("SELECT id FROM users WHERE username='autoriza_b21'")).is_success(), "Desactivar");
    e.cashier();
    auto gone = e.sale->confirm_sale(PaymentMethod::Efectivo, Money::from_cents(100000), "k-baja");
    TEST_CHECK(!gone.is_success() && has(gone.error_message(), "Quien autorizó el descuento ya no puede"), "Revalidación: " + gone.error_message());
    TEST_CHECK(e.cart->clear_cart().is_success(), "Vaciar");

    // Vence una promoción sin tocar el carrito: el neto sube y se quita el autorizado por otra cuenta
    e.add(e.refresco, 2);
    e.must_discount(ManualDiscountKind::Amount, 100, "dueno_b21", kOwnerPwd);
    e.exec("UPDATE promotions SET is_active = 0");
    auto expired = e.current();
    TEST_CHECK(!expired.has_manual_discount && expired.total.cents() == 4400 && expired.manual_discount_notice == kRemoved,
               "Promoción vencida: " + expired.manual_discount_notice);
    TEST_CHECK(e.cart->clear_cart().is_success(), "Vaciar");
    e.exec("UPDATE promotions SET is_active = 1");

    // Corte y reportes: bruto - descuento = neto = pagos (menos cargos) y la parte autorizada aparte
    e.cashier();
    auto pre = e.shift->preview_closeout();
    TEST_CHECK(pre.is_success(), "Corte: " + pre.error_message());
    const auto& s = pre.value();
    TEST_CHECK(s.gross_sales.cents() == 13250 + 1850 && s.discount_total.cents() == 3200 + 1850 && s.manual_discount_total.cents() == 1000 + 1850
                   && s.net_sales.cents() == 10050 && s.gross_sales.cents() - s.discount_total.cents() == s.net_sales.cents()
                   && s.net_sales.cents() + s.card_surcharges.cents() == s.cash_sales.cents() + s.card_sales.cents() + s.transfer_sales.cents(),
               "Corte cuadrado");
    auto closed = e.shift->close_shift_with_count(s.shift_id, s.expected_cash, "");
    TEST_CHECK(closed.is_success() && closed.value().manual_discount_total.cents() == 2850, "Cierre: " + closed.error_message());
    auto stored = e.shift->get_closeout(s.shift_id);
    TEST_CHECK(stored.is_success() && stored.value().manual_discount_total.cents() == 2850, "Instantánea del corte");

    e.owner();
    const std::string today = e.text("SELECT substr(created_at, 1, 10) FROM sales LIMIT 1");
    auto day = e.report->sales_by_day(today, today);
    auto prod = e.report->sales_by_product(today, today);
    auto cashier = e.report->sales_by_cashier(today, today);
    auto daily = e.report->get_daily_sales_summary(today);
    TEST_CHECK(day.is_success() && prod.is_success() && cashier.is_success() && daily.is_success(), "Reportes");
    for (const SalesTotalsDto* t : {&day.value().totals, &prod.value().totals, &cashier.value().totals}) {
        TEST_CHECK(t->discount.cents() == 5050 && t->manual_discount.cents() == 2850 && t->gross.cents() - t->discount.cents() == t->net.cents()
                       && t->payments_mismatch_cents == 0, "Totales cuadrados");
    }
    TEST_CHECK(day.value().rows.at(0).manual_discount.cents() == 2850 && cashier.value().rows.at(0).manual_discount.cents() == 2850, "Por día y cajero");
    std::int64_t by_product = 0;
    for (const auto& row : prod.value().rows) {
        by_product += row.manual_discount.cents();
        TEST_CHECK(row.gross.cents() - row.discount.cents() == row.net.cents(), "Producto cuadrado");
    }
    TEST_CHECK(by_product == 2850, "Por producto");
    TEST_CHECK(daily.value().manual_discount_amount.cents() == 2850, "Reporte diario");
    for (auto kind : {ReportKind::SalesByDay, ReportKind::SalesByProduct, ReportKind::SalesByCashier}) {
        const fs::path out = e.root / fs::u8path("r" + std::to_string(static_cast<int>(kind)) + ".csv");
        auto exported = e.report->export_report_csv(kind, today, today, out.u8string());
        TEST_CHECK(exported.is_success(), "CSV: " + exported.error_message());
        std::ifstream in(out, std::ios::binary);
        std::string header;
        std::getline(in, header);
        while (!header.empty() && (header.back() == '\r' || header.back() == '\n')) header.pop_back();
        // B22: en el CSV por día, las columnas de impuestos van después; en los demás sigue siendo la última.
        const std::string tail = kind == ReportKind::SalesByDay
            ? "Descuento autorizado,Base sin impuesto,Impuesto incluido,Neto sin desglose,Base del cargo por tarjeta,Impuesto del cargo por tarjeta"
            : "Descuento autorizado";
        TEST_CHECK(header.size() >= tail.size() && header.find(tail) != std::string::npos && header.find(tail) + tail.size() >= header.size() - 1,
                   "La columna nueva va al final: " + header);
    }
    std::cout << "ManualDiscountSaleTest correcto." << std::endl;
}

} // namespace

int main(int argc, char** argv) {
    const std::string which = argc > 1 ? argv[1] : "all";
    if (which == "domain" || which == "all") test_domain();
    if (which == "auth" || which == "all") test_auth();
    if (which == "sale" || which == "all") test_sale();
    std::cout << "[OK] Prueba B21: " << which << std::endl;
    return 0;
}
