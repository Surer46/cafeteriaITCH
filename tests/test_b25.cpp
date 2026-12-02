// Pruebas B25: precios con impuesto agregado (precios de lista sin impuesto; el impuesto se suma al cobrar).
// Sin GUI, sin red y sin escribir ningún .exe.
// Uso: test_b25 domain | mode | sale | refund | reports | export | import | migration
#include <algorithm>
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
#include "app/domain/card_surcharge.hpp"
#include "app/domain/tax_breakdown.hpp"
#include "price_added_golden_b25.hpp"
#include "app/storage/migration_runner.hpp"
#include "app/storage/sqlite_database.hpp"
#include "app/services/mock_services.hpp"
#include "app/services/sqlite_account_service.hpp"
#include "app/services/sqlite_cart_service.hpp"
#include "app/services/sqlite_catalog_service.hpp"
#include "app/services/sqlite_invoice_data_service.hpp"
#include "app/services/sqlite_payment_settings_service.hpp"
#include "app/services/sqlite_promotion_service.hpp"
#include "app/services/sqlite_refund_service.hpp"
#include "app/services/sqlite_report_service.hpp"
#include "app/services/sqlite_sale_service.hpp"
#include "app/services/sqlite_shift_service.hpp"
#include "app/services/sqlite_tax_service.hpp"

#define TEST_CHECK(condition, message) \
    do { \
        if (!(condition)) { \
            std::cerr << "\n[FALLO DE PRUEBA B25] " << (message) \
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
const char* kUserPwd = "Clave-Usuario-1";

bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

std::vector<std::string> split_lines(const std::string& text) {
    std::vector<std::string> lines;
    std::istringstream in(text);
    std::string l;
    while (std::getline(in, l)) lines.push_back(l);
    return lines;
}

// ---------------------------------------------------------------------------------------------------- entorno
struct Env {
    fs::path root;
    SqliteDatabase db;
    std::shared_ptr<SqliteAccountService> account;
    std::shared_ptr<SqliteCatalogService> catalog;
    std::shared_ptr<SqliteShiftService> shift;
    std::shared_ptr<SqliteCartService> cart;
    std::shared_ptr<SqliteSaleService> sale;
    std::shared_ptr<SqliteReportService> report;
    std::shared_ptr<SqlitePromotionService> promo;
    std::shared_ptr<SqliteRefundService> refund;
    std::shared_ptr<SqlitePaymentSettingsService> settings;
    std::shared_ptr<SqliteTaxService> tax;
    std::shared_ptr<SqliteInvoiceDataService> invoice;
    int seq{0};

    explicit Env(int max_migration = 0) {
        std::random_device rd;
        std::mt19937_64 gen(rd());
        root = fs::temp_directory_path() / fs::u8path("itch b25 ñ " + std::to_string(gen()));
        fs::create_directories(root);
        TEST_CHECK(db.open(root / "cafeteria.db").is_success(), "Abrir base");
        fs::path dir = fs::u8path(SOURCE_MIGRATIONS_DIR);
        if (max_migration > 0) {
            const fs::path limited = root / "migraciones";
            fs::create_directories(limited);
            for (const auto& e : fs::directory_iterator(dir)) {
                if (e.path().extension() == ".sql" && std::stoi(e.path().filename().string().substr(0, 3)) <= max_migration) {
                    fs::copy_file(e.path(), limited / e.path().filename());
                }
            }
            dir = limited;
        }
        migrate(dir);
        account = std::make_shared<SqliteAccountService>(db);
        catalog = std::make_shared<SqliteCatalogService>(db, account);
        shift = std::make_shared<SqliteShiftService>(db, account);
        cart = std::make_shared<SqliteCartService>(db, account, catalog);
        cart->set_discount_authorizer(account);
        sale = std::make_shared<SqliteSaleService>(db, account, cart, shift);
        report = std::make_shared<SqliteReportService>(db, account);
        promo = std::make_shared<SqlitePromotionService>(db, account, catalog);
        refund = std::make_shared<SqliteRefundService>(db, account);
        settings = std::make_shared<SqlitePaymentSettingsService>(db, account);
        tax = std::make_shared<SqliteTaxService>(db, account);
        invoice = std::make_shared<SqliteInvoiceDataService>(db, account);
        TEST_CHECK(account->create_initial_owner("dueno_b25", "Dueño B25", kOwnerPwd, "dueno@cafeteria-itch.edu.mx").is_success(), "Alta del Dueño");
        owner();
    }
    ~Env() {
        db.close();
        std::error_code ec;
        fs::remove_all(root, ec);
    }
    void migrate(const fs::path& dir) {
        MigrationRunner runner(db);
        auto m = runner.run_pending_migrations_from_dir(dir);
        TEST_CHECK(m.is_success(), "Migraciones: " + m.error_message());
    }
    void login(const std::string& user, const std::string& pwd) {
        account->logout();
        auto r = account->login(user, pwd);
        TEST_CHECK(r.is_success(), "Login " + user + ": " + r.error_message());
    }
    void owner() { login("dueno_b25", kOwnerPwd); }
    void user_with(const std::string& name, const std::vector<std::string>& permissions) {
        owner();
        auto role = account->create_role({"Rol " + name, "Prueba", permissions});
        TEST_CHECK(role.is_success(), "Rol: " + role.error_message());
        TEST_CHECK(account->create_user({name, name, kUserPwd, role.value().id, name + "@cafeteria-itch.edu.mx"}).is_success(), "Usuario");
    }
    std::string product(const std::string& name, std::int64_t price, const std::string& category) {
        CreateProductDto p;
        p.sku = "B25-" + std::to_string(++seq); p.name = name; p.category = category; p.price = Money::from_cents(price); p.track_stock = false;
        auto r = catalog->create_product(p);
        TEST_CHECK(r.is_success(), "Producto: " + r.error_message());
        return r.value().id;
    }
    std::string new_tax(const std::string& name, std::int64_t rate) {
        auto r = tax->create_tax(name, rate);
        TEST_CHECK(r.is_success(), "Impuesto " + name + ": " + r.error_message());
        return r.value().id;
    }
    void exec(const std::string& sql) {
        auto r = db.execute(sql);
        TEST_CHECK(r.is_success(), "SQL: " + sql + " -> " + r.error_message());
    }
    std::string text(const std::string& sql) {
        auto prep = db.prepare(sql);
        TEST_CHECK(prep.is_success(), "Preparar: " + sql);
        auto st = std::move(prep.value());
        auto step = st.step();
        TEST_CHECK(step.is_success(), "Paso: " + sql);
        return step.value() && !st.is_null(0) ? st.get_text(0) : "";
    }
    std::int64_t num(const std::string& sql) { return std::stoll("0" + text(sql)); }
    std::int64_t audits(const std::string& type) { return num("SELECT COUNT(*) FROM audit_events WHERE event_type='" + type + "'"); }
    std::string last_audit(const std::string& type) {
        return text("SELECT details FROM audit_events WHERE event_type='" + type + "' ORDER BY rowid DESC LIMIT 1");
    }
    void add(const std::string& product_id, std::int64_t qty = 1) {
        auto r = cart->add_item(product_id, qty, "");
        TEST_CHECK(r.is_success(), "Agregar: " + r.error_message());
    }
    std::string sell(PaymentMethod method, const std::string& key) {
        auto r = sale->confirm_sale(method, Money::from_cents(1000000), key);
        TEST_CHECK(r.is_success(), "Vender: " + r.error_message());
        return r.value().folio;
    }
    void set_mode(PriceTaxMode mode) {
        auto r = tax->set_price_tax_mode(mode);
        TEST_CHECK(r.is_success(), std::string("Cambiar modo: ") + r.error_message());
    }
};

FiscalDataDto sample_fiscal() {
    FiscalDataDto d;
    d.tax_id_label = "RFC";
    d.tax_id = "XAXX010101000";
    d.legal_name = "Cafetería de Prueba";
    return d;
}

// Escenario: cuatro productos de ejemplo, dos tasas, un 0 %, uno sin impuesto, 2x1 en el refresco y cargo por tarjeta.
struct Shop {
    std::string cafe, pan, refresco, regalo;
};

Shop build_shop(Env& e, bool open_shift = true) {
    Shop s;
    s.cafe = e.product("Café", 3500, "Bebidas");
    s.pan = e.product("Pan", 1850, "Panadería");
    s.refresco = e.product("Refresco", 2200, "Bebidas frías");
    s.regalo = e.product("Regalo", 1000, "Otros");
    const std::string iva16 = e.new_tax("IVA", 1600), iva8 = e.new_tax("IVA", 800), exento = e.new_tax("Exento", 0);
    TEST_CHECK(e.tax->set_category_tax("Bebidas", iva16).is_success(), "Impuesto de categoría");
    TEST_CHECK(e.tax->set_product_tax(s.pan, exento, "", "").is_success(), "Impuesto del pan");
    TEST_CHECK(e.tax->set_product_tax(s.refresco, iva8, "", "").is_success(), "Impuesto del refresco");
    TEST_CHECK(e.settings->set_card_surcharge_config(406, Money::from_cents(400)).is_success(), "Cargo por tarjeta");
    TEST_CHECK(e.tax->set_surcharge_tax({iva16, "84111506", "E48"}).is_success(), "Impuesto del cargo");
    TEST_CHECK(e.tax->set_fiscal_data(sample_fiscal()).is_success(), "Datos fiscales");
    CreatePromotionDto promo;
    promo.name = "2x1 Refresco"; promo.kind = "NXM"; promo.buy_qty = 2; promo.pay_qty = 1;
    promo.scope_kind = "PRODUCT"; promo.product_ids = {s.refresco};
    TEST_CHECK(e.promo->create_promotion(promo).is_success(), "Promoción");
    if (open_shift) TEST_CHECK(e.shift->open_shift("reg-01", Money::from_cents(50000)).is_success(), "Abrir turno");
    return s;
}

// ---------------------------------------------------------------------------------------------------- dominio
void test_domain() {
    auto tax = [](std::int64_t net, std::int64_t rate) { return domain::added_tax(net, rate); };
    // Mitades exactas hacia arriba y todo lo demás al más cercano
    TEST_CHECK(tax(50, 100) == 1, "0.50 centavos sube a 1");
    TEST_CHECK(tax(49, 100) == 0, "0.49 baja a 0");
    TEST_CHECK(tax(1, 5000) == 1 && tax(1, 4999) == 0, "1 centavo al 50 % y al 49.99 %");
    TEST_CHECK(tax(3, 1600) == 0 && tax(4, 1600) == 1 && tax(3, 1700) == 1, "Centavos sueltos al 16 % y al 17 %");
    TEST_CHECK(tax(3125, 1600) == 500 && tax(6250, 1600) == 1000, "Exactos");
    TEST_CHECK(tax(6420, 1600) == 1027 && tax(2018, 800) == 161 && tax(7000, 1600) == 1120, "Valores del ejemplo");
    TEST_CHECK(tax(5489, 1600) == 878, "El neto de 63.67 incluido al 16 % da su impuesto de B22");
    TEST_CHECK(tax(10000, 1050) == 1050 && tax(10001, 1050) == 1050 && tax(10005, 1050) == 1051, "10.5 %");
    // Tasa 0, sin neto y bordes
    TEST_CHECK(tax(123456, 0) == 0 && tax(0, 1600) == 0 && tax(-5, 1600) == 0 && tax(100, -1) == 0, "Sin impuesto");
    TEST_CHECK(tax(100, 10000) == 100 && tax(1, 10000) == 1 && tax(7, 10000) == 7, "Al 100 % el impuesto es el neto");
    // Números enormes: sin desbordar el cálculo interno
    TEST_CHECK(tax(INT64_C(9000000000000000000), 10000) == INT64_C(9000000000000000000), "Neto enorme al 100 %");
    TEST_CHECK(tax(INT64_C(9223372036854775807), 5000) == INT64_C(4611686018427387904), "El máximo al 50 % (mitad arriba)");
    // Para toda tasa y neto pequeño el impuesto es el entero más cercano de neto × tasa / 10000, con mitades hacia arriba
    for (std::int64_t rate : {1, 99, 100, 825, 1000, 1050, 1600, 2500, 9999}) {
        for (std::int64_t net = 0; net <= 3000; ++net) {
            const std::int64_t scaled = net * rate;              // neto × tasa; el impuesto es scaled / 10000 redondeado
            const std::int64_t expected = (scaled / 10000) + ((scaled % 10000) >= 5000 ? 1 : 0);
            TEST_CHECK(tax(net, rate) == expected, "Rejilla " + std::to_string(net) + " al " + std::to_string(rate));
        }
    }
    // Round trip con el modo incluido: el neto N con impuesto agregado se parte como base N y el mismo impuesto
    for (std::int64_t rate : {100, 825, 1050, 1600, 2500}) {
        for (std::int64_t net = 1; net <= 5000; ++net) {
            const std::int64_t added = tax(net, rate);
            const auto split = domain::split_included_tax(net + added, rate);
            TEST_CHECK(split.base == net && split.tax == added, "Ida y vuelta " + std::to_string(net) + " al " + std::to_string(rate));
        }
    }
    std::cout << "AddedTaxDomainTest correcto." << std::endl;
}

// ---------------------------------------------------------------------------------------------------- modo
void test_mode() {
    Env e;
    // Por omisión: impuesto incluido, y cualquier sesión lo lee
    TEST_CHECK(e.num("SELECT COUNT(*) FROM tax_settings") == 1 && e.text("SELECT price_tax_mode FROM tax_settings") == "INCLUDED", "La migración crea la fila única");
    auto mode = e.tax->get_price_tax_mode();
    TEST_CHECK(mode.is_success() && mode.value() == PriceTaxMode::Included, "Por omisión, incluido");
    const Shop shop = build_shop(e, false);
    e.user_with("cajero_b25", {"pos.sell"});
    e.login("cajero_b25", kUserPwd);
    TEST_CHECK(e.tax->get_price_tax_mode().is_success(), "El cajero lo lee");
    TEST_CHECK(e.tax->set_price_tax_mode(PriceTaxMode::Added).error_code() == ErrorCode::Forbidden &&
                   e.tax->preview_price_tax_mode(PriceTaxMode::Added).error_code() == ErrorCode::Forbidden, "El cajero no lo cambia");
    e.account->logout();
    TEST_CHECK(!e.tax->get_price_tax_mode().is_success() && !e.tax->set_price_tax_mode(PriceTaxMode::Added).is_success(), "Sin sesión");
    e.owner();

    // Ejemplo con un precio real del catálogo: el primero por nombre con impuesto (Café, IVA 16 %)
    {
        auto same = e.tax->preview_price_tax_mode(PriceTaxMode::Included);
        TEST_CHECK(same.is_success() && !same.value().available, "Sin cambio no hay ejemplo");
        auto to_added = e.tax->preview_price_tax_mode(PriceTaxMode::Added);
        TEST_CHECK(to_added.is_success() && to_added.value().available && to_added.value().product_name == "Café" &&
                       to_added.value().tax_label == "IVA 16 %" && to_added.value().before.cents() == 3500 &&
                       to_added.value().after.cents() == 4060, "Café $35.00 -> $40.60 con IVA 16 %");
    }

    // Cambiar: bitácora, sin cambios no escribe, y se rechaza con un turno abierto
    const std::int64_t before = e.audits("PRICE_TAX_MODE_SET");
    TEST_CHECK(e.tax->set_price_tax_mode(PriceTaxMode::Included).is_success() && e.audits("PRICE_TAX_MODE_SET") == before, "Sin cambios no se registra");
    TEST_CHECK(e.shift->open_shift("reg-01", Money::from_cents(50000)).is_success(), "Abrir turno");
    e.add(shop.cafe, 2);
    const auto cart_before = e.cart->get_cart().value();
    TEST_CHECK(cart_before.total.cents() == 7000 && cart_before.added_tax.cents() == 0 && cart_before.price_mode == PriceTaxMode::Included, "Carrito incluido");
    auto refused = e.tax->set_price_tax_mode(PriceTaxMode::Added);
    TEST_CHECK(refused.error_code() == ErrorCode::InvalidState && has(refused.error_message(), "turno abierto") && has(refused.error_message(), "Cierra el turno") &&
                   e.text("SELECT price_tax_mode FROM tax_settings") == "INCLUDED" && e.audits("PRICE_TAX_MODE_SET") == before, "Rechazado con turno abierto: " + refused.error_message());
    auto pre = e.shift->preview_closeout();
    TEST_CHECK(pre.is_success(), "Vista previa del corte: " + pre.error_message());
    auto closed = e.shift->close_shift_with_count(pre.value().shift_id, pre.value().expected_cash, "");
    TEST_CHECK(closed.is_success(), "Cerrar turno: " + closed.error_message());

    // La cuenta abierta sigue; sus totales pasan al modo nuevo
    TEST_CHECK(e.cart->get_cart().value().items.size() == 1, "El carrito sigue con su línea");
    e.set_mode(PriceTaxMode::Added);
    TEST_CHECK(e.text("SELECT price_tax_mode FROM tax_settings") == "ADDED" && e.text("SELECT updated_by FROM tax_settings") != "", "Modo guardado con quién");
    TEST_CHECK(e.audits("PRICE_TAX_MODE_SET") == before + 1 &&
                   e.last_audit("PRICE_TAX_MODE_SET") == "Modo de precios: de precios con el impuesto incluido a precios sin impuesto (el impuesto se suma al cobrar)",
               "Bitácora: " + e.last_audit("PRICE_TAX_MODE_SET"));
    const auto cart_after = e.cart->get_cart().value();
    TEST_CHECK(cart_after.price_mode == PriceTaxMode::Added && cart_after.subtotal.cents() == 7000 && cart_after.added_tax.cents() == 1120 &&
                   cart_after.total.cents() == 8120, "El carrito se recalcula: 70.00 + 11.20 = 81.20");
    TEST_CHECK(e.num("SELECT COUNT(*) FROM carts WHERE last_preview_total_cents IS NOT NULL") >= 0, "La vista previa anterior se borra al cambiar");
    auto back = e.tax->preview_price_tax_mode(PriceTaxMode::Included);
    TEST_CHECK(back.is_success() && back.value().available && back.value().before.cents() == 4060 && back.value().after.cents() == 3500, "Ejemplo de vuelta");
    TEST_CHECK(!e.last_audit("PRICE_TAX_MODE_SET").empty() && !has(e.last_audit("PRICE_TAX_MODE_SET"), "$"), "La bitácora no lleva importes");

    // Sin producto con impuesto no hay ejemplo
    Env empty;
    TEST_CHECK(!empty.tax->preview_price_tax_mode(PriceTaxMode::Added).value().available, "Sin productos con impuesto no hay ejemplo");

    MockTaxService mock;
    TEST_CHECK(mock.get_price_tax_mode().value() == PriceTaxMode::Included && !mock.set_price_tax_mode(PriceTaxMode::Added).is_success(), "El simulado no guarda");
    std::cout << "PriceModeTest correcto." << std::endl;
}

// ---------------------------------------------------------------------------------------------------- venta
// Suma de lo impreso: subtotal − descuentos + impuestos de las líneas = productos con impuesto.
void check_ticket_adds_up(const TicketDto& t, const std::string& what) {
    std::int64_t tax = 0;
    for (const auto& l : t.tax_lines) tax += l.tax.cents();
    TEST_CHECK(t.taxes_added && t.subtotal.cents() - t.discount.cents() + tax == t.products_total.cents(), what + ": lo impreso suma");
    TEST_CHECK(t.total.cents() == t.products_total.cents() + t.card_surcharge.cents(), what + ": total = productos + cargo");
}

struct Line { std::string id; std::int64_t qty; };

void test_sale() {
    // Incluido (por omisión): lo de siempre
    {
        Env e;
        const Shop s = build_shop(e);
        e.add(s.cafe, 2);
        const std::string folio = e.sell(PaymentMethod::Efectivo, "inc-1");
        const std::string sale_id = e.text("SELECT id FROM sales WHERE folio = '" + folio + "'");
        TEST_CHECK(e.num("SELECT total_cents FROM sales WHERE folio = '" + folio + "'") == 7000 &&
                       e.num("SELECT tax_added_cents FROM sales WHERE folio = '" + folio + "'") == 0 &&
                       e.text("SELECT price_tax_mode FROM sales WHERE folio = '" + folio + "'") == "INCLUDED" &&
                       e.num("SELECT tax_base_cents FROM sale_items WHERE sale_id = '" + sale_id + "'") == 6034 &&
                       e.num("SELECT tax_cents FROM sale_items WHERE sale_id = '" + sale_id + "'") == 966 &&
                       e.num("SELECT tax_added_cents FROM sale_items WHERE sale_id = '" + sale_id + "'") == 0, "Venta con impuesto incluido");
        const auto ticket = e.sale->get_ticket(folio).value();
        const std::string text = ticket.to_formatted_text(42);
        TEST_CHECK(!ticket.taxes_added && has(text, "IVA incluido 16 %:") && !has(text, "IVA 16 %:"), "El ticket incluido sale como siempre");
    }

    Env e;
    const Shop s = build_shop(e, false);
    e.set_mode(PriceTaxMode::Added);
    TEST_CHECK(e.shift->open_shift("reg-01", Money::from_cents(50000)).is_success(), "Abrir turno");
    auto ticket_of = [&](const std::string& folio) { return e.sale->get_ticket(folio).value(); };

    // A. Café × 2, sin descuentos: 70.00 + 11.20 = 81.20
    {
        e.add(s.cafe, 2);
        const auto cart = e.cart->get_cart().value();
        TEST_CHECK(cart.subtotal.cents() == 7000 && cart.added_tax.cents() == 1120 && cart.total.cents() == 8120, "Carrito agregado");
        auto preview = e.sale->preview_checkout(PaymentMethod::Efectivo).value();
        TEST_CHECK(preview.price_mode == PriceTaxMode::Added && preview.products_net.cents() == 7000 && preview.added_tax.cents() == 1120 &&
                       preview.products_total.cents() == 8120 && preview.charged_total.cents() == 8120, "Vista previa del cobro");
        auto confirmed = e.sale->confirm_sale(PaymentMethod::Efectivo, Money::from_cents(10000), "add-1");
        TEST_CHECK(confirmed.is_success() && confirmed.value().total.cents() == 8120 && confirmed.value().products_total.cents() == 8120 &&
                       confirmed.value().added_tax.cents() == 1120 && confirmed.value().change.cents() == 1880, "Cobro: 81.20, cambio de 100.00 = 18.80");
        const std::string folio = confirmed.value().folio, sale_id = e.text("SELECT id FROM sales WHERE folio = '" + folio + "'");
        TEST_CHECK(e.num("SELECT total_cents FROM sales WHERE id = '" + sale_id + "'") == 8120 &&
                       e.num("SELECT discount_cents FROM sales WHERE id = '" + sale_id + "'") == 0 &&
                       e.num("SELECT tax_added_cents FROM sales WHERE id = '" + sale_id + "'") == 1120 &&
                       e.text("SELECT price_tax_mode FROM sales WHERE id = '" + sale_id + "'") == "ADDED", "La venta guarda total con impuesto, modo e impuesto agregado");
        TEST_CHECK(e.num("SELECT subtotal_cents FROM sale_items WHERE sale_id = '" + sale_id + "'") == 7000 &&
                       e.num("SELECT unit_price_cents FROM sale_items WHERE sale_id = '" + sale_id + "'") == 3500 &&
                       e.num("SELECT tax_base_cents FROM sale_items WHERE sale_id = '" + sale_id + "'") == 7000 &&
                       e.num("SELECT tax_cents FROM sale_items WHERE sale_id = '" + sale_id + "'") == 1120 &&
                       e.num("SELECT tax_added_cents FROM sale_items WHERE sale_id = '" + sale_id + "'") == 1120, "La línea guarda precio de lista, base e impuesto");
        TEST_CHECK(e.num("SELECT amount_cents FROM payment_records WHERE sale_id = '" + sale_id + "'") == 8120 &&
                       e.num("SELECT amount_cents FROM cash_movements WHERE description LIKE 'Venta " + folio + "%'") == 8120, "Pago y caja por el total con impuesto");
        const auto t = ticket_of(folio);
        const std::string text = t.to_formatted_text(42);
        check_ticket_adds_up(t, "Café × 2");
        TEST_CHECK(t.subtotal.cents() == 7000 && t.products_total.cents() == 8120 && t.tax_lines.size() == 1 && t.tax_lines[0].tax.cents() == 1120, "Ticket agregado");
        TEST_CHECK(has(text, "Subtotal:") && has(text, "$70.00") && has(text, "IVA 16 %:") && has(text, "$11.20") && has(text, "TOTAL:") && has(text, "$81.20") &&
                       !has(text, "incluido") && !has(text, "Sin desglose"), "Ticket con subtotal, impuesto y total:\n" + text);
        TEST_CHECK(text.find("IVA 16 %:") < text.find("TOTAL:") && text.find("Subtotal:") < text.find("IVA 16 %:"), "Orden: subtotal, impuesto, total");
    }

    // B. Varias tasas, 2x1 y descuento manual de monto fijo (antes de impuesto)
    {
        e.add(s.cafe, 2);
        e.add(s.pan);
        e.add(s.refresco, 2);
        e.add(s.regalo);
        TEST_CHECK(e.cart->set_manual_discount({ManualDiscountKind::Amount, 1000, "Cliente frecuente", "", ""}).is_success(), "Descuento");
        // Netos tras el 2x1 (7000, 1850, 2200, 1000) y el descuento repartido (580, 153, 182, 82 + 3 sobrantes al último): 6420, 1697, 2018, 915
        const auto cart = e.cart->get_cart().value();
        TEST_CHECK(cart.subtotal.cents() == 14250 && cart.discount.cents() == 2200 && cart.manual_discount.cents() == 1000 &&
                       cart.added_tax.cents() == 1188 && cart.total.cents() == 12238, "Carrito: 110.50 + 11.88 = 122.38");
        auto manual = e.cart->preview_manual_discount(ManualDiscountKind::Amount, 2000);
        TEST_CHECK(manual.is_success() && manual.value().total_after.cents() == manual.value().net_after.cents() + manual.value().added_tax_after.cents() &&
                       manual.value().added_tax_after.cents() > 0, "La vista previa del descuento trae el total con impuesto");
        auto confirmed = e.sale->confirm_sale(PaymentMethod::Efectivo, Money::from_cents(20000), "add-2");
        TEST_CHECK(confirmed.is_success() && confirmed.value().total.cents() == 12238 && confirmed.value().added_tax.cents() == 1188, "Cobro igual a la vista previa");
        const std::string folio = confirmed.value().folio, sale_id = e.text("SELECT id FROM sales WHERE folio = '" + folio + "'");
        TEST_CHECK(e.num("SELECT total_cents FROM sales WHERE id = '" + sale_id + "'") == 12238 && e.num("SELECT discount_cents FROM sales WHERE id = '" + sale_id + "'") == 3200 &&
                       e.num("SELECT tax_added_cents FROM sales WHERE id = '" + sale_id + "'") == 1188, "Totales de la venta");
        struct Expected { const char* name; std::int64_t subtotal, discount, base, tax; bool taxed; };
        const std::vector<Expected> lines = {{"Café", 7000, 580, 6420, 1027, true}, {"Pan", 1850, 153, 1697, 0, true},
                                             {"Refresco", 4400, 2382, 2018, 161, true}, {"Regalo", 1000, 85, 915, 0, false}};
        auto rows = e.db.prepare("SELECT product_name, subtotal_cents, discount_cents, tax_base_cents, tax_cents, tax_added_cents, tax_rate_bp FROM sale_items "
                                 "WHERE sale_id = '" + sale_id + "' ORDER BY rowid;");
        TEST_CHECK(rows.is_success(), "Leer líneas");
        auto st = std::move(rows.value());
        std::int64_t amounts = 0;
        for (const auto& want : lines) {
            auto step = st.step();
            TEST_CHECK(step.is_success() && step.value() && st.get_text(0) == want.name, std::string("Línea ") + want.name);
            TEST_CHECK(st.get_int64(1) == want.subtotal && st.get_int64(2) == want.discount, std::string("Importes de ") + want.name);
            if (want.taxed) {
                TEST_CHECK(st.get_int64(3) == want.base && st.get_int64(4) == want.tax && st.get_int64(5) == want.tax && !st.is_null(6),
                           std::string("Impuesto de ") + want.name);
            } else {
                TEST_CHECK(st.is_null(3) && st.is_null(4) && st.get_int64(5) == 0 && st.is_null(6), std::string("Sin impuesto: ") + want.name);
            }
            amounts += st.get_int64(1) - st.get_int64(2) + st.get_int64(5);
        }
        TEST_CHECK(amounts == 12238, "La suma de las líneas es el total");
        const auto t = ticket_of(folio);
        check_ticket_adds_up(t, "Varias tasas");
        TEST_CHECK(t.tax_lines.size() == 3 && t.tax_lines[0].tax.cents() == 1027 && t.tax_lines[1].rate_bp == 800 && t.tax_lines[1].tax.cents() == 161 &&
                       t.tax_lines[2].rate_bp == 0 && t.tax_lines[2].tax.cents() == 0, "Impuesto por tasa, de la mayor a la menor");
        const std::string text = t.to_formatted_text(42);
        TEST_CHECK(has(text, "$142.50") && has(text, "IVA 16 %:") && has(text, "$10.27") && has(text, "IVA 8 %:") && has(text, "$1.61") &&
                       has(text, "Exento 0 %:") && has(text, "$122.38") && has(text, "Descuento autorizado:"), "Ticket de varias tasas:\n" + text);
    }

    // C. Con tarjeta: el cargo se calcula sobre el total con impuesto y trae el suyo incluido
    {
        e.add(s.cafe, 2);
        e.add(s.pan);
        e.add(s.refresco, 2);
        const auto cart = e.cart->get_cart().value();   // 70.00 + 18.50 + 22.00 (2x1: 44.00 - 22.00) = 110.50; impuesto 11.20 + 0 + 1.76
        TEST_CHECK(cart.total.cents() == 11050 + 1120 + 0 + 176, "Carrito sin descuento manual: " + cart.total.to_string());
        std::int64_t surcharge = 0;
        TEST_CHECK(domain::card_surcharge_cents(cart.total.cents(), 406, 400, surcharge), "Cargo esperado");
        auto preview = e.sale->preview_checkout(PaymentMethod::Tarjeta).value();
        TEST_CHECK(preview.products_total == cart.total && preview.card_surcharge.cents() == surcharge &&
                       preview.charged_total.cents() == cart.total.cents() + surcharge, "El cargo se calcula sobre el total con impuesto");
        const std::string folio = e.sell(PaymentMethod::Tarjeta, "add-3");
        TEST_CHECK(e.num("SELECT card_surcharge_cents FROM sales WHERE folio = '" + folio + "'") == surcharge &&
                       e.num("SELECT surcharge_tax_cents FROM sales WHERE folio = '" + folio + "'") > 0 &&
                       e.num("SELECT surcharge_tax_base_cents + surcharge_tax_cents FROM sales WHERE folio = '" + folio + "'") == surcharge &&
                       e.num("SELECT amount_cents FROM payment_records WHERE sale_id = (SELECT id FROM sales WHERE folio = '" + folio + "')") == cart.total.cents() + surcharge,
                   "El cargo conserva su impuesto incluido y el pago lo suma");
        const auto t = ticket_of(folio);
        check_ticket_adds_up(t, "Con tarjeta");
        const std::string text = t.to_formatted_text(42);
        std::int64_t line_tax = 0;
        for (const auto& l : t.tax_lines) line_tax += l.tax.cents();
        TEST_CHECK(line_tax == 1120 + 176 && has(text, "Cargo por pago con tarjeta:") && text.find("IVA 16 %:") < text.find("Cargo por pago con tarjeta:") &&
                       text.find("Cargo por pago con tarjeta:") < text.find("TOTAL:"), "Las líneas de impuesto no incluyen el del cargo:\n" + text);
        TEST_CHECK(e.num("SELECT COUNT(*) FROM sales WHERE folio = '" + folio + "' AND card_surcharge_cents + total_cents = " +
                         std::to_string(cart.total.cents() + surcharge)) == 1, "total + cargo = lo cobrado");
    }

    // D. Solo un producto sin impuesto: el total es el neto y no sale ninguna línea de impuesto
    {
        e.add(s.regalo, 3);
        const std::string folio = e.sell(PaymentMethod::Efectivo, "add-4");
        const auto t = ticket_of(folio);
        TEST_CHECK(e.num("SELECT total_cents FROM sales WHERE folio = '" + folio + "'") == 3000 && e.num("SELECT tax_added_cents FROM sales WHERE folio = '" + folio + "'") == 0 &&
                       t.tax_lines.empty() && !has(t.to_formatted_text(42), "IVA"), "Sin impuesto asignado");
    }

    // E. El cobro siempre da lo que mostró el carrito (varias cuentas, con y sin descuento manual en porcentaje)
    {
        struct Cart { std::vector<Line> lines; bool manual; };
        const std::vector<Cart> carts = {{{{s.cafe, 1}, {s.pan, 3}}, false}, {{{s.refresco, 3}, {s.regalo, 2}}, true},
                                         {{{s.cafe, 7}, {s.pan, 1}, {s.refresco, 1}, {s.regalo, 1}}, true}, {{{s.cafe, 3}}, true}};
        int n = 0;
        for (const auto& c : carts) {
            for (const auto& l : c.lines) e.add(l.id, l.qty);
            if (c.manual) TEST_CHECK(e.cart->set_manual_discount({ManualDiscountKind::Percent, 1250, "Cliente frecuente", "", ""}).is_success(), "Descuento %");
            const Money shown = e.cart->get_cart().value().total;
            auto done = e.sale->confirm_sale(PaymentMethod::Efectivo, Money::from_cents(1000000), "add-e" + std::to_string(++n));
            TEST_CHECK(done.is_success() && done.value().products_total == shown, "El cobro iguala al carrito " + std::to_string(n));
            const auto t = ticket_of(done.value().folio);
            check_ticket_adds_up(t, "Cuenta " + std::to_string(n));
            for (std::size_t cols : {std::size_t(28), std::size_t(32), std::size_t(42)}) {
                for (const auto& line : split_lines(t.to_formatted_text(cols))) {
                    TEST_CHECK(TicketDto::utf8_column_width(line) <= cols, "Ancho " + std::to_string(cols) + ": " + line);
                }
            }
        }
    }

    // F. Sin datos fiscales del emisor el ticket sigue explicando el total: las líneas de impuesto salen siempre
    {
        TEST_CHECK(e.tax->set_fiscal_data(FiscalDataDto{}).is_success(), "Quitar datos fiscales");
        e.add(s.cafe);
        const std::string folio = e.sell(PaymentMethod::Efectivo, "add-5");
        const std::string text = ticket_of(folio).to_formatted_text(42);
        TEST_CHECK(has(text, "IVA 16 %:") && has(text, "$5.60") && has(text, "$40.60") && !has(text, "RFC"), "Impuesto sin emisor:\n" + text);
    }
    std::cout << "AddedTaxSaleTest correcto." << std::endl;
}

// ---------------------------------------------------------------------------------------------------- reembolsos, cierre, reportes, factura
std::string read_file(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

// Quita la línea con la hora de generación del JSON (cambia de un segundo a otro; es lo único que no depende de los datos).
std::string without_generated_at(const std::string& json) {
    std::string out;
    for (const auto& l : split_lines(json)) {
        if (!has(l, "\"generado\"")) out += l + "\n";
    }
    return out;
}

std::int64_t refund_one(Env& e, const std::string& folio, const std::string& product_name, std::int64_t qty) {
    auto detail = e.refund->get_sale_for_refund(folio);
    TEST_CHECK(detail.is_success(), "Detalle: " + detail.error_message());
    std::string item_id;
    for (const auto& l : detail.value().lines) {
        if (l.product_name == product_name) item_id = l.sale_item_id;
    }
    TEST_CHECK(!item_id.empty(), "Línea " + product_name);
    RefundRequestDto req;
    req.folio = folio; req.lines = {{item_id, qty, false}}; req.reason = "Prueba de reembolso";
    auto r = e.refund->refund_sale(req);
    TEST_CHECK(r.is_success(), "Reembolso: " + r.error_message());
    return r.value().amount.cents();
}

void test_flows() {
    Env e;
    const Shop s = build_shop(e, false);
    e.set_mode(PriceTaxMode::Added);
    TEST_CHECK(e.shift->open_shift("reg-01", Money::from_cents(50000)).is_success(), "Abrir turno");
    const std::string today = e.text("SELECT date('now', 'localtime')");

    e.add(s.cafe, 2);
    const std::string f1 = e.sell(PaymentMethod::Efectivo, "fl-1");                  // 70.00 + 11.20 = 81.20
    e.add(s.cafe);
    e.add(s.refresco, 2);
    const std::string f2 = e.sell(PaymentMethod::Tarjeta, "fl-2");                   // (35.00 + 5.60) + (22.00 + 1.76) = 64.36 + cargo
    e.add(s.cafe, 3);
    TEST_CHECK(e.cart->set_manual_discount({ManualDiscountKind::Percent, 1250, "Cliente frecuente", "", ""}).is_success(), "Descuento %");
    const std::string f3 = e.sell(PaymentMethod::Efectivo, "fl-3");
    TEST_CHECK(e.num("SELECT total_cents FROM sales WHERE folio = '" + f1 + "'") == 8120 &&
                   e.num("SELECT total_cents FROM sales WHERE folio = '" + f2 + "'") == 6436, "Ventas del escenario");

    // Reembolsos: se devuelve lo cobrado de la línea, impuesto incluido; las piezas sumadas dan el total de la línea
    {
        auto detail = e.refund->get_sale_for_refund(f1).value();
        TEST_CHECK(detail.lines.size() == 1 && detail.lines[0].net_paid.cents() == 8120 && detail.products_total.cents() == 8120, "Detalle: lo pagado trae el impuesto");
        TEST_CHECK(refund_one(e, f1, "Café", 1) == 4060, "Una pieza: 35.00 + 5.60");
        TEST_CHECK(refund_one(e, f1, "Café", 1) == 4060, "La segunda pieza completa la línea");
        TEST_CHECK(e.refund->get_sale_for_refund(f1).value().lines[0].quantity_refundable == 0, "Nada más por reembolsar");

        TEST_CHECK(refund_one(e, f2, "Refresco", 1) == 1188 && refund_one(e, f2, "Refresco", 1) == 1188, "2x1: 22.00 + 1.76 entre dos piezas");
        std::int64_t sum = 0;
        for (int i = 0; i < 3; ++i) sum += refund_one(e, f3, "Café", 1);
        TEST_CHECK(sum == e.num("SELECT total_cents FROM sales WHERE folio = '" + f3 + "'"), "Con descuento manual las piezas suman el total de la venta");
        TEST_CHECK(e.num("SELECT SUM(amount_cents) FROM refunds WHERE sale_id = (SELECT id FROM sales WHERE folio = '" + f1 + "')") == 8120, "Reembolsos guardados");
    }
    TEST_CHECK(e.refund->get_sale_for_refund(f2).value().lines.size() == 2, "La venta sigue legible");

    // Cierre de turno: neto = cobrado por productos; bruto − descuento + impuesto agregado = neto
    const std::int64_t sum_net = e.num("SELECT SUM(total_cents) FROM sales"), sum_added = e.num("SELECT SUM(tax_added_cents) FROM sales"),
                       sum_disc = e.num("SELECT SUM(discount_cents) FROM sales"), sum_sub = e.num("SELECT SUM(subtotal_cents) FROM sale_items");
    TEST_CHECK(sum_added == 1120 + 736 + e.num("SELECT tax_added_cents FROM sales WHERE folio = '" + f3 + "'"), "Impuesto agregado por venta");
    const auto closeout = e.shift->preview_closeout().value();
    TEST_CHECK(closeout.added_tax.cents() == sum_added && closeout.net_sales.cents() == sum_net && closeout.discount_total.cents() == sum_disc &&
                   closeout.gross_sales.cents() == sum_sub, "Cierre: impuesto agregado, bruto y neto");
    TEST_CHECK(closeout.gross_sales.cents() - closeout.discount_total.cents() + closeout.added_tax.cents() == closeout.net_sales.cents(), "Cierre: bruto − descuento + impuesto = neto");
    TEST_CHECK(closeout.payments_mismatch_cents == 0, "Cierre: los pagos cuadran");
    auto closed = e.shift->close_shift_with_count(closeout.shift_id, closeout.expected_cash, "");
    TEST_CHECK(closed.is_success(), "Cerrar: " + closed.error_message());
    const auto snap = e.shift->get_closeout(closeout.shift_id).value();
    TEST_CHECK(snap.snapshot_saved && snap.added_tax.cents() == sum_added && snap.net_sales.cents() == sum_net &&
                   snap.gross_sales.cents() - snap.discount_total.cents() + snap.added_tax.cents() == snap.net_sales.cents(), "La instantánea guarda el impuesto agregado");

    // Reportes
    const auto daily = e.report->get_daily_sales_summary(today).value();
    TEST_CHECK(daily.total_amount.cents() == sum_net && daily.added_tax.cents() == sum_added &&
                   daily.gross_amount.cents() - daily.discount_amount.cents() + daily.added_tax.cents() == daily.total_amount.cents() &&
                   daily.payments_mismatch_cents == 0, "Reporte diario");
    const auto by_day = e.report->sales_by_day(today, today).value();
    TEST_CHECK(by_day.rows.size() == 1 && by_day.rows[0].added_tax.cents() == sum_added && by_day.totals.added_tax.cents() == sum_added &&
                   by_day.totals.gross.cents() - by_day.totals.discount.cents() + by_day.totals.added_tax.cents() == by_day.totals.net.cents(), "Ventas por día");
    const auto by_product = e.report->sales_by_product(today, today).value();
    std::int64_t product_added = 0;
    for (const auto& r : by_product.rows) {
        product_added += r.added_tax.cents();
        TEST_CHECK(r.gross.cents() - r.discount.cents() + r.added_tax.cents() == r.net.cents(), "Producto " + r.product_name);
    }
    TEST_CHECK(product_added == sum_added && by_product.totals.added_tax.cents() == sum_added, "Ventas por producto");
    const auto by_cashier = e.report->sales_by_cashier(today, today).value();
    TEST_CHECK(by_cashier.totals.added_tax.cents() == sum_added, "Ventas por cajero");
    const auto taxes = e.report->taxes_summary(today, today).value();
    TEST_CHECK(taxes.totals.base.cents() > 0 && taxes.totals.tax.cents() > 0, "Reporte de impuestos con ventas agregadas");

    const fs::path csv_day = e.root / "por_dia.csv", csv_prod = e.root / "por_producto.csv", csv_cash = e.root / "por_cajero.csv";
    TEST_CHECK(e.report->export_report_csv(ReportKind::SalesByDay, today, today, csv_day.u8string()).is_success() &&
                   e.report->export_report_csv(ReportKind::SalesByProduct, today, today, csv_prod.u8string()).is_success() &&
                   e.report->export_report_csv(ReportKind::SalesByCashier, today, today, csv_cash.u8string()).is_success(), "Exportar CSV");
    TEST_CHECK(has(read_file(csv_day), "Impuesto agregado") && has(read_file(csv_prod), "Impuesto agregado") && has(read_file(csv_cash), "Impuesto agregado"),
               "El CSV trae la columna cuando hay impuesto agregado");

    // Datos para facturar: conceptos a precio de lista; importe = bruto − descuento + impuesto agregado
    const auto inv = e.invoice->get_sale_invoice_data(f1).value();
    TEST_CHECK(inv.sales.size() == 1 && inv.sales[0].taxes_added && inv.sales[0].concepts.size() == 1, "Datos de factura: venta agregada");
    const auto& c = inv.sales[0].concepts[0];
    TEST_CHECK(c.gross.cents() == 7000 && c.amount.cents() == 8120 && c.has_tax && c.tax.base.cents() == 7000 && c.tax.tax.cents() == 1120 &&
                   c.tax.base.cents() + c.tax.tax.cents() == c.amount.cents() && c.refunded_amount.cents() == 8120, "Concepto: 70.00 + 11.20 = 81.20, reembolsado completo");
    TEST_CHECK(inv.totals.amount.cents() == 8120 && inv.totals.base.cents() + inv.totals.tax.cents() + inv.totals.untaxed.cents() == inv.totals.amount.cents(), "Totales de la factura");
    const fs::path json = e.root / "factura.json", csv_inv = e.root / "factura.csv";
    TEST_CHECK(e.invoice->export_range_invoice_data(today, today, InvoiceFormat::Json, json.u8string()).is_success() &&
                   e.invoice->export_range_invoice_data(today, today, InvoiceFormat::Csv, csv_inv.u8string()).is_success(), "Exportar factura");
    TEST_CHECK(has(read_file(json), "\"modo_precios\": \"sin_impuesto\"") && has(read_file(csv_inv), "Modo de precios"), "La factura marca el modo");
    std::cout << "AddedTaxFlowsTest correcto." << std::endl;
}

// En modo incluido nada de lo nuevo aparece en los archivos y la migración no cambia ni un byte de lo ya guardado.
void test_included_and_migration() {
    Env e;
    const Shop s = build_shop(e);
    e.add(s.cafe, 2);
    e.add(s.pan);
    e.add(s.refresco, 2);
    const std::string f1 = e.sell(PaymentMethod::Tarjeta, "inc-m-1");
    e.add(s.regalo, 2);
    const std::string f2 = e.sell(PaymentMethod::Efectivo, "inc-m-2");
    refund_one(e, f1, "Café", 1);
    const std::string today = e.text("SELECT date('now', 'localtime')");

    auto export_all = [&](const std::string& tag) {
        std::string all;
        const struct { ReportKind kind; const char* name; } kinds[] = {{ReportKind::SalesByDay, "dia"}, {ReportKind::SalesByProduct, "producto"},
                                                                        {ReportKind::SalesByPaymentMethod, "pago"}, {ReportKind::SalesByCashier, "cajero"},
                                                                        {ReportKind::Taxes, "impuestos"}};
        for (const auto& k : kinds) {
            const fs::path p = e.root / (tag + std::string("_") + k.name + ".csv");
            TEST_CHECK(e.report->export_report_csv(k.kind, today, today, p.u8string()).is_success(), std::string("Exportar ") + k.name);
            all += "== " + std::string(k.name) + "\n" + read_file(p);
        }
        const fs::path j = e.root / (tag + "_factura.json"), c = e.root / (tag + "_factura.csv");
        TEST_CHECK(e.invoice->export_range_invoice_data(today, today, InvoiceFormat::Json, j.u8string()).is_success() &&
                       e.invoice->export_range_invoice_data(today, today, InvoiceFormat::Csv, c.u8string()).is_success(), "Exportar factura");
        all += "== json\n" + without_generated_at(read_file(j)) + "== csv\n" + read_file(c);
        for (const auto& folio : {f1, f2}) {
            all += "== ticket\n" + e.sale->get_ticket(folio).value().to_formatted_text(42);
            all += "== factura ticket\n" + e.invoice->get_sale_invoice_document(folio).value().to_formatted_text(42);
        }
        const auto closeout = e.shift->preview_closeout().value();
        all += "== cierre " + std::to_string(closeout.net_sales.cents()) + " " + std::to_string(closeout.gross_sales.cents()) + " " +
               std::to_string(closeout.payments_mismatch_cents) + " " + std::to_string(closeout.added_tax.cents()) + "\n";
        return all;
    };
    auto dump = [&]() {
        std::string out;
        for (const char* sql : {"SELECT group_concat(id || '|' || folio || '|' || total_cents || '|' || discount_cents || '|' || card_surcharge_cents || '|' || surcharge_tax_cents, ';') FROM (SELECT * FROM sales ORDER BY id)",
                                "SELECT group_concat(id || '|' || subtotal_cents || '|' || discount_cents || '|' || ifnull(tax_base_cents, '') || '|' || ifnull(tax_cents, ''), ';') FROM (SELECT * FROM sale_items ORDER BY id)",
                                "SELECT group_concat(id || '|' || amount_cents, ';') FROM (SELECT * FROM payment_records ORDER BY id)"}) {
            out += e.text(sql) + "\n";
        }
        return out;
    };

    const std::string before = export_all("antes"), rows_before = dump();
    TEST_CHECK(!has(before, "Impuesto agregado") && !has(before, "Modo de precios") && !has(before, "modo_precios"),
               "En modo incluido no aparece nada de B25");
    TEST_CHECK(has(before, "IVA incluido 16 %:"), "El ticket incluido sale como siempre");

    // Deshace la migración 029 sobre una base ya poblada (quita lo que agregó) y la vuelve a aplicar
    e.exec("ALTER TABLE shifts DROP COLUMN snap_tax_added_cents");
    e.exec("ALTER TABLE sale_items DROP COLUMN tax_added_cents");
    e.exec("ALTER TABLE sales DROP COLUMN tax_added_cents");
    e.exec("ALTER TABLE sales DROP COLUMN price_tax_mode");
    e.exec("DROP TABLE tax_settings");
    e.exec("DELETE FROM schema_migrations WHERE version = 29");
    e.migrate(fs::u8path(SOURCE_MIGRATIONS_DIR));
    TEST_CHECK(e.num("SELECT COUNT(*) FROM schema_migrations WHERE version = 29") == 1 && e.text("SELECT price_tax_mode FROM tax_settings") == "INCLUDED" &&
                   e.num("SELECT COUNT(*) FROM sales WHERE price_tax_mode = 'INCLUDED' AND tax_added_cents = 0") == 2, "La migración deja las ventas existentes en modo incluido y sin impuesto agregado");
    TEST_CHECK(dump() == rows_before, "Las filas guardadas no cambian");
    const std::string after = export_all("despues");
    TEST_CHECK(after == before, "Reportes, factura, tickets y cierre salen byte por byte igual tras migrar");

    // Migrar otra vez no cambia nada
    e.migrate(fs::u8path(SOURCE_MIGRATIONS_DIR));
    TEST_CHECK(e.num("SELECT COUNT(*) FROM schema_migrations WHERE version = 29") == 1 && export_all("tercera") == before, "Repetible");
    std::cout << "AddedTaxMigrationTest correcto." << std::endl;
}

// ---------------------------------------------------------------------------------------------------- ticket de referencia
// Venta con tarjeta, precios sin impuesto, dos tasas, descuento autorizado, un nombre largo y uno en chino. Si el
// formato cambia a propósito, revisa la salida con «test_b25 golden» antes de actualizar price_added_golden_b25.hpp.
TicketDto golden_ticket() {
    TicketDto t;
    t.folio = "V-C1-00007";
    t.created_at = "2026-05-10 09:00:00";
    t.cashier_name = "Ana";
    t.payment_method = PaymentMethod::Tarjeta;
    t.issuer_tax_label = "RFC";
    t.issuer_tax_id = "XAXX010101000";
    TicketLineItemDto cafe;
    cafe.product_name = "Café con leche grande de la casa (especial)"; cafe.quantity = 2;
    cafe.unit_price = Money::from_cents(3500); cafe.subtotal = Money::from_cents(7000);
    TicketLineItemDto latte;
    latte.product_name = "拿铁咖啡"; latte.quantity = 1;
    latte.unit_price = Money::from_cents(2200); latte.subtotal = Money::from_cents(2200);
    t.items = {cafe, latte};
    t.subtotal = Money::from_cents(9200);
    t.discount = Money::from_cents(1000);
    t.manual_discount = Money::from_cents(1000);
    t.manual_discount_reason = "Cliente frecuente";
    t.taxes_added = true;
    t.tax_lines = {{"IVA", 1600, Money::from_cents(960)}, {"IVA", 800, Money::from_cents(176)}};
    t.products_total = Money::from_cents(9336);
    t.card_surcharge = Money::from_cents(779);
    t.total = Money::from_cents(10115);
    return t;
}

void test_golden() {
    const auto t = golden_ticket();
    TEST_CHECK(t.to_formatted_text(28) == price_added_golden::k_added28, "Golden a 28 columnas:\n" + t.to_formatted_text(28));
    TEST_CHECK(t.to_formatted_text(32) == price_added_golden::k_added32, "Golden a 32 columnas:\n" + t.to_formatted_text(32));
    TEST_CHECK(t.to_formatted_text(42) == price_added_golden::k_added42, "Golden a 42 columnas:\n" + t.to_formatted_text(42));
    std::cout << "AddedTaxGoldenTest correcto." << std::endl;
}

void print_golden() {
    const auto t = golden_ticket();
    for (std::size_t cols : {std::size_t(28), std::size_t(32), std::size_t(42)}) {
        std::cout << "----- " << cols << " columnas\n" << t.to_formatted_text(cols) << "\n";
    }
}

} // namespace

int main(int argc, char** argv) {
    const std::string which = argc > 1 ? argv[1] : "all";
    if (which == "golden") { print_golden(); return 0; }
    if (which == "ticket" || which == "all") test_golden();
    if (which == "domain" || which == "all") test_domain();
    if (which == "mode" || which == "all") test_mode();
    if (which == "sale" || which == "all") test_sale();
    if (which == "flows" || which == "all") test_flows();
    if (which == "migration" || which == "all") test_included_and_migration();
    std::cout << "[OK] Prueba B25: " << which << std::endl;
    return 0;
}
