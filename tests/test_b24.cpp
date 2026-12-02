// Pruebas B24: datos del cliente que pide la factura (receptor). Sin GUI, sin red y sin escribir ningún .exe.
// Uso: test_b24 receiver | export | migration | golden (golden imprime el comprobante para revisarlo)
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
#include "app/storage/migration_runner.hpp"
#include "app/storage/sqlite_database.hpp"
#include "app/services/mock_services.hpp"
#include "app/services/sqlite_account_service.hpp"
#include "app/services/sqlite_cart_service.hpp"
#include "app/services/sqlite_catalog_service.hpp"
#include "app/services/sqlite_invoice_data_service.hpp"
#include "app/services/sqlite_sale_service.hpp"
#include "app/services/sqlite_shift_service.hpp"
#include "app/services/sqlite_tax_service.hpp"
#include "receiver_golden_b24.hpp"

#define TEST_CHECK(condition, message) \
    do { \
        if (!(condition)) { \
            std::cerr << "\n[FALLO DE PRUEBA B24] " << (message) \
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

namespace {

const char* kOwnerPwd = "Clave-Prueba-Dueno-1";
const char* kUserPwd = "Clave-Usuario-1";

bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

std::string read_file(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

std::vector<std::string> split_lines(const std::string& text) {
    std::vector<std::string> lines;
    std::istringstream in(text);
    std::string l;
    while (std::getline(in, l)) lines.push_back(l);
    return lines;
}

std::string repeat(const std::string& s, int n) {
    std::string out;
    for (int i = 0; i < n; ++i) out += s;
    return out;
}

// La base nueva se crea con sqlite3_open16, así que su texto va en UTF-16: en los bytes del archivo se busca un texto
// ASCII en las dos formas.
bool bytes_contain(const std::string& bytes, const std::string& ascii) {
    std::string wide;
    for (char c : ascii) { wide += c; wide += '\0'; }
    return has(bytes, ascii) || has(bytes, wide);
}

struct Env {
    fs::path root;
    SqliteDatabase db;
    std::shared_ptr<SqliteAccountService> account;
    std::shared_ptr<SqliteCatalogService> catalog;
    std::shared_ptr<SqliteShiftService> shift;
    std::shared_ptr<SqliteCartService> cart;
    std::shared_ptr<SqliteSaleService> sale;
    std::shared_ptr<SqliteTaxService> tax;
    std::shared_ptr<SqliteInvoiceDataService> invoice;
    std::string first, second;   // folios de las dos ventas de prueba

    explicit Env(int max_migration = 0) {
        std::random_device rd;
        std::mt19937_64 gen(rd());
        root = fs::temp_directory_path() / fs::u8path("itch b24 ñ " + std::to_string(gen()));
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
        sale = std::make_shared<SqliteSaleService>(db, account, cart, shift);
        tax = std::make_shared<SqliteTaxService>(db, account);
        invoice = std::make_shared<SqliteInvoiceDataService>(db, account);
        TEST_CHECK(account->create_initial_owner("dueno_b24", "Dueño B24", kOwnerPwd, "dueno@cafeteria-itch.edu.mx").is_success(), "Alta del Dueño");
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
    void owner() { login("dueno_b24", kOwnerPwd); }
    void user_with(const std::string& name, const std::vector<std::string>& permissions) {
        owner();
        auto role = account->create_role({"Rol " + name, "Prueba", permissions});
        TEST_CHECK(role.is_success(), "Rol: " + role.error_message());
        TEST_CHECK(account->create_user({name, name, kUserPwd, role.value().id, name + "@cafeteria-itch.edu.mx"}).is_success(), "Usuario");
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
    std::int64_t events() { return num("SELECT COUNT(*) FROM audit_events WHERE event_type LIKE 'INVOICE_RECEIVER_%'"); }
    // Todas las filas de una tabla, columna por columna. Sin las columnas que añadió la migración 029 (B25): esta prueba
    // comprueba que la migración 028 y las siguientes no cambian lo que ya había; la 029 se prueba en test_b25.
    std::string dump(const std::string& table) {
        const std::string columns = text("SELECT group_concat('quote(' || name || ')', ' || ''|'' || ') FROM pragma_table_info('" + table + "') "
                                         "WHERE name NOT IN ('price_tax_mode', 'tax_added_cents', 'snap_tax_added_cents')");
        return text("SELECT group_concat(" + columns + ", char(10)) FROM " + table);
    }
    std::string frozen() { return dump("sales") + dump("sale_items") + dump("payment_records") + dump("cash_movements"); }

    // Dos ventas: un café con impuesto con tarjeta y un regalo sin impuesto en efectivo.
    // `legacy_schema`: la base es anterior a la migración 029 y el servicio de ventas ya no puede escribir en ella; las
    // dos ventas se insertan con SQL (como las que ya había antes de migrar).
    void sales(bool legacy_schema = false) {
        auto product = [&](const std::string& sku, const std::string& name, std::int64_t price) {
            CreateProductDto p;
            p.sku = sku; p.name = name; p.category = "Bebidas"; p.price = Money::from_cents(price); p.track_stock = false;
            auto r = catalog->create_product(p);
            TEST_CHECK(r.is_success(), "Producto: " + r.error_message());
            return r.value().id;
        };
        const std::string coffee = product("B24-1", "Café", 3500), gift = product("B24-2", "Regalo", 1000);
        auto iva = tax->create_tax("IVA", 1600);
        TEST_CHECK(iva.is_success() && tax->set_product_tax(coffee, iva.value().id, "90101501", "H87").is_success(), "Impuesto");
        FiscalDataDto f;
        f.tax_id_label = "RFC"; f.tax_id = "XAXX010101000"; f.legal_name = "Cafetería de Prueba";
        TEST_CHECK(tax->set_fiscal_data(f).is_success(), "Emisor");
        TEST_CHECK(shift->open_shift("reg-01", Money::from_cents(10000)).is_success(), "Turno");
        auto sell = [&](const std::string& id, int qty, PaymentMethod method, const std::string& key) {
            TEST_CHECK(cart->add_item(id, qty, "").is_success(), "Agregar");
            auto r = sale->confirm_sale(method, Money::from_cents(100000), key);
            TEST_CHECK(r.is_success(), "Vender: " + r.error_message());
            return r.value().folio;
        };
        if (legacy_schema) {
            const std::string shift_id = text("SELECT id FROM shifts"), user_id = account->current_user().value().id;
            auto insert = [&](const std::string& id, const std::string& folio, const std::string& product, const std::string& name,
                              int qty, std::int64_t price, const std::string& method, std::int64_t surcharge) {
                exec("INSERT INTO sales (id, folio, shift_id, user_id, total_cents, created_at, cashier_name, card_surcharge_cents) VALUES ('" +
                     id + "', '" + folio + "', '" + shift_id + "', '" + user_id + "', " + std::to_string(qty * price) + ", '2026-05-10 08:00:00', "
                     "'Dueño B24', " + std::to_string(surcharge) + ")");
                exec("INSERT INTO sale_items (id, sale_id, product_id, product_name, quantity, unit_price_cents, subtotal_cents) VALUES ('" +
                     id + "-i', '" + id + "', '" + product + "', '" + name + "', " + std::to_string(qty) + ", " + std::to_string(price) + ", " +
                     std::to_string(qty * price) + ")");
                exec("INSERT INTO payment_records (id, sale_id, payment_method, amount_cents, cash_received_cents, change_cents, created_at) VALUES ('" +
                     id + "-p', '" + id + "', '" + method + "', " + std::to_string(qty * price + surcharge) + ", 0, 0, '2026-05-10 08:00:00')");
            };
            insert("old-1", "V-C1-00001", coffee, "Café", 2, 3500, "TARJETA", 500);
            insert("old-2", "V-C1-00002", gift, "Regalo", 1, 1000, "EFECTIVO", 0);
            first = "V-C1-00001";
            second = "V-C1-00002";
        } else {
            first = sell(coffee, 2, PaymentMethod::Tarjeta, "b24-1");
            second = sell(gift, 1, PaymentMethod::Efectivo, "b24-2");
        }
        exec("UPDATE sales SET created_at = '2026-05-10 09:00:00' WHERE folio = '" + first + "'");
        exec("UPDATE sales SET created_at = '2026-05-10 10:00:00' WHERE folio = '" + second + "'");
    }
};

InvoiceReceiverDto sample_receiver() {
    InvoiceReceiverDto r;
    r.tax_id_label = "RFC";
    r.tax_id = "PEPJ800101AB1";
    r.legal_name = "Comercial \"La Peña\", S.A.";
    r.postal_code = "01234";
    r.tax_regime = "=601 General";   // empieza como fórmula: el CSV debe neutralizarla
    r.invoice_use = "Gastos en general";
    r.email = "+facturas@peña.com.mx";
    return r;
}

bool same(const InvoiceReceiverDto& a, const InvoiceReceiverDto& b) {
    return a.tax_id_label == b.tax_id_label && a.tax_id == b.tax_id && a.legal_name == b.legal_name && a.postal_code == b.postal_code &&
           a.tax_regime == b.tax_regime && a.invoice_use == b.invoice_use && a.email == b.email;
}

// ---------------------------------------------------------------------------------------------------- receptor
void test_receiver() {
    Env e;
    e.sales();
    const std::string frozen = e.frozen();

    auto none = e.invoice->get_sale_receiver(e.first);
    TEST_CHECK(none.is_success() && none.value().empty() && none.value().can_delete, "Sin datos");
    TEST_CHECK(e.invoice->get_sale_receiver("V-NADA").error_code() == ErrorCode::NotFound &&
                   e.invoice->set_sale_receiver("V-NADA", sample_receiver()).error_code() == ErrorCode::NotFound &&
                   e.invoice->delete_sale_receiver("V-NADA").error_code() == ErrorCode::NotFound, "Folio inexistente");
    TEST_CHECK(e.invoice->delete_sale_receiver(e.first).error_code() == ErrorCode::NotFound, "Nada que borrar");

    // Validación: nada se guarda y el motivo no repite el valor
    auto bad = [&](const InvoiceReceiverDto& r, const std::string& reason, const std::string& what) {
        auto res = e.invoice->set_sale_receiver(e.first, r);
        TEST_CHECK(res.error_code() == ErrorCode::InvalidInput && has(res.error_message(), reason), what + ": " + res.error_message());
        TEST_CHECK(!has(res.error_message(), "ZQX"), what + " no repite el valor: " + res.error_message());
        TEST_CHECK(e.num("SELECT COUNT(*) FROM sale_invoice_receivers") == 0 && e.events() == 0, what + ": no se guardó");
    };
    {
        bad(InvoiceReceiverDto{}, "público en general", "Todo vacío");
        InvoiceReceiverDto only_mail; only_mail.email = "zqx@b.co";
        bad(only_mail, "público en general", "Solo correo");
        for (int missing = 0; missing < 3; ++missing) {
            auto r = sample_receiver();
            (missing == 0 ? r.tax_id_label : missing == 1 ? r.tax_id : r.legal_name) = "   ";
            bad(r, "Sin identificador", "Falta obligatorio " + std::to_string(missing));
        }
        struct Field { std::string InvoiceReceiverDto::*member; const char* name; std::size_t min, max; };
        const std::vector<Field> fields = {
            {&InvoiceReceiverDto::tax_id_label, "El nombre del identificador", 2, 20},
            {&InvoiceReceiverDto::tax_id, "El identificador", 3, 30},
            {&InvoiceReceiverDto::legal_name, "El nombre o razón social", 1, 150},
            {&InvoiceReceiverDto::postal_code, "El código postal", 0, 12},
            {&InvoiceReceiverDto::tax_regime, "El régimen", 0, 100},
            {&InvoiceReceiverDto::invoice_use, "El uso de la factura", 0, 100}};
        for (const auto& f : fields) {
            auto r = sample_receiver();
            r.*(f.member) = repeat("Z", static_cast<int>(f.max) + 1);
            bad(r, std::string(f.name), std::string("Largo: ") + f.name);
            if (f.min > 1) {
                r.*(f.member) = repeat("Z", static_cast<int>(f.min) - 1);
                bad(r, std::string(f.name), std::string("Corto: ") + f.name);
            }
            for (const char* hidden : {"\u200B", "\u202E", "\uFEFF", "\u00AD", "\u3164", "\u200C", "\u0007"}) {
                r.*(f.member) = std::string("ZQX") + hidden + "1";
                bad(r, std::string(f.name) + " tiene caracteres no permitidos.", std::string("Invisible: ") + f.name);
            }
        }
        { auto r = sample_receiver(); r.tax_id = "ZQX,123"; bad(r, "El identificador tiene caracteres no permitidos.", "Coma en el identificador"); }
        { auto r = sample_receiver(); r.postal_code = "ZQX/1"; bad(r, "El código postal tiene caracteres no permitidos.", "Diagonal en el código"); }
        for (const char* mail : {"zqx", "@zqx.co", "zqx@", "zqx@co", "zqx@@b.co", "zqx@b@c.co", "zq x@b.co", "zqx@b .co", "zq,x@b.co",
                                 "zq;x@b.co", "<zqx@b.co>", "\"zqx\"@b.co", "zqx@.co", "zqx@co.", "zqx@b..co", "zqx\u3000x@b.co",
                                 "zqx\u00A0x@b.co"}) {
            auto r = sample_receiver(); r.email = mail;
            bad(r, "El correo no es válido", std::string("Correo ") + mail);
        }
        { auto r = sample_receiver(); r.email = "zqx\u200B@b.co"; bad(r, "El correo tiene caracteres no permitidos.", "Correo con invisible"); }
        { auto r = sample_receiver(); r.email = "a@" + repeat("b", 250) + ".co"; bad(r, "El correo admite hasta 254 caracteres.", "Correo largo"); }
    }

    // Valores aceptados: límites, otras escrituras, correos, y espacios recortados
    {
        std::vector<InvoiceReceiverDto> good;
        InvoiceReceiverDto edge;
        edge.tax_id_label = repeat("L", 20); edge.tax_id = repeat("9", 30); edge.legal_name = repeat("\u4E2D", 150);
        edge.postal_code = repeat("1", 12); edge.tax_regime = repeat("r", 100); edge.invoice_use = repeat("u", 100);
        edge.email = "a@" + repeat("b", 249) + ".co";
        good.push_back(edge);
        InvoiceReceiverDto minimal; minimal.tax_id_label = "ID"; minimal.tax_id = "123"; minimal.legal_name = "A";
        good.push_back(minimal);
        InvoiceReceiverDto scripts;
        scripts.tax_id_label = "\u7A0E\u53F7"; scripts.tax_id = "\u0645\u06CC\u200C\u062E 123"; scripts.legal_name = "\u0915\u094D\u200D\u0937 \uC11C\uC6B8";
        scripts.email = "\u7528\u6237@\u4F8B\u5B50.\u516C\u53F8";
        good.push_back(scripts);
        for (const char* mail : {"a@b.co", "nombre.apellido+x@sub.dominio.mx", "a_b-c'@x.y", ""}) {
            auto r = sample_receiver(); r.email = mail;
            good.push_back(r);
        }
        for (const auto& r : good) {
            auto res = e.invoice->set_sale_receiver(e.first, r);
            TEST_CHECK(res.is_success(), "Aceptado: " + res.error_message());
            TEST_CHECK(same(e.invoice->get_sale_receiver(e.first).value(), r), "Se guarda tal cual");
        }
        auto padded = sample_receiver();
        padded.tax_id = "  " + padded.tax_id + "\t "; padded.email = " " + padded.email + " ";
        TEST_CHECK(e.invoice->set_sale_receiver(e.first, padded).is_success() &&
                       same(e.invoice->get_sale_receiver(e.first).value(), sample_receiver()), "Recorta espacios");
        TEST_CHECK(e.num("SELECT COUNT(*) FROM sale_invoice_receivers") == 1, "Una fila por venta");
        TEST_CHECK(e.invoice->delete_sale_receiver(e.first).is_success() && e.invoice->get_sale_receiver(e.first).value().empty(), "Borrado");
        TEST_CHECK(e.invoice->delete_sale_receiver(e.first).error_code() == ErrorCode::NotFound, "Ya no hay");
    }

    // Capturar, corregir (reemplaza, sin historial) y no registrar lo que no cambia
    {
        const std::int64_t base = e.events();
        TEST_CHECK(e.invoice->set_sale_receiver(e.first, sample_receiver()).is_success(), "Capturar");
        auto last = [&]() { return e.text("SELECT event_type || '|' || details FROM audit_events ORDER BY rowid DESC LIMIT 1"); };
        TEST_CHECK(last() == "INVOICE_RECEIVER_SET|Datos del cliente para facturar capturados en la venta " + e.first, last());
        TEST_CHECK(e.text("SELECT user_id FROM audit_events ORDER BY rowid DESC LIMIT 1") == e.account->current_user().value().id,
                   "Queda quién lo capturó");
        e.exec("UPDATE sale_invoice_receivers SET created_at = '2026-01-01 00:00:00', updated_at = '2026-01-01 00:00:00'");
        TEST_CHECK(e.invoice->set_sale_receiver(e.first, sample_receiver()).is_success() && e.events() == base + 1 &&
                       e.text("SELECT updated_at FROM sale_invoice_receivers") == "2026-01-01 00:00:00", "Sin cambios no escribe");
        auto fixed = sample_receiver(); fixed.legal_name = "Nombre corregido"; fixed.email.clear();
        TEST_CHECK(e.invoice->set_sale_receiver(e.first, fixed).is_success() && same(e.invoice->get_sale_receiver(e.first).value(), fixed), "Corregir");
        TEST_CHECK(last() == "INVOICE_RECEIVER_SET|Datos del cliente para facturar corregidos en la venta " + e.first, last());
        TEST_CHECK(e.num("SELECT COUNT(*) FROM sale_invoice_receivers") == 1 &&
                       e.text("SELECT created_at FROM sale_invoice_receivers") == "2026-01-01 00:00:00" &&
                       e.text("SELECT updated_at FROM sale_invoice_receivers") != "2026-01-01 00:00:00", "Conserva el alta");
        TEST_CHECK(e.invoice->delete_sale_receiver(e.first).is_success(), "Borrar");
        TEST_CHECK(last() == "INVOICE_RECEIVER_DELETED|Datos del cliente para facturar borrados de la venta " + e.first, last());
        const std::string all = e.text("SELECT group_concat(details, ' / ') FROM audit_events");
        for (const auto& value : {sample_receiver().tax_id, sample_receiver().legal_name, std::string("Nombre corregido"),
                                  sample_receiver().email, sample_receiver().invoice_use, sample_receiver().tax_regime, std::string("01234")}) {
            TEST_CHECK(!has(all, value), "La bitácora no guarda datos del cliente: " + value);
        }
    }
    TEST_CHECK(e.frozen() == frozen, "La venta y su instantánea no cambian");

    // Permisos
    {
        e.user_with("reimprime_b24", {"pos.reprint"});
        e.user_with("reportes_b24", {"reports.view"});
        e.user_with("otro_b24", {"users.manage"});
        e.owner();
        TEST_CHECK(e.account->create_user({"cajero_b24", "Cajero", kUserPwd, "role-cashier", "caj24@cafeteria-itch.edu.mx"}).is_success(), "Cajero");
        for (const char* who : {"reimprime_b24", "cajero_b24"}) {
            e.login(who, kUserPwd);
            auto r = e.invoice->get_sale_receiver(e.first);
            TEST_CHECK(r.is_success() && !r.value().can_delete, std::string(who) + " ve y no borra");
            TEST_CHECK(e.invoice->set_sale_receiver(e.first, sample_receiver()).is_success(), std::string(who) + " captura");
            TEST_CHECK(e.invoice->get_sale_invoice_data(e.first).value().sales[0].has_receiver, "Lo ve en los datos de la venta");
            auto denied = e.invoice->delete_sale_receiver(e.first);
            TEST_CHECK(denied.error_code() == ErrorCode::Forbidden && e.num("SELECT COUNT(*) FROM sale_invoice_receivers") == 1,
                       std::string(who) + " no borra: " + denied.error_message());
            TEST_CHECK(e.invoice->get_range_invoice_data("2026-05-10", "2026-05-10").error_code() == ErrorCode::Forbidden, "Sin rango");
        }
        e.login("otro_b24", kUserPwd);
        const std::int64_t before = e.events();
        TEST_CHECK(e.invoice->get_sale_receiver(e.first).error_code() == ErrorCode::Forbidden &&
                       e.invoice->set_sale_receiver(e.second, sample_receiver()).error_code() == ErrorCode::Forbidden &&
                       e.invoice->delete_sale_receiver(e.first).error_code() == ErrorCode::Forbidden &&
                       e.invoice->get_sale_invoice_data(e.first).error_code() == ErrorCode::Forbidden && e.events() == before, "Sin permiso");
        e.account->logout();
        TEST_CHECK(!e.invoice->get_sale_receiver(e.first).is_success() && !e.invoice->set_sale_receiver(e.first, sample_receiver()).is_success() &&
                       !e.invoice->delete_sale_receiver(e.first).is_success(), "Sin sesión");
        e.login("reportes_b24", kUserPwd);
        TEST_CHECK(e.invoice->get_sale_receiver(e.first).value().can_delete && e.invoice->set_sale_receiver(e.second, sample_receiver()).is_success() &&
                       e.invoice->delete_sale_receiver(e.second).is_success() && e.invoice->delete_sale_receiver(e.first).is_success(),
                   "reports.view ve, captura y borra");
        e.owner();
    }

    // El valor reemplazado o borrado no queda en la base activa ni en su registro de escritura
    {
        const std::string pragma = e.text("PRAGMA secure_delete");
        auto files = [&]() { return read_file(e.root / "cafeteria.db") + read_file(e.root / "cafeteria.db-wal"); };
        auto marked = sample_receiver(); marked.legal_name = "MARCAUNO7741 " + repeat("x", 60);
        TEST_CHECK(e.invoice->set_sale_receiver(e.first, marked).is_success(), "Capturar marca");
        e.exec("PRAGMA wal_checkpoint(TRUNCATE);");
        TEST_CHECK(bytes_contain(files(), "MARCAUNO7741") && bytes_contain(files(), marked.tax_id), "Control: el dato está en los archivos");
        marked.legal_name = "MARCADOS9953";
        TEST_CHECK(e.invoice->set_sale_receiver(e.first, marked).is_success(), "Corregir marca");
        TEST_CHECK(!bytes_contain(files(), "MARCAUNO7741") && bytes_contain(files(), "MARCADOS9953"), "El valor corregido desaparece");
        TEST_CHECK(e.invoice->delete_sale_receiver(e.first).is_success(), "Borrar marca");
        TEST_CHECK(!bytes_contain(files(), "MARCADOS9953") && !bytes_contain(files(), marked.tax_id) &&
                       !bytes_contain(files(), "Gastos en general"), "El valor borrado desaparece");
        TEST_CHECK(e.text("PRAGMA secure_delete") == pragma, "El ajuste vuelve a como estaba");

        // Con un lector activo el punto de control no se completa: guardar y borrar no fallan
        TEST_CHECK(e.invoice->set_sale_receiver(e.first, marked).is_success(), "Capturar");
        SqliteDatabase reader;
        TEST_CHECK(reader.open(e.root / "cafeteria.db").is_success(), "Segunda conexión");
        TEST_CHECK(reader.execute("BEGIN;").is_success() && reader.execute("SELECT COUNT(*) FROM sales;").is_success(), "Lector activo");
        e.exec("PRAGMA busy_timeout = 100;");
        marked.legal_name = "Corregido con lector";
        auto fix = e.invoice->set_sale_receiver(e.first, marked);
        TEST_CHECK(fix.is_success() && e.text("SELECT legal_name FROM sale_invoice_receivers") == "Corregido con lector", "Corregir: " + fix.error_message());
        auto gone = e.invoice->delete_sale_receiver(e.first);
        TEST_CHECK(gone.is_success() && e.num("SELECT COUNT(*) FROM sale_invoice_receivers") == 0, "Borrar: " + gone.error_message());
        TEST_CHECK(reader.execute("COMMIT;").is_success(), "Fin del lector");
        reader.close();
    }

    MockInvoiceDataService mock;
    TEST_CHECK(!mock.set_sale_receiver(e.first, sample_receiver()).is_success() && !mock.get_sale_receiver(e.first).is_success() &&
                   !mock.delete_sale_receiver(e.first).is_success(), "El simulado no guarda");
    TEST_CHECK(e.frozen() == frozen, "La venta no cambió en ningún momento");
    std::cout << "ReceiverTest correcto." << std::endl;
}

// ---------------------------------------------------------------------------------------------------- exportación
// La hora de generación cambia en cada corrida.
std::string without_time(std::string t) {
    const std::size_t a = t.find("\"generado\": \"");
    if (a != std::string::npos) t.replace(a + 13, 19, "{G}");
    return t;
}

// El JSON esperado: el de siempre con «receptor» antes de los conceptos de esa venta.
std::string json_with_receiver(std::string base, const std::string& folio) {
    const std::size_t sale = base.find("{\"folio\": \"" + folio + "\", \"fecha\"");
    TEST_CHECK(sale != std::string::npos, "Venta en el JSON");
    const std::size_t at = base.find("     \"conceptos\": [", sale);
    TEST_CHECK(at != std::string::npos, "Conceptos en el JSON");
    base.insert(at, "     \"receptor\": {\"identificador_nombre\": \"RFC\", \"identificador\": \"PEPJ800101AB1\", "
                    "\"razon_social\": \"Comercial \\\"La Peña\\\", S.A.\", \"regimen\": \"=601 General\", \"codigo_postal\": \"01234\", "
                    "\"uso\": \"Gastos en general\", \"correo\": \"+facturas@peña.com.mx\"},\n");
    return base;
}

// El CSV esperado: siete columnas al final, con datos solo en las filas de esa venta.
std::string csv_with_receiver(const std::string& base, const std::string& folio) {
    const std::string header = ",Receptor: nombre del identificador,Receptor: identificador,Receptor: razón social,Receptor: régimen,"
                               "Receptor: código postal,Receptor: uso,Receptor: correo";
    const std::string values = ",RFC,PEPJ800101AB1,\"Comercial \"\"La Peña\"\", S.A.\",'=601 General,01234,Gastos en general,'+facturas@peña.com.mx";
    std::string out;
    std::size_t from = 0;
    bool first_line = true;
    while (from < base.size()) {
        const std::size_t end = base.find("\r\n", from);
        TEST_CHECK(end != std::string::npos, "Fin de línea CRLF");
        const std::string line = base.substr(from, end - from);
        const bool of_sale = line.rfind("concepto," + folio + ",", 0) == 0 || line.rfind("total_venta," + folio + ",", 0) == 0;
        out += line + (first_line ? header : of_sale ? values : std::string(",,,,,,,")) + "\r\n";
        first_line = false;
        from = end + 2;
    }
    return out;
}

void test_export() {
    Env e;
    e.sales();
    int n = 0;
    auto sale_file = [&](const std::string& folio, InvoiceFormat format) {
        const fs::path p = e.root / ("venta" + std::to_string(++n) + ".txt");
        auto r = e.invoice->export_sale_invoice_data(folio, format, p.u8string());
        TEST_CHECK(r.is_success(), "Exportar venta: " + r.error_message());
        return without_time(read_file(p));
    };
    auto range_file = [&](InvoiceFormat format) {
        const fs::path p = e.root / ("rango" + std::to_string(++n) + ".txt");
        auto r = e.invoice->export_range_invoice_data("2026-05-10", "2026-05-10", format, p.u8string());
        TEST_CHECK(r.is_success(), "Exportar rango: " + r.error_message());
        return without_time(read_file(p));
    };
    auto document = [&](const std::string& folio, std::size_t cols) {
        auto r = e.invoice->get_sale_invoice_document(folio);
        TEST_CHECK(r.is_success(), "Comprobante: " + r.error_message());
        return r.value().to_formatted_text(cols);
    };
    const std::string j1 = sale_file(e.first, InvoiceFormat::Json), c1 = sale_file(e.first, InvoiceFormat::Csv);
    const std::string j2 = sale_file(e.second, InvoiceFormat::Json), c2 = sale_file(e.second, InvoiceFormat::Csv);
    const std::string jr = range_file(InvoiceFormat::Json), cr = range_file(InvoiceFormat::Csv);
    const std::string d32 = document(e.first, 32), d42 = document(e.first, 42);
    TEST_CHECK(!has(j1 + jr, "receptor") && !has(c1 + cr, "Receptor") && !has(d42, "Cliente:"), "Sin receptor no aparece nada");

    TEST_CHECK(e.invoice->set_sale_receiver(e.first, sample_receiver()).is_success(), "Capturar");
    const std::string j1r = sale_file(e.first, InvoiceFormat::Json);
    TEST_CHECK(j1r == json_with_receiver(j1, e.first), "JSON de la venta con receptor:\n" + j1r);
    const std::string c1r = sale_file(e.first, InvoiceFormat::Csv);
    TEST_CHECK(c1r == csv_with_receiver(c1, e.first), "CSV de la venta con receptor:\n" + c1r);
    TEST_CHECK(sale_file(e.second, InvoiceFormat::Json) == j2 && sale_file(e.second, InvoiceFormat::Csv) == c2, "La otra venta, idéntica");
    // Rango con una venta con receptor y otra sin él
    const std::string jrr = range_file(InvoiceFormat::Json);
    TEST_CHECK(jrr == json_with_receiver(jr, e.first), "JSON del rango:\n" + jrr);
    const std::string crr = range_file(InvoiceFormat::Csv);
    TEST_CHECK(crr == csv_with_receiver(cr, e.first), "CSV del rango:\n" + crr);
    auto range = e.invoice->get_range_invoice_data("2026-05-10", "2026-05-10");
    TEST_CHECK(range.is_success() && range.value().sales.size() == 2 && range.value().sales[0].has_receiver &&
                   !range.value().sales[1].has_receiver && range.value().sales[1].receiver.empty(), "Cada venta lleva el suyo");

    // Comprobante: golden a 32 y 42 columnas
    TEST_CHECK(document(e.first, 32) == receiver_golden::k_receiver32, "Comprobante a 32 columnas:\n" + document(e.first, 32));
    TEST_CHECK(document(e.first, 42) == receiver_golden::k_receiver42, "Comprobante a 42 columnas:\n" + document(e.first, 42));

    // Nombres largos y otras escrituras a 28, 32 y 42 columnas: nada se pasa y los importes quedan enteros
    const std::vector<std::string> names = {
        repeat("Comercializadora ", 8) + "SA", repeat("\u73CD\u73E0\u5976\u8336", 37),
        repeat("\u0642\u0647\u0648\u0629 \u0639\u0631\u0628\u064A\u0629 ", 12), repeat("\u0938\u092E\u094B\u0938\u093E \u091A\u093E\u092F ", 10),
        repeat("\uC11C\uC6B8\uCEE4\uD53C", 37)};
    for (const auto& name : names) {
        InvoiceReceiverDto r = sample_receiver();
        r.legal_name = name;
        r.email = repeat("a", 120) + "@" + repeat("b", 100) + ".com";
        r.invoice_use = repeat("\u7528\u9014", 50);
        TEST_CHECK(e.invoice->set_sale_receiver(e.first, r).is_success(), "Capturar nombre largo");
        for (std::size_t cols : {std::size_t(28), std::size_t(32), std::size_t(42)}) {
            const std::string text = document(e.first, cols);
            std::string joined;
            for (const auto& l : split_lines(text)) {
                TEST_CHECK(TicketDto::utf8_column_width(l) <= cols, "Ancho " + std::to_string(cols) + ": " + l);
                joined += l;
            }
            for (const char* amount : {"$70.00", "$60.34", "$9.66"}) {
                TEST_CHECK(has(text, amount), std::string("Importe entero ") + amount + ":\n" + text);
            }
            TEST_CHECK(has(joined, ".com"), "El correo llega completo");
        }
    }

    // Quien solo reimprime: la venta con su receptor, el rango no
    e.user_with("reimprime_b24", {"pos.reprint"});
    TEST_CHECK(e.invoice->set_sale_receiver(e.first, sample_receiver()).is_success(), "Restaurar");
    e.login("reimprime_b24", kUserPwd);
    TEST_CHECK(sale_file(e.first, InvoiceFormat::Json) == j1r, "Exporta la venta con receptor");
    TEST_CHECK(e.invoice->export_range_invoice_data("2026-05-10", "2026-05-10", InvoiceFormat::Json, (e.root / "no.json").u8string()).error_code() ==
                   ErrorCode::Forbidden && !fs::exists(e.root / "no.json"), "El rango no");
    e.owner();

    // Al quitar el receptor todo vuelve a ser byte a byte lo de antes
    TEST_CHECK(e.invoice->delete_sale_receiver(e.first).is_success(), "Borrar");
    TEST_CHECK(sale_file(e.first, InvoiceFormat::Json) == j1 && sale_file(e.first, InvoiceFormat::Csv) == c1, "Venta como antes");
    TEST_CHECK(range_file(InvoiceFormat::Json) == jr && range_file(InvoiceFormat::Csv) == cr, "Rango como antes");
    TEST_CHECK(document(e.first, 32) == d32 && document(e.first, 42) == d42, "Comprobante como antes");
    std::cout << "ReceiverExportTest correcto." << std::endl;
}

void print_golden() {
    Env e;
    e.sales();
    TEST_CHECK(e.invoice->set_sale_receiver(e.first, sample_receiver()).is_success(), "Capturar");
    for (std::size_t cols : {std::size_t(32), std::size_t(42)}) {
        std::cout << "@@" << cols << "\n" << e.invoice->get_sale_invoice_document(e.first).value().to_formatted_text(cols) << "@@fin" << std::endl;
    }
}

// ---------------------------------------------------------------------------------------------------- migración
void test_migration() {
    Env e(27);
    TEST_CHECK(e.num("SELECT COUNT(*) FROM schema_migrations") == 27, "Base en la versión 27");
    e.sales(true);
    const std::string frozen = e.frozen();
    const std::string fiscal = e.dump("business_fiscal") + e.dump("taxes") + e.dump("products");
    e.migrate(fs::u8path(SOURCE_MIGRATIONS_DIR));
    e.migrate(fs::u8path(SOURCE_MIGRATIONS_DIR));   // repetible sin duplicar
    TEST_CHECK(e.num("SELECT COUNT(*) FROM schema_migrations WHERE version = 28") == 1, "Migración 028 una vez");
    TEST_CHECK(e.num("SELECT COUNT(*) FROM sale_invoice_receivers") == 0, "No inventa datos de clientes");
    TEST_CHECK(e.frozen() == frozen && e.dump("business_fiscal") + e.dump("taxes") + e.dump("products") == fiscal, "Nada cambia");
    auto data = e.invoice->get_sale_invoice_data(e.first);
    TEST_CHECK(data.is_success() && !data.value().sales[0].has_receiver, "Ventas previas sin receptor");
    TEST_CHECK(e.invoice->set_sale_receiver(e.first, sample_receiver()).is_success(), "Una venta previa admite receptor");
    TEST_CHECK(e.frozen() == frozen, "Sin tocar la venta");
    TEST_CHECK(e.num("SELECT COUNT(*) FROM pragma_foreign_key_list('sale_invoice_receivers') WHERE \"table\" = 'sales'") == 1, "Ligada a la venta");
    TEST_CHECK(!e.db.execute("INSERT INTO sale_invoice_receivers (sale_id, tax_id_label, tax_id, legal_name, created_at, created_by, updated_at, "
                             "updated_by) VALUES ('no-existe', 'a', 'b', 'c', 'd', 'e', 'f', 'g')").is_success(), "Sin venta no hay receptor");
    std::cout << "ReceiverMigrationTest correcto." << std::endl;
}

} // namespace

int main(int argc, char** argv) {
    const std::string which = argc > 1 ? argv[1] : "all";
    if (which == "golden") { print_golden(); return 0; }
    if (which == "receiver" || which == "all") test_receiver();
    if (which == "export" || which == "all") test_export();
    if (which == "migration" || which == "all") test_migration();
    std::cout << "[OK] Prueba B24: " << which << std::endl;
    return 0;
}
