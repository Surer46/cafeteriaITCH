// Pruebas B26: etiqueta "+ imp." por producto (ProductDto::tax_rate_bp y price_plus_tax).
// Sin GUI, sin red. Uso: test_b26 fields | import
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <random>
#include <string>
#include <vector>
#include "app/storage/migration_runner.hpp"
#include "app/storage/sqlite_database.hpp"
#include "app/services/sqlite_account_service.hpp"
#include "app/services/sqlite_backup_service.hpp"
#include "app/services/sqlite_catalog_service.hpp"
#include "app/services/sqlite_import_service.hpp"
#include "app/services/sqlite_promotion_service.hpp"
#include "app/services/sqlite_tax_service.hpp"

#define TEST_CHECK(condition, message) \
    do { \
        if (!(condition)) { \
            std::cerr << "\n[FALLO DE PRUEBA B26] " << (message) \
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

struct Env {
    fs::path root;
    SqliteDatabase db;
    std::shared_ptr<SqliteAccountService> account;
    std::shared_ptr<SqliteCatalogService> catalog;
    std::shared_ptr<SqliteBackupService> backup;
    std::shared_ptr<SqliteImportService> import;
    std::shared_ptr<SqlitePromotionService> promo;
    std::shared_ptr<SqliteTaxService> tax;
    int seq{0};

    Env() {
        std::random_device rd;
        std::mt19937_64 gen(rd());
        root = fs::temp_directory_path() / fs::u8path("itch_b26_" + std::to_string(gen()));
        fs::create_directories(root);
        TEST_CHECK(db.open(root / "cafeteria.db").is_success(), "Abrir base");
        MigrationRunner runner(db);
        auto m = runner.run_pending_migrations_from_dir(fs::u8path(SOURCE_MIGRATIONS_DIR));
        TEST_CHECK(m.is_success(), "Migraciones: " + m.error_message());
        account = std::make_shared<SqliteAccountService>(db);
        catalog = std::make_shared<SqliteCatalogService>(db, account);
        backup = std::make_shared<SqliteBackupService>(db, account, root.u8string(), SOURCE_MIGRATIONS_DIR);
        import = std::make_shared<SqliteImportService>(db, account, backup);
        promo = std::make_shared<SqlitePromotionService>(db, account, catalog);
        tax = std::make_shared<SqliteTaxService>(db, account);
        TEST_CHECK(account->create_initial_owner("dueno_b26", "Dueño B26", kOwnerPwd, "dueno@cafeteria-itch.edu.mx").is_success(), "Alta del Dueño");
        TEST_CHECK(account->login("dueno_b26", kOwnerPwd).is_success(), "Login");
    }
    ~Env() {
        import.reset();
        backup.reset();
        db.close();
        std::error_code ec;
        fs::remove_all(root, ec);
    }
    std::string product(const std::string& name, std::int64_t price, const std::string& category) {
        CreateProductDto p;
        p.sku = "B26-" + std::to_string(++seq); p.name = name; p.category = category; p.price = Money::from_cents(price); p.track_stock = false;
        auto r = catalog->create_product(p);
        TEST_CHECK(r.is_success(), "Producto: " + r.error_message());
        return r.value().id;
    }
    std::string new_tax(const std::string& name, std::int64_t rate) {
        auto r = tax->create_tax(name, rate);
        TEST_CHECK(r.is_success(), "Impuesto " + name + ": " + r.error_message());
        return r.value().id;
    }
    void set_mode(PriceTaxMode mode) { TEST_CHECK(tax->set_price_tax_mode(mode).is_success(), "Cambiar modo"); }
    // Lee el producto por los tres caminos de lectura y comprueba que coinciden.
    void expect(const std::string& id, std::int64_t rate_bp, bool plus, const std::string& what) {
        auto by_id = catalog->get_product_by_id(id);
        TEST_CHECK(by_id.is_success(), what + ": por id");
        const ProductDto& p = by_id.value();
        TEST_CHECK(p.tax_rate_bp == rate_bp, what + ": tasa por id = " + std::to_string(p.tax_rate_bp));
        TEST_CHECK(p.price_plus_tax == plus, what + ": etiqueta por id");
        auto by_sku = catalog->get_product_by_sku_or_barcode(p.sku);
        TEST_CHECK(by_sku.is_success() && by_sku.value().tax_rate_bp == rate_bp && by_sku.value().price_plus_tax == plus, what + ": por SKU");
        auto list = catalog->search_products(p.sku, std::nullopt, 0, 50, true);
        TEST_CHECK(list.is_success(), what + ": búsqueda");
        bool found = false;
        for (const auto& q : list.value()) {
            if (q.id != id) continue;
            found = true;
            TEST_CHECK(q.tax_rate_bp == rate_bp && q.price_plus_tax == plus, what + ": en la búsqueda");
        }
        TEST_CHECK(found, what + ": aparece en la búsqueda");
    }
};

void test_fields() {
    Env e;
    const std::string cafe = e.product("Café", 3500, "Bebidas");
    const std::string pan = e.product("Pan", 1850, "Panadería");
    const std::string sin = e.product("Regalo", 1000, "Otros");
    const std::string agua = e.product("Agua", 1500, "Bebidas");
    const std::string iva16 = e.new_tax("IVA", 1600), exento = e.new_tax("Exento", 0), iva8 = e.new_tax("IVA", 800);

    // Sin impuesto asignado: nunca hay etiqueta ni tasa, en ningún modo.
    e.expect(cafe, 0, false, "sin impuesto, incluido");
    e.set_mode(PriceTaxMode::Added);
    e.expect(cafe, 0, false, "sin impuesto, agregado");
    e.set_mode(PriceTaxMode::Included);

    TEST_CHECK(e.tax->set_category_tax("Bebidas", iva16).is_success(), "Impuesto de categoría");
    TEST_CHECK(e.tax->set_product_tax(pan, exento, "", "").is_success(), "Pan exento");
    // Modo incluido (omisión): la tasa se informa, la etiqueta nunca.
    e.expect(cafe, 1600, false, "categoría, incluido");
    e.expect(agua, 1600, false, "categoría 2, incluido");
    e.expect(pan, 0, false, "exento, incluido");
    e.expect(sin, 0, false, "sin impuesto, incluido (2)");

    // Modo agregado: etiqueta solo con tasa > 0.
    e.set_mode(PriceTaxMode::Added);
    e.expect(cafe, 1600, true, "categoría, agregado");
    e.expect(agua, 1600, true, "categoría 2, agregado");
    e.expect(pan, 0, false, "tasa 0, agregado");
    e.expect(sin, 0, false, "sin impuesto, agregado (2)");

    // El impuesto propio gana a la categoría.
    TEST_CHECK(e.tax->set_product_tax(agua, iva8, "", "").is_success(), "Impuesto propio");
    e.expect(agua, 800, true, "propio sobre categoría");
    TEST_CHECK(e.tax->set_product_tax(cafe, exento, "", "").is_success(), "Café exento");
    e.expect(cafe, 0, false, "propio 0 sobre categoría con tasa");

    // Cambio de tasa en el impuesto, de asignación y de modo: el campo cambia sin reiniciar.
    TEST_CHECK(e.tax->update_tax(iva8, "IVA", 1000).is_success(), "Cambiar tasa");
    e.expect(agua, 1000, true, "tasa cambiada");
    TEST_CHECK(e.tax->update_tax(iva8, "IVA", 0).is_success(), "Tasa a 0");
    e.expect(agua, 0, false, "tasa cambiada a 0");
    TEST_CHECK(e.tax->update_tax(iva8, "IVA", 800).is_success(), "Tasa de vuelta");
    e.expect(agua, 800, true, "tasa de vuelta");
    TEST_CHECK(e.tax->set_category_tax("Otros", iva16).is_success(), "Categoría de Otros");
    e.expect(sin, 1600, true, "hereda al asignar la categoría");
    e.expect(pan, 0, false, "el exento propio sigue sin etiqueta");
    e.set_mode(PriceTaxMode::Included);
    e.expect(sin, 1600, false, "vuelta al modo incluido");
    e.expect(agua, 800, false, "vuelta al modo incluido (2)");
    e.set_mode(PriceTaxMode::Added);

    // Producto creado ahora: el resultado de create_product ya trae el campo.
    CreateProductDto np;
    np.sku = "B26-NUEVO"; np.name = "Galleta"; np.category = "Bebidas"; np.price = Money::from_cents(900); np.track_stock = false;
    auto made = e.catalog->create_product(np);
    TEST_CHECK(made.is_success(), "Crear producto");
    TEST_CHECK(made.value().tax_rate_bp == 1600 && made.value().price_plus_tax, "create_product devuelve la etiqueta");
    e.expect(made.value().id, 1600, true, "producto nuevo con categoría con impuesto");

    // Combo con impuesto asignado y combo sin impuesto.
    CreateComboDto combo;
    combo.sku = "B26-CMB"; combo.name = "Desayuno"; combo.category = "Combos"; combo.price = Money::from_cents(4500);
    combo.components = {{cafe, "", 1}, {pan, "", 1}};
    auto c1 = e.promo->create_combo(combo);
    TEST_CHECK(c1.is_success(), "Combo: " + c1.error_message());
    e.expect(c1.value().product_id, 0, false, "combo sin impuesto");
    TEST_CHECK(e.tax->set_product_tax(c1.value().product_id, iva16, "", "").is_success(), "Impuesto del combo");
    e.expect(c1.value().product_id, 1600, true, "combo con impuesto");
    e.set_mode(PriceTaxMode::Included);
    e.expect(c1.value().product_id, 1600, false, "combo, modo incluido");

    // La búsqueda masiva sin filtro devuelve lo mismo que la lectura por id.
    e.set_mode(PriceTaxMode::Added);
    auto all = e.catalog->search_products("", std::nullopt, 0, 100, true);
    TEST_CHECK(all.is_success() && all.value().size() >= 6, "Búsqueda general");
    for (const auto& p : all.value()) {
        auto one = e.catalog->get_product_by_id(p.id);
        TEST_CHECK(one.is_success() && one.value().tax_rate_bp == p.tax_rate_bp && one.value().price_plus_tax == p.price_plus_tax,
                   "Búsqueda general coherente con por id: " + p.name);
    }
}

void test_import() {
    Env e;
    e.new_tax("IVA", 1600);
    e.new_tax("Exento", 0);
    const std::string csv =
        "sku,nombre,categoria,precio,tipo,controla_existencia,impuesto,tasa_impuesto,clave_producto,clave_unidad\n"
        "IMP-1,Con impuesto,Importados,10,directo,no,IVA,16,,\n"
        "IMP-2,Exento CSV,Importados,10,directo,no,Exento,0,,\n"
        "IMP-3,Sin impuesto,Importados,10,directo,no,,,,\n";
    const fs::path file = e.root / "p.csv";
    {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out << csv;
    }
    ImportBatchDto b;
    b.products_path = file.u8string();
    auto preview = e.import->validate_batch(b);
    TEST_CHECK(preview.is_success() && preview.value().can_import(), "Validar CSV");
    auto done = e.import->import_batch(b);
    TEST_CHECK(done.is_success(), "Importar CSV: " + done.error_message());
    for (const bool added : {false, true}) {
        const std::string mode_name = added ? "agregado" : "incluido";
        e.set_mode(added ? PriceTaxMode::Added : PriceTaxMode::Included);
        auto one = e.catalog->get_product_by_sku_or_barcode("IMP-1");
        TEST_CHECK(one.is_success() && one.value().tax_rate_bp == 1600 && one.value().price_plus_tax == added, "CSV con impuesto, " + mode_name);
        auto zero = e.catalog->get_product_by_sku_or_barcode("IMP-2");
        TEST_CHECK(zero.is_success() && zero.value().tax_rate_bp == 0 && !zero.value().price_plus_tax, "CSV exento, " + mode_name);
        auto none = e.catalog->get_product_by_sku_or_barcode("IMP-3");
        TEST_CHECK(none.is_success() && none.value().tax_rate_bp == 0 && !none.value().price_plus_tax, "CSV sin impuesto, " + mode_name);
    }
}

} // namespace

int main(int argc, char** argv) {
    const std::string which = argc > 1 ? argv[1] : "";
    if (which == "fields") test_fields();
    else if (which == "import") test_import();
    else {
        std::cerr << "Uso: test_b26 fields | import\n";
        return 2;
    }
    std::cout << "B26 " << which << " OK\n";
    return 0;
}
