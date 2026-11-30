// Pruebas B22: impuestos configurables y datos para facturar. Sin GUI, sin red y sin escribir ningún .exe.
// Uso: test_b22 domain | config | sale | export | migration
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
#include "app/contracts/text_width.hpp"
#include "app/domain/tax_breakdown.hpp"
#include "app/storage/migration_runner.hpp"
#include "app/storage/sqlite_database.hpp"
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
            std::cerr << "\n[FALLO DE PRUEBA B22] " << (message) \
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

std::string replace_all(std::string s, const std::string& from, const std::string& to) {
    for (std::size_t p = s.find(from); p != std::string::npos; p = s.find(from, p + to.size())) s.replace(p, from.size(), to);
    return s;
}

std::vector<std::string> split_lines(const std::string& text) {
    std::vector<std::string> lines;
    std::istringstream in(text);
    std::string l;
    while (std::getline(in, l)) lines.push_back(l);
    return lines;
}

std::string read_file(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

// Muestra la primera diferencia entre dos textos largos.
std::string difference(const std::string& got, const std::string& want) {
    std::size_t i = 0;
    while (i < got.size() && i < want.size() && got[i] == want[i]) ++i;
    const std::size_t from = i > 80 ? i - 80 : 0;
    return "\n--- obtenido (desde " + std::to_string(from) + "):\n" + got.substr(from, 240) + "\n--- esperado:\n" + want.substr(from, 240);
}

// ---------------------------------------------------------------------------------------------------- dominio
void test_domain() {
    auto split = [](std::int64_t t, std::int64_t r) { return domain::split_included_tax(t, r); };
    TEST_CHECK(split(6367, 1600).base == 5489 && split(6367, 1600).tax == 878, "63.67 al 16 %");
    TEST_CHECK(split(1683, 0).base == 1683 && split(1683, 0).tax == 0, "Tasa 0");
    TEST_CHECK(split(2000, 800).base == 1852 && split(2000, 800).tax == 148, "20.00 al 8 %");
    TEST_CHECK(split(808, 1600).base == 697 && split(808, 1600).tax == 111, "Cargo 8.08 al 16 %");
    TEST_CHECK(split(0, 1600).base == 0 && split(0, 1600).tax == 0, "Cero");
    TEST_CHECK(split(3, 10000).base == 2 && split(3, 10000).tax == 1, "Mitad arriba: 1.5 -> 2");
    TEST_CHECK(split(1, 10000).base == 1 && split(1, 10000).tax == 0, "0.5 -> 1");
    const std::int64_t huge = INT64_C(9000000000000000000);
    TEST_CHECK(split(huge, 1600).base + split(huge, 1600).tax == huge && split(huge, 1600).base > 0, "Sin desbordar");
    std::mt19937_64 gen(22);
    for (int i = 0; i < 20000; ++i) {
        const std::int64_t t = static_cast<std::int64_t>(gen() % (i % 3 ? 100000000 : 50));
        const std::int64_t r = static_cast<std::int64_t>(gen() % 10001);
        const auto s = split(t, r);
        TEST_CHECK(s.base + s.tax == t && s.base >= 0 && s.tax >= 0, "base + impuesto = importe");
        // base es el entero más cercano a t*10000/(10000+r), mitad arriba
        const std::int64_t d = 10000 + r;
        TEST_CHECK(2 * t * 10000 >= (2 * s.base - 1) * d && 2 * t * 10000 < (2 * s.base + 1) * d, "Redondeo mitad arriba");
        // reembolso en tramos: nunca impuesto negativo y al final cuadra
        if (t > 0) {
            std::int64_t returned = 0, base_returned = 0, tax_returned = 0;
            while (returned < t) {
                const std::int64_t step = std::min<std::int64_t>(t - returned, 1 + static_cast<std::int64_t>(gen() % (t / 3 + 1)));
                const std::int64_t base = domain::refunded_base_cumulative(s.base, t, returned + step) -
                                          domain::refunded_base_cumulative(s.base, t, returned);
                TEST_CHECK(base >= 0 && base <= step, "Base devuelta entre 0 y el importe");
                returned += step;
                base_returned += base;
                tax_returned += step - base;
            }
            TEST_CHECK(base_returned == s.base && tax_returned == s.tax, "Devolver todo cuadra exacto");
        }
    }
    TEST_CHECK(domain::refunded_base_cumulative(5489, 6367, 3183) == 2744, "Ejemplo: primera pieza de café");
    TEST_CHECK(format_tax_rate(1600) == "16 %" && format_tax_rate(1050) == "10.5 %" && format_tax_rate(825) == "8.25 %" &&
                   format_tax_rate(0) == "0 %" && format_tax_rate(5) == "0.05 %" && format_tax_rate(10000) == "100 %", "Texto de la tasa");
    std::int64_t bp = -1;
    for (const auto& ok : std::vector<std::pair<std::string, std::int64_t>>{
             {"16", 1600}, {"10.5", 1050}, {" 8,25 % ", 825}, {"0", 0}, {"100", 10000}, {"0.05", 5}, {"16%", 1600}}) {
        TEST_CHECK(parse_tax_rate(ok.first, bp) && bp == ok.second, "Tasa válida: " + ok.first);
    }
    for (const char* bad : {"", "%", "100.01", "101", "-1", "1.234", "abc", "1.2.3", "5.", ".5", "1000"}) {
        TEST_CHECK(!parse_tax_rate(bad, bp), std::string("Tasa inválida: ") + bad);
    }
    // B22b: columnas del ticket en cualquier escritura y qué es letra, número o marca
    for (const auto& w : std::vector<std::pair<std::string, std::size_t>>{
             {"ab", 2}, {"Ñ", 1}, {"e\u0301", 1}, {"\u4E2D\u6587", 4}, {"\uD55C\uAE00", 4}, {"\u1112\u1161\u11AB", 2}, {"\uFF21", 2},
             {"\uFF71", 1}, {"\u0939\u093F", 2}, {"\u0E01\u0E34", 1}, {"\u0645\u0636\u0631", 3}, {"\U0002000B", 2}, {"a\u200Eb", 2},
             {"\u3000", 2}}) {
        TEST_CHECK(display_columns(w.first) == w.second, "Columnas de " + w.first + ": " + std::to_string(display_columns(w.first)));
    }
    for (std::uint32_t cp : {0x41u, 0x31u, 0xD1u, 0x0645u, 0x0661u, 0x05D7u, 0x4E2Du, 0x0939u, 0x093Fu, 0x094Du, 0xAC00u, 0x0E34u, 0x30ABu, 0xFF11u,
                             0x2000Bu, 0x10A0u, 0x1200u, 0x0531u}) {
        TEST_CHECK(is_unicode_letter_number_or_mark(cp), "Letra, número o marca: " + std::to_string(cp));
    }
    for (std::uint32_t cp : {0x20u, 0x2Cu, 0xA9u, 0xD7u, 0x07u, 0x200Bu, 0x200Du, 0x200Eu, 0x202Eu, 0x2066u, 0xFEFFu, 0x3000u, 0xFF0Cu, 0x1F600u,
                             0xE000u, 0x0378u, 0x10FFFFu}) {
        TEST_CHECK(!is_unicode_letter_number_or_mark(cp), "No es letra, número ni marca: " + std::to_string(cp));
    }
    TEST_CHECK(keep_left_to_right("IVA") == "IVA" && keep_left_to_right("\u4E2D") == "\u4E2D" &&
                   keep_left_to_right("\u0645") == "\u0645\u200E" && keep_left_to_right("\u05D7") == "\u05D7\u200E", "Marca de dirección");
    TEST_CHECK(tax_label("IVA", 1600) == "IVA 16 %", "La etiqueta latina no cambia");

    // Ticket a 32 y 42 columnas con nombres anchos, de derecha a izquierda y con marcas: nada se pasa ni se corta
    TicketDto t;
    t.folio = "V-C1-00001";
    t.created_at = "2026-05-10 09:00:00";
    t.issuer_tax_label = "\u7D71\u4E00\u7DE8\u865F";
    t.issuer_tax_id = "\u7D71\u4E00\u7DE8\u865F\u7D71\u4E00\u7DE8\u865F\u7D71\u4E00\u7DE8\u865F12345678901234";
    const std::string cjk = "\u73CD\u73E0\u5976\u8336\u73CD\u73E0\u5976\u8336\u73CD\u73E0\u5976\u8336\u73CD\u73E0\u5976\u8336\u73CD\u73E0\u5976\u8336";
    const std::string arabic = "\u0636\u0631\u064A\u0628\u0629 \u0627\u0644\u0642\u064A\u0645\u0629";
    const std::string hindi = "\u0938\u092E\u094B\u0938\u093E \u091A\u093E\u092F \u0935\u093F\u0936\u0947\u0937 \u0925\u093E\u0932\u0940";
    for (const std::string& name : {cjk, arabic, hindi}) {
        TicketLineItemDto item;
        item.product_name = name;
        item.quantity = 2;
        item.unit_price = Money::from_cents(617283945);
        item.subtotal = Money::from_cents(1234567890);
        item.discount = Money::from_cents(100);
        item.promotion_name = name;
        item.notes = name;
        t.items.push_back(item);
    }
    t.subtotal = Money::from_cents(3703703670);
    t.discount = Money::from_cents(300);
    t.total = Money::from_cents(3703703370);
    t.tax_lines = {TicketTaxLineDto{cjk.substr(0, 60), 825, Money::from_cents(123456789)},   // 20 caracteres anchos
                   TicketTaxLineDto{arabic, 1600, Money::from_cents(98765432)}};
    for (std::size_t cols : {std::size_t(28), std::size_t(32), std::size_t(42)}) {
        const std::string txt = t.to_formatted_text(cols);
        for (const auto& l : split_lines(txt)) TEST_CHECK(TicketDto::utf8_column_width(l) <= cols, "Ancho " + std::to_string(cols) + ": " + l);
        for (const std::int64_t cents : {INT64_C(1234567890), INT64_C(123456789), INT64_C(98765432), INT64_C(3703703370)}) {
            TEST_CHECK(has(txt, Money::from_cents(cents).to_string()), "Importe entero a " + std::to_string(cols) + ":\n" + txt);
        }
        const std::string flat = replace_all(txt, "\n", " ");   // la tasa puede pasar al renglón siguiente
        TEST_CHECK(has(flat, "8.25 %:") && has(flat, "16 %:") && has(replace_all(flat, " ", ""), "12345678901234"),
                   "Tasas e identificador completos:\n" + txt);
        TEST_CHECK(has(txt, "\u200E"), "Los renglones de derecha a izquierda llevan la marca");
    }

    // B22b: los unificadores no ocupan columnas y ningún renglón partido empieza con uno
    const std::string persian = "\u0645\u06CC\u200C\u062E\u0648\u0627\u0647\u0645", conjunct = "\u0915\u094D\u200D\u0937";
    TEST_CHECK(code_point_columns(0x200C) == 0 && code_point_columns(0x200D) == 0 && display_columns(persian) == 7 &&
                   display_columns(conjunct) == 2, "Los unificadores valen 0 columnas");
    for (std::uint32_t cp : {0x41u, 0xD1u, 0x0645u, 0x06CCu, 0x0915u, 0x094Du, 0x093Cu, 0x4E2Du, 0xAC00u}) {
        TEST_CHECK(is_unicode_visible_letter_or_mark(cp), "Letra o marca visible: " + std::to_string(cp));
    }
    for (std::uint32_t cp : {0x31u, 0x06F1u, 0x0967u, 0x20u, 0x2Du, 0x200Bu, 0x200Cu, 0x200Du, 0x034Fu, 0x115Fu, 0x1160u, 0x17B4u, 0x180Bu,
                             0x3164u, 0xFE0Fu, 0xFFA0u, 0xE0100u}) {
        TEST_CHECK(!is_unicode_visible_letter_or_mark(cp), "No sirve de vecino de un unificador: " + std::to_string(cp));
    }
    for (std::uint32_t cp : {0x00ADu, 0x034Fu, 0x061Cu, 0x115Fu, 0x1160u, 0x180Bu, 0x180Fu, 0x200Bu, 0x200Cu, 0x200Du, 0x2060u, 0x206Fu,
                             0x3164u, 0xFE00u, 0xFE0Fu, 0xFEFFu, 0xFFA0u, 0xE0100u, 0xE01EFu}) {
        TEST_CHECK(is_default_ignorable(cp), "No se ve: " + std::to_string(cp));
    }
    for (std::uint32_t cp : {0x20u, 0x41u, 0x0301u, 0x0654u, 0x093Fu, 0x200Au, 0x2010u, 0x2028u, 0x3165u, 0xFE10u}) {
        TEST_CHECK(!is_default_ignorable(cp), "Sí se ve o no es ignorable: " + std::to_string(cp));
    }
    TEST_CHECK(joiner_script(0x0645) > 0 && joiner_script(0x0645) == joiner_script(0x06CC) && joiner_script(0x0915) == joiner_script(0x094D) &&
                   joiner_script(0x0915) != joiner_script(0x0645) && joiner_script(0x0915) != joiner_script(0x0995), "Una escritura, un número");
    TEST_CHECK(joiner_script(0x0654) == kInheritedScript && joiner_script(0x064E) == kInheritedScript &&
                   joiner_script(0x0301) == kInheritedScript && joiner_script(0x200C) == kInheritedScript, "Marcas y unificadores heredados");
    for (std::uint32_t cp : {0x41u, 0x31u, 0xD1u, 0x0391u, 0x0410u, 0x05D0u, 0x0531u, 0x10A0u, 0x1200u, 0x30ABu, 0x3042u, 0x4E2Du, 0xAC00u,
                             0x0640u, 0x0964u}) {
        TEST_CHECK(joiner_script(cp) == kNoJoinerScript, "Sin unificadores: " + std::to_string(cp));
    }
    const auto starts_with_joiner = [](std::string line) {
        line.erase(0, line.find_first_not_of(' ') == std::string::npos ? line.size() : line.find_first_not_of(' '));
        return line.compare(0, 3, "\u200C") == 0 || line.compare(0, 3, "\u200D") == 0;
    };
    std::string long_persian, long_conjunct, long_wide;
    for (int i = 0; i < 20; ++i) {
        long_persian += "\u0645\u06CC\u200C";
        long_conjunct += conjunct + "\u200D";
        long_wide += "\u4E2D\u200D";
    }
    for (const std::string& word : {long_persian, long_conjunct, long_wide}) {
        for (std::size_t cols = 1; cols <= 42; ++cols) {
            std::string joined;
            for (const auto& l : TicketDto::wrap_text_words(word, cols)) {
                TEST_CHECK(!l.empty() && !starts_with_joiner(l), "Renglón partido a " + std::to_string(cols) + " columnas: " + l);
                joined += l;
            }
            TEST_CHECK(joined == word, "Al partir no se pierde nada, a " + std::to_string(cols) + " columnas");
        }
    }
    {   // un texto sin validar con el unificador al principio de una palabra
        const auto lines = TicketDto::wrap_text_words("abc \u200Cdef \u200D ghi", 3);
        TEST_CHECK(lines == std::vector<std::string>({"abc", "def", "ghi"}), "Sin unificadores al inicio de renglón");
        TicketDto j;
        j.business_name = long_persian;
        j.issuer_tax_label = persian;
        j.issuer_tax_id = long_conjunct;
        TicketLineItemDto item;
        item.product_name = long_persian + " \u200C" + long_conjunct;
        item.notes = long_conjunct + " \u200D" + long_persian;
        item.quantity = 2;
        item.unit_price = Money::from_cents(500);
        item.subtotal = Money::from_cents(1000);
        j.items.push_back(item);
        for (std::size_t cols : {std::size_t(20), std::size_t(28), std::size_t(32), std::size_t(42)}) {
            const std::string txt = j.to_formatted_text(cols);
            for (const auto& l : split_lines(txt)) {
                TEST_CHECK(TicketDto::utf8_column_width(l) <= cols && !starts_with_joiner(l), "Renglón a " + std::to_string(cols) + ": " + l);
            }
            TEST_CHECK(has(txt, "$10.00") && has(txt, "\u200C") && has(txt, "\u200D"), "Importe y unificadores presentes:\n" + txt);
        }
    }

    std::cout << "TaxDomainTest correcto." << std::endl;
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

    // max_migration: aplica solo las migraciones hasta ese número (0 = todas).
    explicit Env(int max_migration = 0) {
        std::random_device rd;
        std::mt19937_64 gen(rd());
        root = fs::temp_directory_path() / fs::u8path("itch b22 ñ " + std::to_string(gen()));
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
        TEST_CHECK(account->create_initial_owner("dueno_b22", "Dueño B22", kOwnerPwd, "dueno@cafeteria-itch.edu.mx").is_success(), "Alta del Dueño");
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
    void owner() { login("dueno_b22", kOwnerPwd); }
    // Usuario con un rol propio que solo tiene esos permisos.
    void user_with(const std::string& name, const std::vector<std::string>& permissions) {
        owner();
        auto role = account->create_role({"Rol " + name, "Prueba", permissions});
        TEST_CHECK(role.is_success(), "Rol: " + role.error_message());
        TEST_CHECK(account->create_user({name, name, kUserPwd, role.value().id, name + "@cafeteria-itch.edu.mx"}).is_success(), "Usuario");
    }
    std::string product(const std::string& name, std::int64_t price, const std::string& category) {
        CreateProductDto p;
        p.sku = "B22-" + std::to_string(++seq); p.name = name; p.category = category; p.price = Money::from_cents(price); p.track_stock = false;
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
};

FiscalDataDto sample_fiscal() {
    FiscalDataDto d;
    d.tax_id_label = "RFC";
    d.tax_id = "ÑAÑ&010101AB1";
    d.legal_name = "Cafetería La Peña, S.A.";
    d.tax_regime = "=601 General";   // empieza como fórmula: el CSV debe neutralizarla
    d.address = "Av. \"Tecnológico\" 1";
    d.postal_code = "96536";
    return d;
}

// Escenario común: los tres productos del ejemplo (más uno sin impuesto) y el cargo por tarjeta con impuesto.
struct Shop {
    std::string iva16, iva8, exento, cafe, pan, refresco, regalo;
};

Shop build_shop(Env& e, bool with_fiscal = true) {
    Shop s;
    s.cafe = e.product("Café", 3500, "Bebidas");
    s.pan = e.product("Pan", 1850, "Panadería");
    s.refresco = e.product("Refresco", 2200, "Bebidas frías");
    s.regalo = e.product("Regalo", 1000, "Otros");
    s.iva16 = e.new_tax("IVA", 1600);
    s.iva8 = e.new_tax("IVA", 800);
    s.exento = e.new_tax("Exento", 0);
    TEST_CHECK(e.tax->set_category_tax("Bebidas", s.iva16).is_success(), "Impuesto de categoría");
    TEST_CHECK(e.tax->set_product_tax(s.cafe, "", "90101501", "H87").is_success(), "Claves del café");
    TEST_CHECK(e.tax->set_product_tax(s.pan, s.exento, "", "").is_success(), "Impuesto del pan");
    TEST_CHECK(e.tax->set_product_tax(s.refresco, s.iva8, "50202306", "").is_success(), "Impuesto del refresco");
    TEST_CHECK(e.settings->set_card_surcharge_config(406, Money::from_cents(400)).is_success(), "Cargo por tarjeta");
    TEST_CHECK(e.tax->set_surcharge_tax({s.iva16, "84111506", "E48"}).is_success(), "Impuesto del cargo");
    if (with_fiscal) TEST_CHECK(e.tax->set_fiscal_data(sample_fiscal()).is_success(), "Datos fiscales");
    CreatePromotionDto promo;
    promo.name = "2x1 Refresco"; promo.kind = "NXM"; promo.buy_qty = 2; promo.pay_qty = 1;
    promo.scope_kind = "PRODUCT"; promo.product_ids = {s.refresco};
    TEST_CHECK(e.promo->create_promotion(promo).is_success(), "Promoción");
    TEST_CHECK(e.shift->open_shift("reg-01", Money::from_cents(50000)).is_success(), "Abrir turno");
    return s;
}

// Venta 1 (tarjeta): ejemplo del plan. Venta 2 (efectivo): un café y un producto sin impuesto.
std::pair<std::string, std::string> two_sales(Env& e, const Shop& s) {
    e.add(s.cafe, 2);
    e.add(s.pan);
    e.add(s.refresco, 2);
    TEST_CHECK(e.cart->set_manual_discount({ManualDiscountKind::Amount, 1000, "Cliente frecuente", "", ""}).is_success(), "Descuento");
    const std::string first = e.sell(PaymentMethod::Tarjeta, "b22-1");
    e.add(s.regalo);
    e.add(s.cafe);
    const std::string second = e.sell(PaymentMethod::Efectivo, "b22-2");
    return {first, second};
}

// ---------------------------------------------------------------------------------------------------- configuración
void test_config() {
    Env e;
    // Datos fiscales: todo o nada, validación genérica
    auto empty = e.tax->get_fiscal_data();
    TEST_CHECK(empty.is_success() && empty.value().empty(), "Sin datos al empezar");
    auto bad = [&](FiscalDataDto d, const std::string& what) {
        auto r = e.tax->set_fiscal_data(d);
        TEST_CHECK(r.error_code() == ErrorCode::InvalidInput && !r.error_message().empty(), what + ": " + r.error_message());
        TEST_CHECK(e.tax->get_fiscal_data().value().empty(), what + ": no se guardó");
    };
    { auto d = sample_fiscal(); d.legal_name = "  "; bad(d, "Falta razón social"); }
    { auto d = sample_fiscal(); d.tax_id = ""; bad(d, "Falta identificador"); }
    { auto d = FiscalDataDto{}; d.postal_code = "123"; bad(d, "Solo código postal"); }
    { auto d = sample_fiscal(); d.tax_id = "AB"; bad(d, "Identificador corto"); }
    { auto d = sample_fiscal(); d.tax_id = std::string(31, 'A'); bad(d, "Identificador largo"); }
    { auto d = sample_fiscal(); d.tax_id = "ABC;123"; bad(d, "Signo no permitido"); }
    { auto d = sample_fiscal(); d.tax_id = "ABC\n123"; bad(d, "Salto de línea"); }
    { auto d = sample_fiscal(); d.tax_id = "ABC×123"; bad(d, "Signo de multiplicar"); }
    { auto d = sample_fiscal(); d.tax_id = "AB\xC3"; bad(d, "UTF-8 roto"); }
    { auto d = sample_fiscal(); d.tax_id_label = "R"; bad(d, "Nombre del identificador corto"); }
    { auto d = sample_fiscal(); d.legal_name = std::string(151, 'a'); bad(d, "Razón social larga"); }
    { auto d = sample_fiscal(); d.tax_regime = std::string(101, 'a'); bad(d, "Régimen largo"); }
    { auto d = sample_fiscal(); d.address = std::string(201, 'a'); bad(d, "Dirección larga"); }
    { auto d = sample_fiscal(); d.postal_code = "1234567890123"; bad(d, "Código postal largo"); }
    { auto d = sample_fiscal(); d.postal_code = "96.536"; bad(d, "Código postal con punto"); }
    // Identificadores de varios países: acentos, Ñ, Ü, &, guion, punto, diagonal
    for (const char* id : {"ÑAÑ&010101AB1", "ÁÉÍÓÚÜ 123", "ESB-1234567.8/9", "Łódź 123", "ΑΒΓ123456"}) {
        auto d = sample_fiscal();
        d.tax_id = id;
        auto r = e.tax->set_fiscal_data(d);
        TEST_CHECK(r.is_success() && e.tax->get_fiscal_data().value().tax_id == id, std::string("Identificador válido: ") + id + " " + r.error_message());
    }
    auto d = sample_fiscal();
    d.tax_id = "  ÑAÑ&010101AB1  ";
    TEST_CHECK(e.tax->set_fiscal_data(d).is_success() && e.tax->get_fiscal_data().value().tax_id == "ÑAÑ&010101AB1", "Recorta espacios");
    const std::string audit = e.last_audit("FISCAL_DATA_UPDATED");
    TEST_CHECK(has(audit, "antes [RFC: ΑΒΓ123456") && has(audit, "ahora [RFC: ÑAÑ&010101AB1") && has(audit, "La Peña"), "Antes y ahora: " + audit);
    TEST_CHECK(e.tax->set_fiscal_data(FiscalDataDto{}).is_success() && e.tax->get_fiscal_data().value().empty() &&
                   has(e.last_audit("FISCAL_DATA_UPDATED"), "ahora [sin datos]"), "Borrar todo");

    // B22b: identificadores de cualquier escritura, con sus dígitos y marcas combinantes
    const std::vector<std::pair<const char*, std::string>> scripts = {
        {"árabe", "\u0627\u0644\u0631\u0642\u0645 \u0661\u0662\u0663\u0664\u0665 12345"},
        {"hebreo", "\u05D7.\u05E4. 514123456"},
        {"chino", "\u7EDF\u4E00\u4EE3\u780191310000MA1FL"},
        {"japonés", "\u6CD5\u4EBA\u756A\u53F7 \uFF15\uFF18\uFF13 5835"},
        {"coreano", "\uC0AC\uC5C5\uC790 123-45-67890"},
        {"devanagari", "\u091C\u0940\u090F\u0938\u091F\u0940 \u0968\u096D 27AAPFU0939F1ZV"},
        {"tailandés", "\u0E40\u0E25\u0E02\u0E17\u0E35\u0E48 0105558096348"},
        {"30 caracteres chinos", std::string() + "\u4E2D\u4E2D\u4E2D\u4E2D\u4E2D\u4E2D\u4E2D\u4E2D\u4E2D\u4E2D" +
             "\u4E2D\u4E2D\u4E2D\u4E2D\u4E2D\u4E2D\u4E2D\u4E2D\u4E2D\u4E2D" + "\u4E2D\u4E2D\u4E2D\u4E2D\u4E2D\u4E2D\u4E2D\u4E2D\u4E2D\u4E2D"},
        {"30 caracteres de 4 bytes", std::string() + "\U0002000B\U0002000B\U0002000B\U0002000B\U0002000B\U0002000B\U0002000B\U0002000B\U0002000B\U0002000B" +
             "\U0002000B\U0002000B\U0002000B\U0002000B\U0002000B\U0002000B\U0002000B\U0002000B\U0002000B\U0002000B" +
             "\U0002000B\U0002000B\U0002000B\U0002000B\U0002000B\U0002000B\U0002000B\U0002000B\U0002000B\U0002000B"},
    };
    for (const auto& script : scripts) {
        auto d = sample_fiscal();
        d.tax_id = script.second;
        d.tax_id_label = "税号";
        d.legal_name = script.second + " " + script.second;
        d.postal_code = "\u0661\u0662\u0663 \uFF14\uFF15";
        auto r = e.tax->set_fiscal_data(d);
        TEST_CHECK(r.is_success(), std::string("Identificador en ") + script.first + ": " + r.error_message());
        auto read = e.tax->get_fiscal_data();
        TEST_CHECK(read.value().tax_id == script.second && read.value().legal_name == d.legal_name, std::string("Se guarda intacto: ") + script.first);
    }
    TEST_CHECK(e.tax->set_fiscal_data(FiscalDataDto{}).is_success(), "Vaciar");
    { auto d = sample_fiscal(); d.tax_id = scripts[7].second + "\u4E2D"; bad(d, "31 caracteres chinos"); }
    { auto d = sample_fiscal(); d.tax_id = scripts[8].second + "\U0002000B"; bad(d, "31 caracteres de 4 bytes"); }
    for (const auto& rejected : std::vector<std::pair<const char*, std::string>>{
             {"control", "\u4E2D\u6587\a123"}, {"control C1", "\u4E2D\u6587\u0085123"}, {"U+200B", "\u4E2D\u6587\u200B123"},
             {"U+200D", "ABC\u200D123"}, {"U+200F", "ABC\u200F123"}, {"U+202E", "\u0627\u0644\u202E123"}, {"U+2028", "ABC\u2028123"},
             {"U+2066", "ABC\u2066123"}, {"U+FEFF", "\uFEFFABC123"}, {"espacio ideográfico", "ABC\u3000123"}, {"coma ancha", "ABC\uFF0C123"},
             {"emoji", "ABC\U0001F600123"}, {"símbolo", "ABC\u00A9123"}, {"uso privado", "ABC\uE000123"}}) {
        auto d = sample_fiscal();
        d.tax_id = rejected.second;
        bad(d, std::string("Identificador con ") + rejected.first);
    }
    for (const char* mark : {"\u200B", "\u202E", "\uFEFF", "\u2066"}) {   // tampoco en los demás textos fiscales
        auto d = sample_fiscal(); d.legal_name = std::string("Raz") + mark + "on"; bad(d, "Razón social con separador invisible");
        d = sample_fiscal(); d.tax_id_label = std::string("RF") + mark; bad(d, "Nombre del identificador con separador invisible");
        d = sample_fiscal(); d.tax_regime = std::string("a") + mark; bad(d, "Régimen con separador invisible");
        d = sample_fiscal(); d.address = std::string("a") + mark; bad(d, "Dirección con separador invisible");
        d = sample_fiscal(); d.postal_code = std::string("96") + mark; bad(d, "Código postal con separador invisible");
        TEST_CHECK(e.tax->create_tax(std::string("IVA") + mark, 100).error_code() == ErrorCode::InvalidInput, "Impuesto con separador invisible");
    }

    // B22b: U+200C y U+200D valen solo entre dos letras o marcas
    {
        const std::string persian = "\u0645\u06CC\u200C\u062E\u0648\u0627\u0647\u0645", conjunct = "\u0915\u094D\u200D\u0937";
        for (const std::string& word : {persian, conjunct}) {
            FiscalDataDto d = sample_fiscal();
            d.tax_id_label = word;
            d.tax_id = word + " 123";
            d.legal_name = word + " " + word + ".";
            d.tax_regime = word;
            d.address = word + " 45";
            d.postal_code = word + " 04";
            TEST_CHECK(e.tax->set_fiscal_data(d).is_success(), "Unificador aceptado: " + word);
            const auto saved = e.tax->get_fiscal_data();
            TEST_CHECK(saved.is_success() && saved.value().tax_id == d.tax_id && saved.value().legal_name == d.legal_name &&
                           saved.value().tax_id_label == word && saved.value().postal_code == d.postal_code, "Se guarda tal cual: " + word);
        }
        TEST_CHECK(e.tax->set_fiscal_data(FiscalDataDto{}).is_success(), "Dejar los datos fiscales vacíos");
        for (const std::string& zw : {std::string("\u200C"), std::string("\u200D")}) {
            const std::string a = "\u0645\u06CC", k = "\u0915\u094D";
            for (const auto& rejected : std::vector<std::pair<const char*, std::string>>{
                     {"al inicio", zw + a + a}, {"al inicio tras espacios", "  " + zw + a + a}, {"al final", a + a + zw},
                     {"al final antes de espacios", a + a + zw + "  "}, {"solo con letras a un lado", a + zw}, {"doble", a + zw + zw + a},
                     {"los dos juntos", a + "\u200C\u200D" + a}, {"antes de un dígito", a + zw + "123"}, {"después de un dígito", "123" + zw + a},
                     {"antes de un dígito persa", a + zw + "\u06F1\u06F2"}, {"después de un dígito devanagari", "\u0967" + zw + k},
                     {"junto a un espacio", a + zw + " " + a}, {"junto a un guion", a + "-" + zw + a}, {"junto a un punto", a + zw + "." + a},
                     {"seguido de U+200B", a + zw + "\u200B" + a}, {"junto a un selector de variación", a + zw + "\uFE0F" + a},
                     {"junto a U+034F", a + "\u034F" + zw + a}, {"junto a un relleno del Hangul", a + zw + "\u3164" + a}}) {
                auto d = sample_fiscal(); d.tax_id = rejected.second;
                bad(d, std::string("Identificador con unificador ") + rejected.first);
                d = sample_fiscal(); d.legal_name = rejected.second;
                bad(d, std::string("Razón social con unificador ") + rejected.first);
            }
            { auto d = sample_fiscal(); d.tax_id_label = a + zw; bad(d, "Nombre del identificador"); }
            { auto d = sample_fiscal(); d.tax_regime = zw + a; bad(d, "Régimen"); }
            { auto d = sample_fiscal(); d.address = a + zw + " 1"; bad(d, "Dirección"); }
            { auto d = sample_fiscal(); d.postal_code = "96" + zw + "100"; bad(d, "Código postal"); }
            TEST_CHECK(e.tax->create_tax("IVA" + zw, 100).error_code() == ErrorCode::InvalidInput &&
                           e.tax->create_tax("IVA" + zw + "2", 100).error_code() == ErrorCode::InvalidInput, "Impuesto con unificador mal puesto");
        }
        {   // el unificador cuenta como carácter para el límite: 30 caben y 31 no
            std::string id;
            for (int i = 0; i < 14; ++i) id += "\u0645";
            auto d = sample_fiscal(); d.tax_id = id + "\u200C" + id + "\u0645";
            TEST_CHECK(e.tax->set_fiscal_data(d).is_success(), "30 caracteres con unificador");
            TEST_CHECK(e.tax->set_fiscal_data(FiscalDataDto{}).is_success(), "Dejar los datos fiscales vacíos");
            d.tax_id += "\u0645";
            bad(d, "31 caracteres con unificador");
        }
        Env other;   // aparte, para no alterar los impuestos que se cuentan abajo
        const std::string cup = other.product("Cafe", 3500, "Bebidas");
        const std::string joined_tax = other.new_tax(persian, 100);
        TEST_CHECK(other.tax->set_product_tax(cup, joined_tax, persian, conjunct).is_success(), "Nombre de impuesto y claves con unificador");
        TEST_CHECK(other.tax->set_product_tax(cup, joined_tax, "12\u200D34", "").error_code() == ErrorCode::InvalidInput &&
                       other.tax->set_product_tax(cup, joined_tax, "", conjunct + "\u200D").error_code() == ErrorCode::InvalidInput,
                   "Claves con unificador mal puesto");
    }

    // B22b: los unificadores valen solo en las escrituras que los usan, y los caracteres que no se ven se rechazan
    {
        const auto accepted = [&](const std::string& text, const std::string& what) {
            auto d = sample_fiscal();
            d.legal_name = text;
            d.tax_id = text;
            TEST_CHECK(e.tax->set_fiscal_data(d).is_success(), "Aceptado: " + what);
            TEST_CHECK(e.tax->get_fiscal_data().value().tax_id == text, "Guardado tal cual: " + what);
            TEST_CHECK(e.tax->set_fiscal_data(FiscalDataDto{}).is_success(), "Dejar los datos fiscales vacíos");
        };
        const auto rejected = [&](const std::string& text, const std::string& what) {
            auto d = sample_fiscal(); d.tax_id = text; bad(d, "Identificador con " + what);
            d = sample_fiscal(); d.legal_name = text; bad(d, "Razón social con " + what);
        };
        const std::string zwnj = "\u200C", zwj = "\u200D";
        // una letra de cada escritura pedida (y una cursiva y una con virama de las demás), dos veces
        for (const auto& s : std::vector<std::pair<const char*, std::string>>{
                 {"árabe", "\u0645"}, {"siríaco", "\u0712"}, {"nko", "\u07CA"}, {"mongol", "\u1820"}, {"devanagari", "\u0915"},
                 {"bengalí", "\u0995"}, {"gurmukhi", "\u0A15"}, {"gujarati", "\u0A95"}, {"oriya", "\u0B15"}, {"tamil", "\u0B95"},
                 {"telugu", "\u0C15"}, {"canarés", "\u0C95"}, {"malayalam", "\u0D15"}, {"cingalés", "\u0D9A"},
                 {"adlam", "\U0001E900"}, {"birmano", "\u1000"}}) {
            for (const std::string& zw : {zwnj, zwj}) accepted(s.second + zw + s.second + s.second, std::string("unificador en ") + s.first);
        }
        accepted("\u062E\u0627\u0646\u0647\u0654\u200C\u0647\u0627", "persa con hamza (marca heredada) antes del unificador");
        accepted("\u0645\u064E\u0651\u200C\u0645", "árabe con dos marcas heredadas antes del unificador");
        accepted("\u0915\u094D\u200D\u0937 \u0645\u06CC\u200C\u062E", "dos escrituras en palabras separadas");
        for (const std::string& zw : {zwnj, zwj}) {
            for (const auto& r : std::vector<std::pair<const char*, std::string>>{
                     {"ABC", "AB" + zw + "C"}, {"latín acentuado", "\u00D1" + zw + "a\u00D1"}, {"latín con marca heredada", "e\u0301" + zw + "e"},
                     {"griego", "\u0391" + zw + "\u0392\u0393"}, {"cirílico", "\u0410" + zw + "\u0411\u0412"},
                     {"hebreo", "\u05D0" + zw + "\u05D1\u05D2"}, {"chino", "\u4E2D" + zw + "\u6587\u5B57"},
                     {"japonés", "\u30AB" + zw + "\u30AD\u30AF"}, {"coreano", "\uD55C" + zw + "\uAE00\uAE00"},
                     {"árabe y devanagari", "\u0645" + zw + "\u0915\u0915"}, {"devanagari y bengalí", "\u0915" + zw + "\u0995\u0995"},
                     {"árabe y latín", "\u0645" + zw + "AB"}, {"latín y árabe", "AB" + zw + "\u0645"},
                     {"marca heredada sobre latín antes de árabe", "a\u0654" + zw + "\u0645"},
                     {"marca heredada sin letra", "\u0654" + zw + "\u0645\u0645"},
                     {"marca heredada después del unificador", "\u0645" + zw + "\u0654\u0645"},
                     {"alargamiento árabe", "\u0645\u0640" + zw + "\u0645"}}) {
                rejected(r.second, std::string("unificador en ") + r.first);
            }
        }
        rejected("\u0D28\u0D4D\u200D", "chillu antiguo del malayalam al final");
        accepted("\u0D05\u0D35\u0D7B", "chillu propio del malayalam");
        for (const char* hidden : {"\u00AD", "\u034F", "\u061C", "\u115F", "\u1160", "\u17B4", "\u180B", "\u180E", "\u180F", "\u2060",
                                   "\u2065", "\u206F", "\u3164", "\uFE00", "\uFE0F", "\uFFA0", "\U0001D173", "\U000E0001",
                                   "\U000E0100", "\U000E01EF"}) {
            const std::string h = hidden, what = "carácter invisible " + std::to_string(static_cast<unsigned char>(h[0])) + "/" + h;
            rejected("ABC" + h, what);
            rejected(h + "ABC", what);
            rejected("\u0645" + h + "\u0645\u0645", what);
            auto d = sample_fiscal(); d.tax_id_label = "RF" + h; bad(d, what);
            d = sample_fiscal(); d.tax_regime = "a" + h; bad(d, what);
            d = sample_fiscal(); d.address = "a" + h; bad(d, what);
            d = sample_fiscal(); d.postal_code = "96" + h; bad(d, what);
            TEST_CHECK(e.tax->create_tax("IVA" + h, 100).error_code() == ErrorCode::InvalidInput, "Impuesto con " + what);
        }
    }

    // Impuestos
    TEST_CHECK(e.tax->list_taxes(true).value().empty(), "Sin impuestos al empezar");
    const std::string iva = e.new_tax("IVA", 1600);
    TEST_CHECK(e.tax->create_tax("iva", 1600).error_code() == ErrorCode::Conflict, "Mismo nombre y tasa");
    TEST_CHECK(e.tax->create_tax("IVA", 800).is_success(), "Mismo nombre, otra tasa");
    for (const std::string& name : {std::string(""), std::string("   "), std::string(31, 'a'), std::string("a\tb")}) {
        TEST_CHECK(e.tax->create_tax(name, 100).error_code() == ErrorCode::InvalidInput, "Nombre inválido");
    }
    TEST_CHECK(e.tax->create_tax("x", -1).error_code() == ErrorCode::InvalidInput && e.tax->create_tax("x", 10001).error_code() == ErrorCode::InvalidInput, "Tasa inválida");
    TEST_CHECK(e.tax->update_tax("no-existe", "x", 1).error_code() == ErrorCode::NotFound, "Editar inexistente");
    TEST_CHECK(e.tax->update_tax(iva, "IVA", 800).error_code() == ErrorCode::Conflict, "Editar a un duplicado");
    TEST_CHECK(e.audits("TAX_CREATED") == 2, "Bitácora de alta");

    // Uso y desactivación
    const std::string cafe = e.product("Café", 3500, "Bebidas");
    const std::string te = e.product("Té", 3000, "Bebidas");
    CreateComboDto combo;
    combo.sku = "CMB"; combo.name = "Combo"; combo.category = "Combos"; combo.price = Money::from_cents(5000);
    combo.components = {{cafe, "", 1}, {te, "", 1}};
    auto made = e.promo->create_combo(combo);
    TEST_CHECK(made.is_success(), "Combo: " + made.error_message());
    TEST_CHECK(e.tax->set_product_tax(cafe, iva, "k1", "k2").is_success() && e.tax->set_product_tax(te, iva, "", "").is_success() &&
                   e.tax->set_product_tax(made.value().product_id, iva, "", "").is_success(), "Asignar");
    TEST_CHECK(e.tax->set_category_tax("Bebidas", iva).is_success() && e.tax->set_surcharge_tax({iva, "", ""}).is_success(), "Categoría y cargo");
    auto usage = e.tax->get_tax_usage(iva);
    TEST_CHECK(usage.is_success() && usage.value().products == 2 && usage.value().combos == 1 && usage.value().categories == 1 &&
                   usage.value().card_surcharge, "Uso");
    auto off = e.tax->set_tax_active(iva, false);
    TEST_CHECK(off.error_code() == ErrorCode::InvalidState &&
                   off.error_message() == "No se puede desactivar «IVA 16 %»: está en uso en 2 productos, 1 categoría, 1 combo y el cargo por tarjeta. Cambie primero esas asignaciones.",
               "Mensaje de uso: " + off.error_message());
    TEST_CHECK(e.audits("TAX_DEACTIVATED") == 0, "No se desactivó");
    TEST_CHECK(e.tax->update_tax(iva, "IVA general", 1650).is_success(), "Editar la tasa de un impuesto en uso");
    TEST_CHECK(has(e.last_audit("TAX_UPDATED"), "antes IVA 16 %; ahora IVA general 16.5 %"), "Antes y después: " + e.last_audit("TAX_UPDATED"));
    TEST_CHECK(e.tax->set_product_tax(cafe, "", "", "").is_success() && e.tax->set_product_tax(te, "", "", "").is_success() &&
                   e.tax->set_product_tax(made.value().product_id, "", "", "").is_success() && e.tax->set_category_tax("Bebidas", "").is_success() &&
                   e.tax->set_surcharge_tax({}).is_success(), "Quitar asignaciones");
    TEST_CHECK(e.tax->set_tax_active(iva, false).is_success() && e.audits("TAX_DEACTIVATED") == 1, "Ya se puede desactivar");
    TEST_CHECK(e.tax->set_tax_active(iva, false).is_success() && e.audits("TAX_DEACTIVATED") == 1, "Repetir no duplica la bitácora");
    TEST_CHECK(e.tax->list_taxes(false).value().size() == 1 && e.tax->list_taxes(true).value().size() == 2, "Inactivos aparte");
    TEST_CHECK(e.tax->set_product_tax(cafe, iva, "", "").error_code() == ErrorCode::InvalidState &&
                   e.tax->set_category_tax("Bebidas", iva).error_code() == ErrorCode::InvalidState &&
                   e.tax->set_surcharge_tax({iva, "", ""}).error_code() == ErrorCode::InvalidState, "No se asigna uno desactivado");
    TEST_CHECK(e.tax->set_tax_active(iva, true).is_success() && e.audits("TAX_ACTIVATED") == 1, "Reactivar");
    TEST_CHECK(e.tax->set_category_tax("Nada", iva).error_code() == ErrorCode::NotFound, "Categoría inexistente");
    TEST_CHECK(e.tax->set_product_tax("no-existe", "", "", "").error_code() == ErrorCode::NotFound &&
                   e.tax->get_product_tax("no-existe").error_code() == ErrorCode::NotFound, "Producto inexistente");
    for (const std::string& key : {std::string(21, '1'), std::string("a\nb")}) {
        TEST_CHECK(e.tax->set_product_tax(cafe, "", key, "").error_code() == ErrorCode::InvalidInput &&
                       e.tax->set_product_tax(cafe, "", "", key).error_code() == ErrorCode::InvalidInput &&
                       e.tax->set_surcharge_tax({"", key, ""}).error_code() == ErrorCode::InvalidInput &&
                       e.tax->set_surcharge_tax({"", "", key}).error_code() == ErrorCode::InvalidInput, "Clave inválida");
    }
    TEST_CHECK(e.tax->set_category_tax("Bebidas", iva).is_success(), "Categoría");
    auto of_cafe = e.tax->get_product_tax(cafe);
    TEST_CHECK(of_cafe.is_success() && of_cafe.value().tax_id.empty() && of_cafe.value().category_tax_label == "IVA general 16.5 %" &&
                   of_cafe.value().effective_tax_label == "IVA general 16.5 %", "Hereda de la categoría");
    TEST_CHECK(e.audits("CATEGORY_TAX_SET") == 3 && e.audits("PRODUCT_TAX_SET") >= 6 && e.audits("SURCHARGE_TAX_SET") == 2, "Bitácoras");
    TEST_CHECK(e.tax->list_category_taxes().value().size() == 2, "Categorías de los productos");

    // Permisos
    e.user_with("inventario_b22", {"inventory.manage_products"});
    e.user_with("cajero_b22", {"pos.sell"});
    e.login("inventario_b22", kUserPwd);
    TEST_CHECK(e.tax->list_taxes().is_success() && e.tax->get_product_tax(cafe).is_success() &&
                   e.tax->set_product_tax(cafe, iva, "A", "B").is_success(), "inventory.manage_products asigna impuesto y claves");
    TEST_CHECK(e.tax->get_fiscal_data().error_code() == ErrorCode::Forbidden && e.tax->set_fiscal_data(sample_fiscal()).error_code() == ErrorCode::Forbidden &&
                   e.tax->create_tax("z", 1).error_code() == ErrorCode::Forbidden && e.tax->update_tax(iva, "z", 1).error_code() == ErrorCode::Forbidden &&
                   e.tax->set_tax_active(iva, false).error_code() == ErrorCode::Forbidden && e.tax->get_tax_usage(iva).error_code() == ErrorCode::Forbidden &&
                   e.tax->list_category_taxes().error_code() == ErrorCode::Forbidden && e.tax->set_category_tax("Bebidas", "").error_code() == ErrorCode::Forbidden &&
                   e.tax->get_surcharge_tax().error_code() == ErrorCode::Forbidden && e.tax->set_surcharge_tax({}).error_code() == ErrorCode::Forbidden,
               "Sin config.manage no cambia datos fiscales ni impuestos");
    e.login("cajero_b22", kUserPwd);
    TEST_CHECK(e.tax->list_taxes().error_code() == ErrorCode::Forbidden && e.tax->get_product_tax(cafe).error_code() == ErrorCode::Forbidden &&
                   e.tax->set_product_tax(cafe, "", "", "").error_code() == ErrorCode::Forbidden, "El cajero no");
    e.account->logout();
    TEST_CHECK(e.tax->list_taxes().error_code() == ErrorCode::Forbidden, "Sin sesión");
    std::cout << "TaxConfigTest correcto." << std::endl;
}

// ---------------------------------------------------------------------------------------------------- venta, ticket, reembolso, corte y reportes
void test_sale() {
    Env e;
    const Shop s = build_shop(e);
    const auto [first, second] = two_sales(e, s);

    // Instantánea por línea y del cargo
    auto line = [&](const std::string& folio, const std::string& product) {
        return e.text("SELECT si.tax_name || '|' || si.tax_rate_bp || '|' || si.tax_base_cents || '|' || si.tax_cents || '|' || si.tax_product_key || '|' || si.tax_unit_key "
                      "FROM sale_items si JOIN sales s ON s.id = si.sale_id WHERE s.folio = '" + folio + "' AND si.product_name = '" + product + "'");
    };
    TEST_CHECK(line(first, "Café") == "IVA|1600|5489|878|90101501|H87", "Café: " + line(first, "Café"));
    TEST_CHECK(line(first, "Pan") == "Exento|0|1683|0||", "Pan: " + line(first, "Pan"));
    TEST_CHECK(line(first, "Refresco") == "IVA|800|1852|148|50202306|", "Refresco: " + line(first, "Refresco"));
    TEST_CHECK(e.num("SELECT COUNT(*) FROM sale_items WHERE tax_rate_bp IS NULL AND product_name = 'Regalo'") == 1, "Sin impuesto");
    TEST_CHECK(e.text("SELECT surcharge_tax_name || '|' || surcharge_tax_rate_bp || '|' || surcharge_tax_base_cents || '|' || surcharge_tax_cents || '|' || "
                      "surcharge_product_key || '|' || surcharge_unit_key FROM sales WHERE folio = '" + first + "'") == "IVA|1600|697|111|84111506|E48", "Cargo");
    TEST_CHECK(e.num("SELECT total_cents + card_surcharge_cents FROM sales WHERE folio = '" + first + "'") == 10858, "El total cobrado no cambia");
    TEST_CHECK(e.num("SELECT COUNT(*) FROM sale_items WHERE tax_rate_bp IS NOT NULL AND tax_base_cents + tax_cents <> subtotal_cents - discount_cents") == 0, "base + impuesto = neto");
    TEST_CHECK(e.text("SELECT issuer_tax_id || '|' || issuer_legal_name FROM sales WHERE folio = '" + second + "'") == "ÑAÑ&010101AB1|Cafetería La Peña, S.A.", "Emisor en la venta");

    // Ticket
    auto t1 = e.sale->get_ticket(first);
    TEST_CHECK(t1.is_success() && t1.value().tax_lines.size() == 3 && t1.value().untaxed_total.cents() == 0, "Ticket 1");
    for (std::size_t cols : {std::size_t(32), std::size_t(42)}) {
        const std::string txt = t1.value().to_formatted_text(cols);
        for (const auto& l : split_lines(txt)) TEST_CHECK(TicketDto::utf8_column_width(l) <= cols, "Ancho: " + l);
        TEST_CHECK(has(txt, "RFC: ÑAÑ&010101AB1") && txt.find("RFC:") < txt.find("Folio:"), "Identificador en el encabezado:\n" + txt);
        const auto a = txt.find("IVA incluido 16 %:"), b = txt.find("IVA incluido 8 %:"), c = txt.find("Exento incluido 0 %:"), total = txt.find("TOTAL:");
        TEST_CHECK(a != std::string::npos && a < b && b < c && c < total && txt.find("Cargo por pago con tarjeta") < a, "Orden de impuestos:\n" + txt);
        TEST_CHECK(has(txt, "$9.89") && has(txt, "$1.48") && has(txt, "$108.58") && !has(txt, "Sin desglose"), "Importes:\n" + txt);
    }
    auto t2 = e.sale->get_ticket(second);
    const std::string txt2 = t2.value().to_formatted_text(32);
    TEST_CHECK(has(txt2, "IVA incluido 16 %:") && has(txt2, "$4.83") && has(txt2, "Sin desglose:") && has(txt2, "$10.00") &&
                   txt2.find("Sin desglose:") < txt2.find("TOTAL:"), "Sin desglose:\n" + txt2);
    // Nombre de impuesto largo y tasa con decimales: el importe no se corta
    TicketDto longer = t1.value();
    longer.tax_lines = {TicketTaxLineDto{"Impuesto turístico y", 825, Money::from_cents(123456789)}};
    for (std::size_t cols : {std::size_t(32), std::size_t(42)}) {
        const std::string txt = longer.to_formatted_text(cols);
        for (const auto& l : split_lines(txt)) TEST_CHECK(TicketDto::utf8_column_width(l) <= cols, "Ancho largo: " + l);
        TEST_CHECK(has(txt, "Impuesto turístico y") && has(txt, "8.25 %:") && has(txt, Money::from_cents(123456789).to_string()), "Línea larga:\n" + txt);
    }
    // Sin emisor, el mismo ticket sale sin nada nuevo
    TicketDto plain = t1.value();
    plain.issuer_tax_id.clear();
    const std::string without = plain.to_formatted_text(40);
    TEST_CHECK(!has(without, "RFC") && !has(without, "incluido") && !has(without, "Sin desglose"), "Sin emisor:\n" + without);

    // Reembolso parcial en la misma proporción
    auto detail = e.refund->get_sale_for_refund(first);
    TEST_CHECK(detail.is_success(), "Detalle");
    const std::string cafe_line = detail.value().lines[0].sale_item_id;
    RefundRequestDto req;
    req.folio = first; req.lines = {{cafe_line, 1, false}}; req.reason = "Pedido equivocado";
    auto preview = e.refund->preview_refund(req);
    TEST_CHECK(preview.is_success() && e.num("SELECT COUNT(*) FROM refund_items") == 0, "La vista previa no escribe");
    auto r1 = e.refund->refund_sale(req);
    TEST_CHECK(r1.is_success() && r1.value().amount.cents() == 3183, "Reembolso 1: " + r1.error_message());
    TEST_CHECK(e.text("SELECT tax_base_cents || '|' || tax_cents FROM refund_items") == "2744|439", "Base e impuesto devueltos: " + e.text("SELECT tax_base_cents || '|' || tax_cents FROM refund_items"));

    // La instantánea no cambia al editar impuestos, claves, categorías ni datos fiscales
    const std::string ticket_before = e.sale->get_ticket(first).value().to_formatted_text(42);
    const std::string invoice_before = e.invoice->get_sale_invoice_document(first).value().to_formatted_text(42);
    TEST_CHECK(e.tax->update_tax(s.iva16, "Otro", 100).is_success() && e.tax->set_product_tax(s.cafe, s.exento, "otra", "otra").is_success() &&
                   e.tax->set_category_tax("Bebidas", s.exento).is_success(), "Cambios de configuración");
    auto other = sample_fiscal(); other.tax_id = "NUEVO123"; other.legal_name = "Otra razón";
    TEST_CHECK(e.tax->set_fiscal_data(other).is_success(), "Otros datos fiscales");
    TEST_CHECK(e.sale->get_ticket(first).value().to_formatted_text(42) == ticket_before, "El ticket no cambia");
    TEST_CHECK(e.invoice->get_sale_invoice_document(first).value().to_formatted_text(42) == invoice_before, "Los datos para facturar no cambian");
    RefundRequestDto req2 = req;
    auto r2 = e.refund->refund_sale(req2);
    TEST_CHECK(r2.is_success() && r2.value().amount.cents() == 3184, "Reembolso 2");
    TEST_CHECK(e.num("SELECT SUM(tax_base_cents) FROM refund_items") == 5489 && e.num("SELECT SUM(tax_cents) FROM refund_items") == 878, "Devolver todo cuadra");
    // Una venta nueva usa la configuración nueva (y el combo, la suya)
    CreateComboDto combo;
    combo.sku = "CMB"; combo.name = "Desayuno"; combo.category = "Bebidas"; combo.price = Money::from_cents(4500);
    combo.components = {{s.cafe, "", 1}, {s.pan, "", 1}};
    auto made = e.promo->create_combo(combo);
    TEST_CHECK(made.is_success() && e.tax->set_product_tax(made.value().product_id, s.iva8, "COMBO", "").is_success(), "Combo");
    e.add(made.value().product_id);
    const std::string third = e.sell(PaymentMethod::Efectivo, "b22-3");
    TEST_CHECK(line(third, "Desayuno") == "IVA|800|4167|333|COMBO|", "El impuesto lo da el combo: " + line(third, "Desayuno"));

    // Corte: ventas del turno y reembolsos del turno
    auto pre = e.shift->preview_closeout();
    TEST_CHECK(pre.is_success(), "Corte: " + pre.error_message());
    auto row = [](const std::vector<ShiftTaxRowDto>& rows, const std::string& name, std::int64_t rate) {
        for (const auto& x : rows) if (x.name == name && x.rate_bp == rate) return x;
        return ShiftTaxRowDto{};
    };
    const auto iva16 = row(pre.value().taxes, "IVA", 1600), iva8 = row(pre.value().taxes, "IVA", 800), zero = row(pre.value().taxes, "Exento", 0);
    TEST_CHECK(pre.value().taxes.size() == 3 && iva16.base.cents() == 9203 && iva16.tax.cents() == 1472 && iva16.refunded_base.cents() == 5489 &&
                   iva16.refunded_tax.cents() == 878, "Corte 16 %");
    TEST_CHECK(iva8.base.cents() == 1852 + 4167 && iva8.tax.cents() == 148 + 333 && zero.base.cents() == 1683 && zero.tax.cents() == 0, "Corte 8 % y 0 %");
    TEST_CHECK(pre.value().untaxed_sales.cents() == 1000 && pre.value().untaxed_refunds.cents() == 0, "Corte sin desglose");
    std::int64_t taxed = 0;
    for (const auto& x : pre.value().taxes) taxed += x.base.cents() + x.tax.cents();
    TEST_CHECK(taxed + pre.value().untaxed_sales.cents() == pre.value().net_sales.cents() + pre.value().card_surcharges.cents(), "Corte cuadra con lo cobrado");
    auto closed = e.shift->close_shift_with_count(pre.value().shift_id, pre.value().expected_cash, "");
    TEST_CHECK(closed.is_success() && closed.value().taxes.size() == 3, "Cierre: " + closed.error_message());
    e.exec("UPDATE sale_items SET tax_base_cents = 0, tax_cents = 0");   // la instantánea no depende de las líneas
    auto stored = e.shift->get_closeout(pre.value().shift_id);
    TEST_CHECK(stored.is_success() && row(stored.value().taxes, "IVA", 1600).base.cents() == 9203 && stored.value().untaxed_sales.cents() == 1000, "Instantánea del corte");

    // Reportes (se rehace el escenario sin tocar las líneas)
    Env f;
    const Shop g = build_shop(f);
    const auto [a, b] = two_sales(f, g);
    auto fdetail = f.refund->get_sale_for_refund(a);
    RefundRequestDto fr; fr.folio = a; fr.lines = {{fdetail.value().lines[0].sale_item_id, 1, false}}; fr.reason = "Pedido equivocado";
    TEST_CHECK(f.refund->refund_sale(fr).is_success(), "Reembolso");
    f.exec("UPDATE sales SET created_at = '2026-05-10 09:00:00'");
    auto day = f.report->sales_by_day("2026-05-10", "2026-05-10");
    TEST_CHECK(day.is_success() && day.value().rows.size() == 1, "Por día");
    for (const SalesTotalsDto* t : {&day.value().totals}) {
        TEST_CHECK(t->net.cents() == 14550 && t->tax_base.cents() == 12041 && t->tax_amount.cents() == 1509 && t->untaxed_net.cents() == 1000 &&
                       t->tax_base.cents() + t->tax_amount.cents() + t->untaxed_net.cents() == t->net.cents() &&
                       t->surcharge_tax_base.cents() == 697 && t->surcharge_tax_amount.cents() == 111 && t->payments_mismatch_cents == 0, "Totales por día");
    }
    const auto& d0 = day.value().rows[0];
    TEST_CHECK(d0.tax_base.cents() + d0.tax_amount.cents() + d0.untaxed_net.cents() == d0.net.cents() && d0.surcharge_tax_base.cents() == 697, "Fila por día");
    auto taxes = f.report->taxes_summary("2026-05-10", "2026-05-10");
    TEST_CHECK(taxes.is_success() && taxes.value().rows.size() == 3, "Reporte de impuestos: " + taxes.error_message());
    const auto& tr = taxes.value();
    TEST_CHECK(tr.rows[0].name == "IVA" && tr.rows[0].rate_bp == 1600 && tr.rows[0].amount.cents() == 10675 && tr.rows[0].base.cents() == 9203 &&
                   tr.rows[0].tax.cents() == 1472 && tr.rows[0].refunded_base.cents() == 2744 && tr.rows[0].refunded_tax.cents() == 439, "16 %");
    TEST_CHECK(tr.rows[1].rate_bp == 800 && tr.rows[1].amount.cents() == 2000 && tr.rows[2].rate_bp == 0 && tr.rows[2].base.cents() == 1683, "8 % y 0 %");
    TEST_CHECK(tr.totals.amount.cents() + tr.untaxed_amount.cents() == day.value().totals.net.cents() + day.value().totals.card_surcharges.cents() &&
                   tr.untaxed_amount.cents() == 1000, "Impuestos cuadran con el neto más los cargos");
    const fs::path csv = f.root / "impuestos.csv";
    auto x = f.report->export_report_csv(ReportKind::Taxes, "2026-05-10", "2026-05-10", csv.u8string());
    TEST_CHECK(x.is_success(), "CSV de impuestos: " + x.error_message());
    const std::string want =
        "\xEF\xBB\xBFImpuesto,Tasa (%),Importe con impuesto,Base,Impuesto incluido,Base reembolsada,Impuesto reembolsado\r\n"
        "IVA,16,106.75,92.03,14.72,27.44,4.39\r\n"
        "IVA,8,20.00,18.52,1.48,0.00,0.00\r\n"
        "Exento,0,16.83,16.83,0.00,0.00,0.00\r\n"
        "Sin desglose,,10.00,,,,\r\n"
        "Total,,153.58,127.38,16.20,27.44,4.39\r\n";
    TEST_CHECK(read_file(csv) == want, "CSV de impuestos completo" + difference(read_file(csv), want));
    const fs::path daily = f.root / "dia.csv";
    TEST_CHECK(f.report->export_report_csv(ReportKind::SalesByDay, "2026-05-10", "2026-05-10", daily.u8string()).is_success(), "CSV por día");
    const std::string head = "\xEF\xBB\xBF""Fecha,Ventas,Importe bruto,Descuento,Importe neto,Efectivo,Tarjeta,Transferencia,Cargo por tarjeta,Reembolsos,"
                             "Neto después de reembolsos,Descuento autorizado,Base sin impuesto,Impuesto incluido,Neto sin desglose,"
                             "Base del cargo por tarjeta,Impuesto del cargo por tarjeta\r\n";
    const std::string numbers = ",2,177.50,32.00,145.50,45.00,108.58,0.00,8.08,31.83,113.67,10.00,120.41,15.09,10.00,6.97,1.11\r\n";
    const std::string want_day = head + "2026-05-10" + numbers + "Total" + numbers;
    TEST_CHECK(read_file(daily) == want_day, "CSV por día completo" + difference(read_file(daily), want_day));
    f.user_with("sin_reportes", {"pos.sell"});
    f.login("sin_reportes", kUserPwd);
    TEST_CHECK(f.report->taxes_summary("2026-05-10", "2026-05-10").error_code() == ErrorCode::Forbidden, "Sin reports.view");

    // Sin datos fiscales: se guarda el desglose, pero el ticket sale como siempre
    Env h;
    const Shop k = build_shop(h, false);
    h.add(k.cafe);
    const std::string folio = h.sell(PaymentMethod::Efectivo, "b22-sin");
    auto ticket = h.sale->get_ticket(folio);
    const std::string txt = ticket.value().to_formatted_text(40);
    TEST_CHECK(ticket.value().issuer_tax_id.empty() && !has(txt, "incluido") && !has(txt, "RFC") && !has(txt, "Sin desglose"), "Ticket igual:\n" + txt);
    TEST_CHECK(h.num("SELECT tax_cents FROM sale_items") == 483, "El desglose sí se guarda");
    std::cout << "TaxSaleTest correcto." << std::endl;
}

// ---------------------------------------------------------------------------------------------------- datos para facturar
std::string issuer_json(const std::string& origin) {
    return "{\"origen\": \"" + origin + "\", \"identificador_nombre\": \"RFC\", \"identificador\": \"ÑAÑ&010101AB1\", "
           "\"razon_social\": \"Cafetería La Peña, S.A.\", \"regimen\": \"=601 General\", \"direccion\": \"Av. \\\"Tecnológico\\\" 1\", "
           "\"codigo_postal\": \"96536\"}";
}

void test_export() {
    Env e;
    const Shop s = build_shop(e);
    const auto [first, second] = two_sales(e, s);
    auto detail = e.refund->get_sale_for_refund(first);
    RefundRequestDto req; req.folio = first; req.lines = {{detail.value().lines[0].sale_item_id, 1, false}}; req.reason = "Pedido equivocado";
    TEST_CHECK(e.refund->refund_sale(req).is_success(), "Reembolso");
    e.exec("UPDATE sales SET created_at = '2026-05-10 09:00:00' WHERE folio = '" + first + "'");
    e.exec("UPDATE sales SET created_at = '2026-05-10 10:00:00' WHERE folio = '" + second + "'");

    auto fill = [&](std::string t, const std::string& generated) {
        t = replace_all(t, "{F1}", first);
        t = replace_all(t, "{F2}", second);
        return replace_all(t, "{G}", generated);
    };
    auto normalized_json = [&](const fs::path& p) {   // la hora de generación cambia en cada corrida
        std::string t = read_file(p);
        const std::size_t a = t.find("\"generado\": \"") + 13, b = t.find('"', a);
        TEST_CHECK(a != std::string::npos + 13 && b != std::string::npos && b - a == 19, "Fecha de generación");
        return t.replace(a, b - a, "{G}");
    };

    const std::string concepts1 =
        "       {\"tipo\": \"producto\", \"descripcion\": \"Café\", \"clave_producto\": \"90101501\", \"clave_unidad\": \"H87\", \"cantidad\": 2, "
        "\"precio_unitario_centavos\": 3500, \"bruto_centavos\": 7000, \"descuento_centavos\": 633, \"importe_centavos\": 6367, "
        "\"impuesto\": {\"nombre\": \"IVA\", \"tasa_pb\": 1600, \"base_centavos\": 5489, \"importe_centavos\": 878}, "
        "\"reembolsado\": {\"cantidad\": 1, \"importe_centavos\": 3183, \"base_centavos\": 2744, \"impuesto_centavos\": 439}},\n"
        "       {\"tipo\": \"producto\", \"descripcion\": \"Pan\", \"clave_producto\": \"\", \"clave_unidad\": \"\", \"cantidad\": 1, "
        "\"precio_unitario_centavos\": 1850, \"bruto_centavos\": 1850, \"descuento_centavos\": 167, \"importe_centavos\": 1683, "
        "\"impuesto\": {\"nombre\": \"Exento\", \"tasa_pb\": 0, \"base_centavos\": 1683, \"importe_centavos\": 0}, "
        "\"reembolsado\": {\"cantidad\": 0, \"importe_centavos\": 0, \"base_centavos\": 0, \"impuesto_centavos\": 0}},\n"
        "       {\"tipo\": \"producto\", \"descripcion\": \"Refresco\", \"clave_producto\": \"50202306\", \"clave_unidad\": \"\", \"cantidad\": 2, "
        "\"precio_unitario_centavos\": 2200, \"bruto_centavos\": 4400, \"descuento_centavos\": 2400, \"importe_centavos\": 2000, "
        "\"impuesto\": {\"nombre\": \"IVA\", \"tasa_pb\": 800, \"base_centavos\": 1852, \"importe_centavos\": 148}, "
        "\"reembolsado\": {\"cantidad\": 0, \"importe_centavos\": 0, \"base_centavos\": 0, \"impuesto_centavos\": 0}},\n"
        "       {\"tipo\": \"cargo_tarjeta\", \"descripcion\": \"Cargo por pago con tarjeta\", \"clave_producto\": \"84111506\", \"clave_unidad\": \"E48\", \"cantidad\": 1, "
        "\"precio_unitario_centavos\": 808, \"bruto_centavos\": 808, \"descuento_centavos\": 0, \"importe_centavos\": 808, "
        "\"impuesto\": {\"nombre\": \"IVA\", \"tasa_pb\": 1600, \"base_centavos\": 697, \"importe_centavos\": 111}, "
        "\"reembolsado\": {\"cantidad\": 0, \"importe_centavos\": 0, \"base_centavos\": 0, \"impuesto_centavos\": 0}}\n";
    const std::string totals1 =
        "\"importe_centavos\": 10858, \"base_centavos\": 9721, \"impuesto_centavos\": 1137, \"sin_desglose_centavos\": 0, "
        "\"reembolsado_centavos\": 3183, \"neto_despues_reembolsos_centavos\": 7675";
    const std::string sale1 =
        "    {\"folio\": \"{F1}\", \"fecha\": \"2026-05-10 09:00:00\", \"forma_pago\": \"TARJETA\", \"desglose\": \"completo\",\n"
        "     \"emisor\": " + issuer_json("venta") + ",\n     \"conceptos\": [\n" + concepts1 + "     ],\n     \"totales\": {" + totals1 + "}}";
    const std::string sale2 =
        "    {\"folio\": \"{F2}\", \"fecha\": \"2026-05-10 10:00:00\", \"forma_pago\": \"EFECTIVO\", \"desglose\": \"parcial\",\n"
        "     \"emisor\": " + issuer_json("venta") + ",\n     \"conceptos\": [\n"
        "       {\"tipo\": \"producto\", \"descripcion\": \"Regalo\", \"clave_producto\": \"\", \"clave_unidad\": \"\", \"cantidad\": 1, "
        "\"precio_unitario_centavos\": 1000, \"bruto_centavos\": 1000, \"descuento_centavos\": 0, \"importe_centavos\": 1000, "
        "\"impuesto\": null, \"reembolsado\": {\"cantidad\": 0, \"importe_centavos\": 0, \"base_centavos\": 0, \"impuesto_centavos\": 0}},\n"
        "       {\"tipo\": \"producto\", \"descripcion\": \"Café\", \"clave_producto\": \"90101501\", \"clave_unidad\": \"H87\", \"cantidad\": 1, "
        "\"precio_unitario_centavos\": 3500, \"bruto_centavos\": 3500, \"descuento_centavos\": 0, \"importe_centavos\": 3500, "
        "\"impuesto\": {\"nombre\": \"IVA\", \"tasa_pb\": 1600, \"base_centavos\": 3017, \"importe_centavos\": 483}, "
        "\"reembolsado\": {\"cantidad\": 0, \"importe_centavos\": 0, \"base_centavos\": 0, \"impuesto_centavos\": 0}}\n"
        "     ],\n     \"totales\": {\"importe_centavos\": 4500, \"base_centavos\": 3017, \"impuesto_centavos\": 483, \"sin_desglose_centavos\": 1000, "
        "\"reembolsado_centavos\": 0, \"neto_despues_reembolsos_centavos\": 4500}}";

    // JSON de una venta, completo
    const fs::path j1 = e.root / "venta.json";
    auto x1 = e.invoice->export_sale_invoice_data(first, InvoiceFormat::Json, j1.u8string());
    TEST_CHECK(x1.is_success() && x1.value().file_name == "venta.json" && x1.value().sales_written == 1 && x1.value().concepts_written == 4, "JSON de venta: " + x1.error_message());
    const std::string want_sale =
        "{\n  \"esquema\": \"cafeteria.datos_factura\",\n  \"version\": 1,\n  \"generado\": \"{G}\",\n"
        "  \"alcance\": {\"tipo\": \"venta\", \"folio\": \"{F1}\", \"desde\": \"\", \"hasta\": \"\"},\n"
        "  \"emisor\": " + issuer_json("venta") + ",\n  \"ventas\": [\n" + sale1 + "\n  ],\n"
        "  \"totales\": {" + totals1 + ",\n    \"impuestos\": [{\"nombre\": \"IVA\", \"tasa_pb\": 1600, \"base_centavos\": 6186, \"importe_centavos\": 989}, "
        "{\"nombre\": \"IVA\", \"tasa_pb\": 800, \"base_centavos\": 1852, \"importe_centavos\": 148}, "
        "{\"nombre\": \"Exento\", \"tasa_pb\": 0, \"base_centavos\": 1683, \"importe_centavos\": 0}]}\n}\n";
    TEST_CHECK(normalized_json(j1) == fill(want_sale, "{G}"), "JSON de venta completo" + difference(normalized_json(j1), fill(want_sale, "{G}")));

    // JSON de un rango, completo
    const fs::path j2 = e.root / "rango.json";
    auto x2 = e.invoice->export_range_invoice_data("2026-05-01", "2026-05-31", InvoiceFormat::Json, j2.u8string());
    TEST_CHECK(x2.is_success() && x2.value().sales_written == 2 && x2.value().concepts_written == 6, "JSON de rango: " + x2.error_message());
    const std::string range_totals =
        "\"importe_centavos\": 15358, \"base_centavos\": 12738, \"impuesto_centavos\": 1620, \"sin_desglose_centavos\": 1000, "
        "\"reembolsado_centavos\": 3183, \"neto_despues_reembolsos_centavos\": 12175";
    const std::string want_range =
        "{\n  \"esquema\": \"cafeteria.datos_factura\",\n  \"version\": 1,\n  \"generado\": \"{G}\",\n"
        "  \"alcance\": {\"tipo\": \"rango\", \"folio\": \"\", \"desde\": \"2026-05-01\", \"hasta\": \"2026-05-31\"},\n"
        "  \"emisor\": " + issuer_json("venta") + ",\n  \"ventas\": [\n" + sale1 + ",\n" + sale2 + "\n  ],\n"
        "  \"totales\": {" + range_totals + ",\n    \"impuestos\": [{\"nombre\": \"IVA\", \"tasa_pb\": 1600, \"base_centavos\": 9203, \"importe_centavos\": 1472}, "
        "{\"nombre\": \"IVA\", \"tasa_pb\": 800, \"base_centavos\": 1852, \"importe_centavos\": 148}, "
        "{\"nombre\": \"Exento\", \"tasa_pb\": 0, \"base_centavos\": 1683, \"importe_centavos\": 0}]}\n}\n";
    TEST_CHECK(normalized_json(j2) == fill(want_range, "{G}"), "JSON de rango completo" + difference(normalized_json(j2), fill(want_range, "{G}")));

    // CSV de una venta y de un rango, completos
    const std::string header =
        "\xEF\xBB\xBFTipo de fila,Folio,Fecha,Forma de pago,Nombre del identificador,Identificador,Razón social,Régimen,Dirección,Código postal,"
        "Origen del emisor,Tipo de concepto,Descripción,Clave de producto,Clave de unidad,Cantidad,Precio unitario,Importe bruto,Descuento,Importe,"
        "Impuesto,Tasa (%),Base,Importe del impuesto,Desglose,Piezas reembolsadas,Importe reembolsado,Base reembolsada,Impuesto reembolsado,"
        "Neto después de reembolsos\r\n";
    const std::string who = "RFC,ÑAÑ&010101AB1,\"Cafetería La Peña, S.A.\",'=601 General,\"Av. \"\"Tecnológico\"\" 1\",96536,venta";
    const std::string h1 = "{F1},2026-05-10 09:00:00,Tarjeta," + who, h2 = "{F2},2026-05-10 10:00:00,Efectivo," + who;
    const std::string rows1 =
        "concepto," + h1 + ",producto,Café,90101501,H87,2,35.00,70.00,6.33,63.67,IVA,16,54.89,8.78,completo,1,31.83,27.44,4.39,31.84\r\n"
        "concepto," + h1 + ",producto,Pan,,,1,18.50,18.50,1.67,16.83,Exento,0,16.83,0.00,completo,0,0.00,0.00,0.00,16.83\r\n"
        "concepto," + h1 + ",producto,Refresco,50202306,,2,22.00,44.00,24.00,20.00,IVA,8,18.52,1.48,completo,0,0.00,0.00,0.00,20.00\r\n"
        "concepto," + h1 + ",cargo_tarjeta,Cargo por pago con tarjeta,84111506,E48,1,8.08,8.08,0.00,8.08,IVA,16,6.97,1.11,completo,0,0.00,0.00,0.00,8.08\r\n"
        "total_venta," + h1 + ",,,,,,,,,108.58,,,97.21,11.37,completo,,31.83,27.44,4.39,76.75\r\n";
    const std::string rows2 =
        "concepto," + h2 + ",producto,Regalo,,,1,10.00,10.00,0.00,10.00,,,,,sin_desglose,0,0.00,0.00,0.00,10.00\r\n"
        "concepto," + h2 + ",producto,Café,90101501,H87,1,35.00,35.00,0.00,35.00,IVA,16,30.17,4.83,completo,0,0.00,0.00,0.00,35.00\r\n"
        "total_venta," + h2 + ",,,,,,,,,45.00,,,30.17,4.83,parcial,,0.00,0.00,0.00,45.00\r\n";
    const fs::path c1 = e.root / "venta.csv", c2 = e.root / "rango.csv";
    TEST_CHECK(e.invoice->export_sale_invoice_data(first, InvoiceFormat::Csv, c1.u8string()).is_success(), "CSV de venta");
    TEST_CHECK(e.invoice->export_range_invoice_data("2026-05-10", "2026-05-10", InvoiceFormat::Csv, c2.u8string()).is_success(), "CSV de rango");
    const std::string want_c1 = fill(header + rows1 + "total_general,{F1},,," + who + ",,,,,,,,,108.58,,,97.21,11.37,completo,,31.83,27.44,4.39,76.75\r\n", "");
    const std::string want_c2 = fill(header + rows1 + rows2 + "total_general,,,," + who + ",,,,,,,,,153.58,,,127.38,16.20,parcial,,31.83,27.44,4.39,121.75\r\n", "");
    TEST_CHECK(read_file(c1) == want_c1, "CSV de venta completo" + difference(read_file(c1), want_c1));
    TEST_CHECK(read_file(c2) == want_c2, "CSV de rango completo" + difference(read_file(c2), want_c2));

    // Bitácora: venta o rango y solo el nombre del archivo
    TEST_CHECK(e.audits("INVOICE_DATA_EXPORTED") == 4, "Una por exportación");
    const std::string audit = e.last_audit("INVOICE_DATA_EXPORTED");
    TEST_CHECK(audit == "Datos para facturar del 2026-05-10 al 2026-05-10 exportados a CSV (rango.csv)", "Bitácora de rango: " + audit);
    TEST_CHECK(e.num("SELECT COUNT(*) FROM audit_events WHERE event_type='INVOICE_DATA_EXPORTED' AND details LIKE '%itch b22%'") == 0, "Sin rutas");

    // No sobrescribe sin permiso; errores en lenguaje llano; nada a medias
    TEST_CHECK(e.invoice->export_sale_invoice_data(first, InvoiceFormat::Csv, c1.u8string()).error_code() == ErrorCode::Conflict && read_file(c1) == want_c1, "Sin sobrescribir");
    TEST_CHECK(e.invoice->export_sale_invoice_data(first, InvoiceFormat::Json, c1.u8string(), true).is_success() && read_file(c1)[0] == '{', "Con overwrite");
    TEST_CHECK(e.invoice->export_sale_invoice_data(first, InvoiceFormat::Json, (e.root / "no existe" / "a.json").u8string()).error_code() == ErrorCode::InvalidInput, "Carpeta");
    TEST_CHECK(e.invoice->get_sale_invoice_data("V-NADA").error_code() == ErrorCode::NotFound, "Folio inexistente");

    // Rango sin ventas y rango demasiado largo
    const fs::path j3 = e.root / "vacio.json";
    TEST_CHECK(e.invoice->export_range_invoice_data("2025-01-01", "2025-01-31", InvoiceFormat::Json, j3.u8string()).is_success(), "Rango vacío");
    const std::string want_empty =
        "{\n  \"esquema\": \"cafeteria.datos_factura\",\n  \"version\": 1,\n  \"generado\": \"{G}\",\n"
        "  \"alcance\": {\"tipo\": \"rango\", \"folio\": \"\", \"desde\": \"2025-01-01\", \"hasta\": \"2025-01-31\"},\n"
        "  \"emisor\": " + issuer_json("configuracion_actual") + ",\n  \"ventas\": [],\n"
        "  \"totales\": {\"importe_centavos\": 0, \"base_centavos\": 0, \"impuesto_centavos\": 0, \"sin_desglose_centavos\": 0, "
        "\"reembolsado_centavos\": 0, \"neto_despues_reembolsos_centavos\": 0,\n    \"impuestos\": []}\n}\n";
    TEST_CHECK(normalized_json(j3) == want_empty, "JSON vacío" + difference(normalized_json(j3), want_empty));
    const fs::path c3 = e.root / "vacio.csv";
    TEST_CHECK(e.invoice->export_range_invoice_data("2025-01-01", "2025-01-31", InvoiceFormat::Csv, c3.u8string()).is_success(), "CSV vacío");
    TEST_CHECK(split_lines(read_file(c3)).size() == 2 && has(read_file(c3), ",0.00,,,0.00,0.00,sin_desglose,,0.00,0.00,0.00,0.00"), "CSV en ceros: " + read_file(c3));
    const fs::path j4 = e.root / "largo.json";
    auto too_long = e.invoice->export_range_invoice_data("2025-01-01", "2026-12-31", InvoiceFormat::Json, j4.u8string());
    TEST_CHECK(too_long.error_code() == ErrorCode::InvalidInput && !too_long.error_message().empty() && !fs::exists(j4), "Rango largo: " + too_long.error_message());
    TEST_CHECK(e.invoice->get_range_invoice_data("2026-05-31", "2026-05-01").error_code() == ErrorCode::InvalidInput, "Rango al revés");

    // Origen del emisor: venta sin emisor con configuración actual, rango con varios, y sin datos
    e.exec("UPDATE sales SET issuer_tax_id = '', issuer_tax_id_label = '' WHERE folio = '" + second + "'");
    auto current = e.invoice->get_sale_invoice_data(second);
    TEST_CHECK(current.is_success() && current.value().issuer_origin == IssuerOrigin::CurrentConfig && current.value().issuer.tax_id == "ÑAÑ&010101AB1", "Configuración actual");
    auto mixed = e.invoice->get_range_invoice_data("2026-05-10", "2026-05-10");
    TEST_CHECK(mixed.is_success() && mixed.value().issuer_origin == IssuerOrigin::Mixed && mixed.value().issuer.empty() &&
                   mixed.value().sales[0].issuer_origin == IssuerOrigin::Sale, "Varios emisores");
    auto doc = e.invoice->get_sale_invoice_document(second);
    TEST_CHECK(doc.is_success(), "Comprobante");
    for (std::size_t cols : {std::size_t(32), std::size_t(42)}) {
        const std::string txt = doc.value().to_formatted_text(cols);
        for (const auto& l : split_lines(txt)) TEST_CHECK(TicketDto::utf8_column_width(l) <= cols, "Ancho: " + l);
        TEST_CHECK(has(txt, "DATOS PARA FACTURAR") && has(txt, second) && has(txt, "datos actuales") && has(txt, "Sin desglose") &&
                       has(txt, "$45.00") && has(txt, "$30.17") && has(txt, "$4.83") && has(txt, "no es una") , "Comprobante:\n" + txt);
    }
    TEST_CHECK(e.tax->set_fiscal_data(FiscalDataDto{}).is_success(), "Quitar datos");
    auto none = e.invoice->get_sale_invoice_data(second);
    TEST_CHECK(none.is_success() && none.value().issuer_origin == IssuerOrigin::None && none.value().issuer.empty() &&
                   has(e.invoice->get_sale_invoice_document(second).value().to_formatted_text(42), "sin datos fiscales"), "Sin datos");

    // Permisos
    e.user_with("reimprime_b22", {"pos.reprint"});
    e.user_with("reporta_b22", {"reports.view"});
    e.user_with("vende_b22", {"pos.sell"});
    e.login("reimprime_b22", kUserPwd);
    TEST_CHECK(e.invoice->get_sale_invoice_data(first).is_success() &&
                   e.invoice->get_range_invoice_data("2026-05-10", "2026-05-10").error_code() == ErrorCode::Forbidden &&
                   e.invoice->export_range_invoice_data("2026-05-10", "2026-05-10", InvoiceFormat::Csv, (e.root / "p.csv").u8string()).error_code() == ErrorCode::Forbidden &&
                   !fs::exists(e.root / "p.csv"), "pos.reprint: solo una venta");
    e.login("reporta_b22", kUserPwd);
    TEST_CHECK(e.invoice->get_sale_invoice_data(first).is_success() && e.invoice->get_range_invoice_data("2026-05-10", "2026-05-10").is_success(), "reports.view");
    e.login("vende_b22", kUserPwd);
    TEST_CHECK(e.invoice->get_sale_invoice_data(first).error_code() == ErrorCode::Forbidden &&
                   e.invoice->get_sale_invoice_document(first).error_code() == ErrorCode::Forbidden &&
                   e.invoice->export_sale_invoice_data(first, InvoiceFormat::Csv, (e.root / "q.csv").u8string()).error_code() == ErrorCode::Forbidden, "Sin permiso");
    // B22b: textos de otras escrituras llegan intactos a la base, el ticket, la vista previa, el JSON y el CSV
    Env w;
    FiscalDataDto zh;
    zh.tax_id_label = "\u7EDF\u4E00\u4EE3\u7801";
    zh.tax_id = "\u7EDF91310000MA1FL";
    zh.legal_name = "\u4E0A\u6D77\u73CD\u73E0\u5976\u8336\u6709\u9650\u516C\u53F8";
    zh.address = "\u0634\u0627\u0631\u0639 \u0661\u0662";
    zh.tax_regime = "\u091C\u0940\u090F\u0938\u091F\u0940";
    zh.postal_code = "\uC11C\uC6B8 04524";
    const std::string drink = "\u73CD\u73E0\u5976\u8336\u5927\u676F\u73CD\u73E0\u5976\u8336\u5927\u676F\u73CD\u73E0\u5976\u8336";
    const std::string vat = "\u0636\u0631\u064A\u0628\u0629";
    const std::string cup = w.product(drink, 3500, "Bebidas");
    const std::string vat_id = w.new_tax(vat, 1600);
    TEST_CHECK(w.tax->set_product_tax(cup, vat_id, "\u54C1\u7801-1", "\u676F").is_success(), "Claves en otra escritura");
    TEST_CHECK(w.tax->set_fiscal_data(zh).is_success(), "Datos fiscales en otras escrituras");
    TEST_CHECK(w.shift->open_shift("reg-01", Money::from_cents(0)).is_success(), "Turno");
    w.add(cup, 2);
    const std::string folio = w.sell(PaymentMethod::Efectivo, "b22b-1");
    const fs::path wj = w.root / "z.json", wc = w.root / "z.csv";
    TEST_CHECK(w.invoice->export_sale_invoice_data(folio, InvoiceFormat::Json, wj.u8string()).is_success() &&
                   w.invoice->export_sale_invoice_data(folio, InvoiceFormat::Csv, wc.u8string()).is_success(), "Exportar");
    const std::string json = read_file(wj), csv = read_file(wc);
    for (const std::string& value : {zh.tax_id_label, zh.tax_id, zh.legal_name, zh.address, zh.tax_regime, zh.postal_code, drink, vat,
                                     std::string("\u54C1\u7801-1"), std::string("\u676F")}) {
        TEST_CHECK(has(json, "\"" + value + "\""), "JSON intacto: " + value);
        TEST_CHECK(has(csv, "," + value + ","), "CSV intacto: " + value);
    }
    TEST_CHECK(!has(json, "\u200E") && !has(csv, "\u200E"), "Los archivos no llevan marcas de dirección");
    const auto ticket = w.sale->get_ticket(folio);
    const auto document = w.invoice->get_sale_invoice_document(folio);
    TEST_CHECK(ticket.is_success() && document.is_success(), "Ticket y comprobante");
    for (std::size_t cols : {std::size_t(32), std::size_t(42)}) {
        for (const std::string& text : {ticket.value().to_formatted_text(cols), document.value().to_formatted_text(cols)}) {
            for (const auto& l : split_lines(text)) TEST_CHECK(TicketDto::utf8_column_width(l) <= cols, "Ancho " + std::to_string(cols) + ": " + l);
            TEST_CHECK(has(text, "$70.00") && has(text, "$9.66") && has(text, zh.tax_id) && has(text, "16 %"), "Importes enteros:\n" + text);
        }
    }
    std::cout << "InvoiceExportTest correcto." << std::endl;
}

// ---------------------------------------------------------------------------------------------------- migración sobre ventas previas
void test_migration() {
    Env e(26);
    TEST_CHECK(e.num("SELECT COUNT(*) FROM schema_migrations") == 26, "Base en la versión 26");
    TEST_CHECK(e.shift->open_shift("reg-01", Money::from_cents(10000)).is_success(), "Turno");
    const std::string user = e.account->current_user().value().id;
    const std::string shift_id = e.text("SELECT id FROM shifts");
    const std::string today = e.text("SELECT datetime('now', 'localtime')");
    e.exec("INSERT INTO products (id, sku, name, category, price_cents, is_prepared, is_active, is_combo, created_at) "
           "VALUES ('old-p', 'OLD', 'Antiguo', 'Bebidas', 3000, 0, 1, 0, '2026-01-01 00:00:00')");
    e.exec("INSERT INTO sales (id, folio, shift_id, user_id, total_cents, created_at, cashier_name, card_surcharge_cents) "
           "VALUES ('old-s', 'V-OLD-1', '" + shift_id + "', '" + user + "', 6000, '" + today + "', 'Dueño B22', 500)");
    e.exec("INSERT INTO sale_items (id, sale_id, product_id, product_name, quantity, unit_price_cents, subtotal_cents) "
           "VALUES ('old-i', 'old-s', 'old-p', 'Antiguo', 2, 3000, 6000)");
    e.exec("INSERT INTO payment_records (id, sale_id, payment_method, amount_cents, cash_received_cents, change_cents, created_at) "
           "VALUES ('old-pay', 'old-s', 'TARJETA', 6500, 0, 0, '" + today + "')");
    e.migrate(fs::u8path(SOURCE_MIGRATIONS_DIR));
    e.migrate(fs::u8path(SOURCE_MIGRATIONS_DIR));   // repetible sin duplicar
    TEST_CHECK(e.num("SELECT COUNT(*) FROM schema_migrations") >= 27 && e.num("SELECT COUNT(*) FROM business_fiscal") == 1, "Migración 027 una vez");
    TEST_CHECK(e.num("SELECT COUNT(*) FROM taxes") == 0 && e.num("SELECT COUNT(*) FROM category_tax_defaults") == 0, "No inventa impuestos");
    TEST_CHECK(e.num("SELECT COUNT(*) FROM sale_items WHERE tax_rate_bp IS NULL AND tax_base_cents IS NULL AND tax_cents IS NULL AND tax_name = ''") == 1 &&
                   e.num("SELECT COUNT(*) FROM sales WHERE surcharge_tax_rate_bp IS NULL AND issuer_tax_id = ''") == 1, "Venta previa sin desglose");
    auto ticket = e.sale->get_ticket("V-OLD-1");
    TEST_CHECK(ticket.is_success() && ticket.value().issuer_tax_id.empty() && ticket.value().tax_lines.empty() &&
                   !has(ticket.value().to_formatted_text(40), "incluido") && !has(ticket.value().to_formatted_text(40), "Sin desglose"), "Ticket previo igual");
    const std::string day = today.substr(0, 10);
    auto by_day = e.report->sales_by_day(day, day);
    TEST_CHECK(by_day.is_success() && by_day.value().totals.untaxed_net.cents() == 6000 && by_day.value().totals.tax_base.cents() == 0 &&
                   by_day.value().totals.tax_amount.cents() == 0, "Reporte por día lo indica");
    auto taxes = e.report->taxes_summary(day, day);
    TEST_CHECK(taxes.is_success() && taxes.value().rows.empty() && taxes.value().untaxed_amount.cents() == 6500, "Reporte de impuestos lo indica");
    auto none = e.invoice->get_sale_invoice_data("V-OLD-1");
    TEST_CHECK(none.is_success() && none.value().sales[0].breakdown == BreakdownStatus::None && none.value().issuer_origin == IssuerOrigin::None &&
                   none.value().totals.untaxed.cents() == 6500 && none.value().taxes.empty(), "Datos para facturar sin desglose");
    TEST_CHECK(e.tax->set_fiscal_data(sample_fiscal()).is_success(), "Datos fiscales después");
    auto now = e.invoice->get_sale_invoice_data("V-OLD-1");
    TEST_CHECK(now.value().issuer_origin == IssuerOrigin::CurrentConfig && now.value().sales[0].breakdown == BreakdownStatus::None, "Configuración actual");
    TEST_CHECK(e.sale->get_ticket("V-OLD-1").value().issuer_tax_id.empty(), "El ticket previo sigue igual");
    auto detail = e.refund->get_sale_for_refund("V-OLD-1");
    TEST_CHECK(detail.is_success(), "Detalle previo: " + detail.error_message());
    RefundRequestDto req; req.folio = "V-OLD-1"; req.lines = {{"old-i", 1, false}}; req.reason = "Pedido equivocado";
    auto refunded = e.refund->refund_sale(req);
    TEST_CHECK(refunded.is_success() && e.num("SELECT COUNT(*) FROM refund_items WHERE tax_base_cents IS NULL AND tax_cents IS NULL") == 1, "Reembolso previo: " + refunded.error_message());
    auto shift = e.shift->preview_closeout();
    TEST_CHECK(shift.is_success() && shift.value().taxes.empty() && shift.value().untaxed_sales.cents() == 6500 &&
                   shift.value().untaxed_refunds.cents() == 3000, "Corte sin desglose");
    std::cout << "TaxMigrationTest correcto." << std::endl;
}

} // namespace

int main(int argc, char** argv) {
    const std::string which = argc > 1 ? argv[1] : "all";
    if (which == "domain" || which == "all") test_domain();
    if (which == "config" || which == "all") test_config();
    if (which == "sale" || which == "all") test_sale();
    if (which == "export" || which == "all") test_export();
    if (which == "migration" || which == "all") test_migration();
    std::cout << "[OK] Prueba B22: " << which << std::endl;
    return 0;
}
