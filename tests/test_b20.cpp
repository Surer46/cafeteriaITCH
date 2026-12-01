// Pruebas B20: importación de productos, ingredientes y recetas desde CSV. Sin GUI, sin red y sin escribir ningún .exe.
// Uso: test_b20 csv | test_b20 quantity | test_b20 import | test_b20 taxes (B23)
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <iostream>
#include <memory>
#include <random>
#include <string>
#include <vector>
#include "app/domain/csv_reader.hpp"
#include "app/domain/quantity_format.hpp"
#include "app/storage/migration_runner.hpp"
#include "app/storage/sqlite_database.hpp"
#include "app/services/import_parsing.hpp"
#include "app/services/mock_services.hpp"
#include "app/services/sqlite_account_service.hpp"
#include "app/services/sqlite_backup_service.hpp"
#include "app/services/sqlite_catalog_service.hpp"
#include "app/services/sqlite_import_service.hpp"
#include "app/services/sqlite_inventory_service.hpp"
#include "app/services/sqlite_tax_service.hpp"
#include "app/services/stock_ledger.hpp"

#define TEST_CHECK(condition, message) \
    do { \
        if (!(condition)) { \
            std::cerr << "\n[FALLO DE PRUEBA B20] " << (message) \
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
namespace importing = app::services::importing;

namespace {

const char* kOwnerPwd = "Clave-Prueba-Dueno-1";
const char* kUserPwd = "Clave-Usuario-1";

struct TempDir {
    fs::path root;
    TempDir() {
        std::random_device rd;
        std::mt19937_64 gen(rd());
        root = fs::temp_directory_path() / fs::u8path("itch_b20_" + std::to_string(gen()));
        fs::create_directories(root);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
    std::string write(const std::string& name, const std::string& bytes) const {
        const fs::path p = root / fs::u8path(name);
        std::ofstream out(p, std::ios::binary | std::ios::trunc);
        out << bytes;
        out.close();
        TEST_CHECK(fs::exists(p), "Escribir " + name);
        return p.u8string();
    }
};

bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

// ---------------------------------------------------------------------------------------------------- CSV
importing::ParsedBatch parse_products_text(TempDir& dir, const std::string& content) {
    ImportBatchDto b;
    b.products_path = dir.write("p.csv", content);
    return importing::parse_batch(b);
}

void test_csv() {
    // RFC 4180: comillas con comas, comillas dobles y saltos de línea; CRLF y LF; líneas vacías
    auto r = domain::parse_csv("a,b,c\r\n\"uno, dos\",\"dice \"\"hola\"\"\",\"linea 1\r\nlinea 2\"\n\n  \nx,y,z", ',');
    TEST_CHECK(r.error.empty(), "Lectura correcta: " + r.error);
    TEST_CHECK(r.records.size() == 3, "Tres registros (las líneas vacías no cuentan): " + std::to_string(r.records.size()));
    TEST_CHECK(r.records[1].fields.size() == 3 && r.records[1].fields[0] == "uno, dos", "Coma entre comillas");
    TEST_CHECK(r.records[1].fields[1] == "dice \"hola\"", "Comillas dobles");
    TEST_CHECK(r.records[1].fields[2] == "linea 1\nlinea 2", "Salto de línea entre comillas");
    TEST_CHECK(r.records[2].number == 5 && r.records[2].fields[2] == "z", "Número de fila de la hoja y última línea sin salto");
    auto semi = domain::parse_csv("a;b\n1,5;\"x;y\"\n", ';');
    TEST_CHECK(semi.records.size() == 2 && semi.records[1].fields[0] == "1,5" && semi.records[1].fields[1] == "x;y", "Punto y coma");
    TEST_CHECK(!domain::parse_csv("a,b\n\"sin cerrar,1\n", ',').error.empty(), "Comillas sin cerrar");
    TEST_CHECK(!domain::parse_csv("a,b\n\"x\"y,1\n", ',').error.empty(), "Texto tras cerrar comillas");

    // BOM y Windows-1252
    bool cp = false;
    TEST_CHECK(domain::decode_csv_bytes("\xEF\xBB\xBFhola", cp) == "hola" && !cp, "BOM quitado");
    TEST_CHECK(domain::decode_csv_bytes("Caf\xC3\xA9", cp) == "Caf\xC3\xA9" && !cp, "UTF-8 válido");
    TEST_CHECK(domain::decode_csv_bytes("Caf\xE9 \x80 \x96", cp) == "Caf\xC3\xA9 \xE2\x82\xAC \xE2\x80\x93" && cp, "Windows-1252");
    TEST_CHECK(!domain::is_valid_utf8("\xC0\xAF"), "UTF-8 sobrelargo no es válido");

    TempDir dir;
    const std::string head = "sku,nombre,categoria,precio,codigo_barras,tipo,activo,controla_existencia\r\n";
    // Encabezado con coma, con punto y coma, con BOM, en mayúsculas y con acentos
    for (const std::string& text : {
             head + "A1,Uno,Cat,10,,directo,si,no\r\n",
             std::string("sku;nombre;categoria;precio;tipo;controla_existencia\nA1;Uno;Cat;18,50;directo;no\n"),
             std::string("\xEF\xBB\xBF") + head + "A1,Uno,Cat,\"18,50\",,directo,,no\n",
             std::string("SKU,Nombre,Categor\xC3\xAD" "a,PRECIO,Tipo,Controla_Existencia\nA1,Uno,Cat,$ 3.5,Directo,S\xC3\x8D\n")}) {
        auto p = parse_products_text(dir, text);
        TEST_CHECK(p.products.file_errors.empty(), "Encabezado aceptado: " + (p.products.file_errors.empty() ? "" : p.products.file_errors[0]));
        TEST_CHECK(p.products.records.size() == 1 && p.products.records[0].errors.empty(),
                   "Fila válida: " + (p.products.records.empty() || p.products.records[0].errors.empty() ? "" : p.products.records[0].errors[0]));
    }
    {
        auto p = parse_products_text(dir, "sku;nombre;categoria;precio;tipo;controla_existencia\nA1;Uno;Cat;18,50;directo;no\n");
        TEST_CHECK(p.products.records[0].price.cents() == 1850, "Coma decimal con punto y coma: 18.50");
    }
    // Encabezado incorrecto
    {
        auto p = parse_products_text(dir, "sku,nombre,categoria,prezio,tipo,controla_existencia\nA1,Uno,Cat,1,directo,no\n");
        TEST_CHECK(p.products.file_errors.size() == 1 && has(p.products.file_errors[0], "«precio»") && has(p.products.file_errors[0], "«prezio»"),
                   "Encabezado incorrecto dice qué falta y qué sobra");
        auto dup = parse_products_text(dir, "sku,sku,nombre,categoria,precio,tipo,controla_existencia\nA,A,Uno,Cat,1,directo,no\n");
        TEST_CHECK(!dup.products.file_errors.empty(), "Columnas repetidas");
        auto missing = parse_products_text(dir, "sku,nombre,categoria,precio,tipo\nA,Uno,Cat,1,directo\n");
        TEST_CHECK(!missing.products.file_errors.empty() && has(missing.products.file_errors[0], "«controla_existencia»"),
                   "controla_existencia es una columna obligatoria");
        TEST_CHECK(!parse_products_text(dir, "").products.file_errors.empty(), "Archivo vacío");
        TEST_CHECK(has(parse_products_text(dir, head).products.file_errors.at(0), "no tiene filas"), "Solo encabezado");
        ImportBatchDto none;
        none.products_path = (dir.root / "no_existe.csv").u8string();
        TEST_CHECK(has(importing::parse_batch(none).products.file_errors.at(0), "No se encontró"), "Archivo inexistente");
    }
    // Coma decimal con separador coma: la fila queda con más columnas
    {
        auto p = parse_products_text(dir, head + "A1,Uno,Cat,18,50,,directo,si,no\r\n");
        TEST_CHECK(p.products.records.size() == 1 && p.products.records[0].errors.size() == 1, "Un motivo");
        const std::string& e = p.products.records[0].errors[0];
        TEST_CHECK(has(e, "La fila tiene 9 columnas y el encabezado 8") && has(e, "coma decimal") && has(e, "punto y coma") && !has(e, "precio"),
                   "Motivo de columnas: " + e);
    }
    // Precios: miles rechazados y más de dos decimales
    for (const std::string& bad : {std::string("\"1,500\""), std::string("\"1,000.50\""), std::string("1.234"), std::string("-3"), std::string("abc")}) {
        auto p = parse_products_text(dir, head + "A1,Uno,Cat," + bad + ",,directo,si,no\n");
        TEST_CHECK(p.products.records.size() == 1 && !p.products.records[0].errors.empty(), "Precio rechazado: " + bad);
    }
    // Límites
    {
        std::string many = head;
        for (int i = 0; i < 5000; ++i) many += "S" + std::to_string(i) + ",N,C,1,,directo,si,no\n";
        TEST_CHECK(parse_products_text(dir, many).products.file_errors.empty(), "5000 filas se aceptan");
        many += "S5000,N,C,1,,directo,si,no\n";
        auto p = parse_products_text(dir, many);
        TEST_CHECK(!p.products.file_errors.empty() && has(p.products.file_errors[0], "más de 5000 filas") && p.products.records.empty(), "5001 filas");
        std::string big = head + "A1," + std::string(5 * 1024 * 1024, 'x') + ",C,1,,directo,si,no\n";
        auto q = parse_products_text(dir, big);
        TEST_CHECK(!q.products.file_errors.empty() && has(q.products.file_errors[0], "5 MB"), "Más de 5 MB");
    }
    // Windows-1252 con acentos: aviso (no error)
    {
        auto p = parse_products_text(dir, head + "A1,Caf\xE9 ni\xF1o,Bebidas calientes,10,,directo,si,no\n");
        TEST_CHECK(p.products.file_errors.empty() && p.products.warnings.size() == 1 && has(p.products.warnings[0], "Windows-1252")
                       && has(p.products.warnings[0], "Revisa los acentos"), "Aviso de Windows-1252");
        TEST_CHECK(p.products.records[0].errors.empty() && p.products.records[0].name == "Caf\xC3\xA9 ni\xC3\xB1o", "Acentos decodificados");
        const auto preview = importing::build_preview(p);
        TEST_CHECK(preview.can_import() && preview.warnings.size() == 1, "La vista previa deja importar con aviso");
    }
    // Las plantillas empiezan con BOM y sus columnas se aceptan
    for (auto kind : {ImportKind::Products, ImportKind::Ingredients, ImportKind::Recipes}) {
        TEST_CHECK(importing::template_text(kind).rfind("\xEF\xBB\xBF", 0) == 0, "Plantilla con BOM");
    }
    std::cout << "CsvReaderTest correcto." << std::endl;
}

// ---------------------------------------------------------------------------------------------------- cantidades
void test_quantity() {
    using domain::format_quantity;
    using domain::parse_quantity;
    const std::vector<std::pair<const char*, std::vector<std::int64_t>>> lossless = {
        {"MASS", {0, 1, 2, 500, 999, 1000, 1001, 1500, 999999, 1000000, 1001000, 2500000, 999999000, INT64_C(9000000000000000)}},
        {"VOLUME", {0, 1, 750, 999, 1000, 1001, 1500, 2500000, INT64_C(9223372036854775807)}},
        {"COUNT", {0, 1, 2, 50, 1000000, INT64_C(9223372036854775807)}}};
    for (const auto& group : lossless) {
        for (const std::int64_t x : group.second) {
            for (const auto* style : {&domain::kIngredientQuantityStyle, &domain::kStockQuantityStyle}) {
                const std::string shown = format_quantity(x, group.first, *style);
                auto back = parse_quantity(shown, group.first);
                TEST_CHECK(back.is_success() && back.value() == x,
                           std::string("Ida y vuelta ") + group.first + " " + std::to_string(x) + " -> «" + shown + "»: "
                               + (back.is_success() ? std::to_string(back.value()) : back.error_message()));
            }
        }
    }
    // Cuando format_quantity redondea a milésimas de kg, la vuelta da el valor redondeado
    auto rounded = parse_quantity(format_quantity(1234567, "MASS", domain::kIngredientQuantityStyle), "MASS");
    TEST_CHECK(rounded.is_success() && rounded.value() == 1235000, "1.235 kg");

    auto ok = [](const char* text, const char* dim, std::int64_t expected) {
        auto r = parse_quantity(text, dim);
        TEST_CHECK(r.is_success() && r.value() == expected, std::string("«") + text + "» -> " + std::to_string(expected));
    };
    ok("250 g", "MASS", 250000);
    ok("1.5 L", "VOLUME", 1500);
    ok("1,5 l", "VOLUME", 1500);
    ok("2 pz", "COUNT", 2);
    ok("  3   PZ ", "COUNT", 3);
    ok("0,5kg", "MASS", 500000);
    ok("1.000001 kg", "MASS", 1000001);
    ok("2.500 g", "MASS", 2500);
    ok("7 mg", "MASS", 7);
    ok(".5 L", "VOLUME", 500);

    auto bad = [](const char* text, const char* dim) {
        auto r = parse_quantity(text, dim);
        TEST_CHECK(!r.is_success() && !r.error_message().empty(), std::string("Debe rechazarse «") + text + "» como " + dim);
    };
    bad("", "MASS");
    bad("   ", "MASS");
    bad("5", "MASS");
    bad("g", "MASS");
    bad("-1 g", "MASS");
    bad("5 xx", "MASS");
    bad("5 ml", "MASS");
    bad("5 g", "VOLUME");
    bad("5 kg", "COUNT");
    bad("1.5 mg", "MASS");
    bad("1.5 ml", "VOLUME");
    bad("1.5 pz", "COUNT");
    bad("1.0000001 kg", "MASS");
    bad("1.5.0 g", "MASS");
    bad("1,500.5 g", "MASS");
    bad("5. g", "MASS");
    bad("99999999999999999999 mg", "MASS");
    bad("9223372036855 kg", "MASS");
    bad("9223372036854775.808 L", "VOLUME");
    bad("5 g extra", "MASS");
    std::cout << "QuantityParseTest correcto." << std::endl;
}

// ---------------------------------------------------------------------------------------------------- importación
struct FailingBackup : ISafetyBackup {
    int calls{0};
    Result<std::string> create_pre_import_backup() override {
        ++calls;
        return Result<std::string>::fail(ErrorCode::BackupFailure, "disco lleno (simulado)");
    }
};

struct Env {
    TempDir dir;
    SqliteDatabase db;
    std::shared_ptr<SqliteAccountService> account;
    std::shared_ptr<SqliteCatalogService> catalog;
    std::shared_ptr<SqliteInventoryService> inventory;
    std::shared_ptr<SqliteBackupService> backup;
    std::shared_ptr<SqliteImportService> import;

    Env() {
        TEST_CHECK(db.open(dir.root / "cafeteria.db").is_success(), "Abrir base");
        MigrationRunner runner(db);
        auto m = runner.run_pending_migrations_from_dir(fs::u8path(SOURCE_MIGRATIONS_DIR));
        TEST_CHECK(m.is_success(), "Migraciones: " + m.error_message());
        account = std::make_shared<SqliteAccountService>(db);
        catalog = std::make_shared<SqliteCatalogService>(db, account);
        inventory = std::make_shared<SqliteInventoryService>(db, account);
        backup = std::make_shared<SqliteBackupService>(db, account, dir.root.u8string(), SOURCE_MIGRATIONS_DIR);
        import = std::make_shared<SqliteImportService>(db, account, backup);
        TEST_CHECK(account->create_initial_owner("dueno_b20", "Dueño B20", kOwnerPwd, "dueno@cafeteria-itch.edu.mx").is_success(), "Alta del Dueño");
        login("dueno_b20", kOwnerPwd);
    }
    ~Env() {
        import.reset();
        backup.reset();
        db.close();
    }
    void login(const std::string& user, const std::string& pwd) {
        account->logout();
        TEST_CHECK(account->login(user, pwd).is_success(), "Login " + user);
    }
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
    // Foto de las tablas que escribe la importación
    std::vector<std::int64_t> counts() {
        std::vector<std::int64_t> v;
        for (const char* t : {"products", "ingredients", "recipes", "recipe_items", "stock_movements", "purchase_entries"}) {
            v.push_back(num(std::string("SELECT COUNT(*) FROM ") + t));
        }
        v.push_back(num("SELECT COUNT(*) FROM audit_events WHERE event_type = 'DATA_IMPORTED'"));
        return v;
    }
    ImportBatchDto batch(const std::string& ingredients, const std::string& products, const std::string& recipes) {
        ImportBatchDto b;
        static int seq = 0;
        ++seq;
        if (!ingredients.empty()) b.ingredients_path = dir.write("ingredientes" + std::to_string(seq) + ".csv", ingredients);
        if (!products.empty()) b.products_path = dir.write("productos" + std::to_string(seq) + ".csv", products);
        if (!recipes.empty()) b.recipes_path = dir.write("recetas" + std::to_string(seq) + ".csv", recipes);
        return b;
    }
};

const std::string kIngHead = "nombre,medida,minimo,existencia_inicial,costo_total_inicial\n";
const std::string kProdHead = "sku,nombre,categoria,precio,codigo_barras,tipo,activo,controla_existencia\n";
const std::string kRecHead = "sku_producto,ingrediente,cantidad\n";

// La fila `row` del tipo debe estar rechazada con un motivo que contenga `reason`.
void expect_row_error(const ImportPreviewDto& p, ImportKind kind, std::size_t row, const std::string& reason) {
    for (const auto& r : p.rows) {
        if (r.kind == kind && r.row_number == row) {
            TEST_CHECK(!r.ok && has(r.message, reason),
                       std::string(import_kind_label(kind)) + " fila " + std::to_string(row) + ": esperaba «" + reason + "», obtuve «" + r.message + "»");
            return;
        }
    }
    TEST_CHECK(false, std::string("Sin fila ") + std::to_string(row) + " de " + import_kind_label(kind));
}

void test_import() {
    Env e;
    // 1. Las tres plantillas se importan juntas
    ImportBatchDto t;
    t.ingredients_path = e.dir.write("plantilla_ingredientes.csv", e.import->get_template(ImportKind::Ingredients).value());
    t.products_path = e.dir.write("plantilla_productos.csv", e.import->get_template(ImportKind::Products).value());
    t.recipes_path = e.dir.write("plantilla_recetas.csv", e.import->get_template(ImportKind::Recipes).value());
    const auto before = e.counts();
    auto preview = e.import->validate_batch(t);
    TEST_CHECK(preview.is_success(), "Validar plantillas: " + preview.error_message());
    for (const auto& r : preview.value().rows) TEST_CHECK(r.ok, r.file_name + " fila " + std::to_string(r.row_number) + ": " + r.message);
    TEST_CHECK(preview.value().can_import() && preview.value().ok_rows == 10 && preview.value().error_rows == 0, "10 filas correctas");
    TEST_CHECK(e.counts() == before, "Validar no escribe nada");
    TEST_CHECK(!fs::exists(e.dir.root / "backups"), "Validar no crea respaldo");

    auto done = e.import->import_batch(t);
    TEST_CHECK(done.is_success(), "Importar plantillas: " + done.error_message());
    const auto& res = done.value();
    TEST_CHECK(res.ingredients_created == 4 && res.products_created == 3 && res.recipes_created == 1 && res.recipe_lines == 3
                   && res.initial_stock_count == 3, "Cuentas creadas");

    // Respaldo previo: existe, es anterior a la importación y está registrado como LOCAL
    TEST_CHECK(res.backup_file_name.rfind("pre_importacion_", 0) == 0, "Nombre del respaldo: " + res.backup_file_name);
    const fs::path bpath = e.dir.root / "backups" / fs::u8path(res.backup_file_name);
    TEST_CHECK(fs::exists(bpath), "El respaldo previo existe");
    {
        SqliteDatabase copy;
        TEST_CHECK(copy.open(bpath).is_success(), "Abrir el respaldo previo");
        auto prep = copy.prepare("SELECT (SELECT COUNT(*) FROM products) + (SELECT COUNT(*) FROM ingredients);");
        auto st = std::move(prep.value());
        TEST_CHECK(st.step().is_success() && st.get_int64(0) == 0, "El respaldo previo no contiene lo importado");
        copy.close();
    }
    TEST_CHECK(e.num("SELECT COUNT(*) FROM backup_files WHERE kind = 'PRE_IMPORT' AND path LIKE '%pre_importacion_%'") == 1
                   && e.num("SELECT COUNT(*) FROM backup_files WHERE kind = 'LOCAL'") == 0,
               "Registrado como PRE_IMPORT, no como respaldo manual");

    // Productos como a mano
    TEST_CHECK(e.num("SELECT COUNT(*) FROM products WHERE sku='CAF-01' AND is_prepared=1 AND is_active=1 AND price_cents=3500 AND barcode='7501000000011'") == 1, "CAF-01");
    TEST_CHECK(e.num("SELECT COUNT(*) FROM products WHERE sku='GAL-01' AND is_prepared=0 AND price_cents=1850 AND barcode IS NULL") == 1, "GAL-01");
    auto gal = e.catalog->get_product_by_sku_or_barcode("GAL-01");
    TEST_CHECK(gal.is_success() && !gal.value().stock_tracked, "GAL-01 sin control de existencia (controla_existencia = no)");
    auto ref = e.catalog->get_product_by_sku_or_barcode("REF-01");
    TEST_CHECK(ref.is_success() && ref.value().stock_tracked && ref.value().stock_status == "OUT", "REF-01 con control y sin existencia");
    auto caf = e.catalog->get_product_by_sku_or_barcode("CAF-01");
    TEST_CHECK(caf.is_success() && caf.value().stock_tracked && caf.value().stock_units == 50, "CAF-01: alcanza para 50 porciones (manda la leche: 10 L / 200 ml)");
    auto recipe = e.catalog->get_recipe(caf.value().id);
    TEST_CHECK(recipe.is_success() && recipe.value().items.size() == 3, "Receta de tres líneas");

    // Existencia inicial: existencias, valuación (promedio móvil) y movimiento
    const std::string coffee = e.text("SELECT id FROM ingredients WHERE name = 'Café molido'");
    auto state = read_stock_state(e.db, coffee);
    TEST_CHECK(state.is_success() && state.value().stock == 2000000, "2 kg en miligramos");
    TEST_CHECK(state.value().value_micro == static_cast<std::int64_t>(36000) * domain::kMicroPerCent, "Valuación = $360.00 exactos");
    auto cost = e.inventory->get_ingredient_cost(coffee, 1000);
    TEST_CHECK(cost.is_success(), "Costo de 1 g");
    TEST_CHECK(e.num("SELECT COUNT(*) FROM stock_movements WHERE ingredient_id='" + coffee + "' AND movement_type='PURCHASE' "
                     "AND quantity_base_units=2000000 AND reason='Inventario inicial (importación)'") == 1, "Movimiento de inventario inicial");
    TEST_CHECK(e.num("SELECT total_cost_cents FROM purchase_entries WHERE ingredient_id='" + coffee + "'") == 36000, "Costo de la entrada");
    TEST_CHECK(e.num("SELECT current_stock FROM ingredients WHERE name='Azúcar'") == 0
                   && e.num("SELECT low_stock_threshold FROM ingredients WHERE name='Azúcar'") == 1000000, "Sin existencia inicial y mínimo 1 kg");

    // Bitácora: tipos y cuentas, solo nombres de archivo
    const std::string audit = e.text("SELECT details FROM audit_events WHERE event_type='DATA_IMPORTED'");
    TEST_CHECK(has(audit, "4 ingredientes") && has(audit, "3 productos") && has(audit, "1 recetas") && has(audit, "3 con existencia inicial"), "Bitácora: " + audit);
    TEST_CHECK(has(audit, "plantilla_productos.csv") && has(audit, "plantilla_ingredientes.csv") && has(audit, "plantilla_recetas.csv"), "Nombres de archivo");
    TEST_CHECK(!has(audit, e.dir.root.u8string()) && !has(audit, "\\") && !has(audit, "/"), "Sin rutas en la bitácora: " + audit);

    // 2. Reimportar: todo existe; no se escribe ni se crea otro respaldo
    const auto after = e.counts();
    auto again = e.import->validate_batch(t);
    TEST_CHECK(again.is_success() && !again.value().can_import(), "Reimportar tiene errores");
    expect_row_error(again.value(), ImportKind::Ingredients, 2, "Ya existe un ingrediente");
    expect_row_error(again.value(), ImportKind::Products, 2, "El SKU ya existe");
    expect_row_error(again.value(), ImportKind::Products, 4, "El código de barras ya existe");
    auto fail_again = e.import->import_batch(t);
    TEST_CHECK(!fail_again.is_success() && fail_again.error_code() == ErrorCode::InvalidInput && e.counts() == after, "No importa nada");
    std::size_t backups = 0;
    for (const auto& entry : fs::directory_iterator(e.dir.root / "backups")) {
        if (entry.path().filename().u8string().rfind("pre_importacion_", 0) == 0 && entry.path().extension() == ".db") ++backups;
    }
    TEST_CHECK(backups == 1, "Un archivo con errores no crea respaldo");

    // 3. Reglas de rechazo
    e.exec("INSERT INTO products (id, sku, barcode, name, category, price_cents, is_prepared, is_active, is_combo, created_at) "
           "VALUES ('p-combo', 'COMBO-1', NULL, 'Combo prueba', 'Combos', 100, 0, 1, 1, '2026-01-01 00:00:00')");
    const auto with_combo = e.counts();
    {
        auto b = e.batch(
            kIngHead +
                "Harina,peso,500 g,,\n"                      // 2 ok
                "HARINA,peso,,,\n"                           // 3 repetido
                "café MOLIDO,peso,,,\n"                      // 4 existe (sin distinguir mayúsculas)
                ",peso,,,\n"                                 // 5 sin nombre
                "Rara,litros,,,\n"                           // 6 medida
                "Unidad,peso,5 ml,,\n"                       // 7 unidad de otra medida
                "SinCosto,peso,,1 kg,\n"                     // 8
                "SoloCosto,peso,,,10\n"                      // 9
                "Negativo,pieza,-1 pz,,\n"                   // 10
                "CostoMalo,pieza,,2 pz,diez\n",              // 11
            kProdHead +
                "N-1,Nuevo uno,Cat,10,111,directo,si,no\n"   // 2 ok
                "N-1,Repetido,Cat,10,,directo,si,no\n"       // 3
                "N-2,Barra,Cat,10,111,directo,si,no\n"       // 4 código repetido en archivo
                "N-3,,Cat,10,,directo,si,no\n"               // 5
                "N-4,SinCat,,10,,directo,si,no\n"            // 6
                "N-5,SinPrecio,Cat,,,directo,si,no\n"        // 7
                "N-6,Tipo,Cat,10,,otro,si,no\n"              // 8
                "N-7,Activo,Cat,10,,directo,quizas,no\n"     // 9
                "N-8,SinControl,Cat,10,,directo,si,\n"       // 10
                "N-9,PrepControl,Cat,10,,preparado,si,si\n"  // 11
                "N-10,PrepSinReceta,Cat,10,,preparado,si,\n" // 12
                "COMBO-1,Como combo,Cat,10,,directo,si,no\n" // 13 sku de combo existente
                ",SinSku,Cat,10,,directo,si,no\n",           // 14
            kRecHead +
                "N-9,Harina,10 g\n"                          // 2 (producto con error propio, la línea está bien)
                "NOPE,Harina,10 g\n"                         // 3
                "CAF-01,Harina,10 g\n"                       // 4 ya tiene receta
                "GAL-01,Harina,10 g\n"                       // 5 directo en la base
                "N-1,Harina,10 g\n"                          // 6 directo del lote
                "N-9,Inexistente,10 g\n"                     // 7
                "N-9,harina,5 g\n"                           // 8 repetido
                "N-9,Vasos,0 pz\n"                           // 9
                "N-9,Leche entera,5 g\n"                     // 10 unidad
                "COMBO-1,Harina,1 g\n"                       // 11 combo
                "N-9,,1 g\n");                               // 12
        auto p = e.import->validate_batch(b);
        TEST_CHECK(p.is_success(), "Validar errores: " + p.error_message());
        const auto& v = p.value();
        TEST_CHECK(!v.can_import() && v.file_errors.empty(), "Hay errores de fila");
        expect_row_error(v, ImportKind::Ingredients, 3, "repetido en el archivo (fila 2)");
        expect_row_error(v, ImportKind::Ingredients, 4, "Ya existe un ingrediente");
        expect_row_error(v, ImportKind::Ingredients, 5, "Falta el nombre");
        expect_row_error(v, ImportKind::Ingredients, 6, "peso, volumen o pieza");
        expect_row_error(v, ImportKind::Ingredients, 7, "no corresponde a la medida");
        expect_row_error(v, ImportKind::Ingredients, 8, "Falta el costo total inicial");
        expect_row_error(v, ImportKind::Ingredients, 9, "sin existencia inicial");
        expect_row_error(v, ImportKind::Ingredients, 10, "negativa");
        expect_row_error(v, ImportKind::Ingredients, 11, "El costo total inicial");
        expect_row_error(v, ImportKind::Products, 3, "SKU está repetido");
        expect_row_error(v, ImportKind::Products, 4, "código de barras está repetido");
        expect_row_error(v, ImportKind::Products, 5, "Falta el nombre");
        expect_row_error(v, ImportKind::Products, 6, "Falta la categoría");
        expect_row_error(v, ImportKind::Products, 7, "Falta el precio");
        expect_row_error(v, ImportKind::Products, 8, "directo o preparado");
        expect_row_error(v, ImportKind::Products, 9, "activo debe ser si o no");
        expect_row_error(v, ImportKind::Products, 10, "controla_existencia es obligatoria");
        expect_row_error(v, ImportKind::Products, 11, "controla_existencia debe ir vacía");
        expect_row_error(v, ImportKind::Products, 12, "necesita su receta");
        expect_row_error(v, ImportKind::Products, 13, "El SKU ya existe");
        expect_row_error(v, ImportKind::Products, 14, "Falta el SKU");
        expect_row_error(v, ImportKind::Recipes, 3, "No existe un producto");
        expect_row_error(v, ImportKind::Recipes, 4, "ya tiene receta");
        expect_row_error(v, ImportKind::Recipes, 5, "directo no lleva receta");
        expect_row_error(v, ImportKind::Recipes, 6, "directo no lleva receta");
        expect_row_error(v, ImportKind::Recipes, 7, "No existe ese ingrediente");
        expect_row_error(v, ImportKind::Recipes, 8, "repetido en la receta");
        expect_row_error(v, ImportKind::Recipes, 9, "mayor que cero");
        expect_row_error(v, ImportKind::Recipes, 10, "no corresponde a la medida");
        expect_row_error(v, ImportKind::Recipes, 11, "combo");
        expect_row_error(v, ImportKind::Recipes, 12, "Falta el ingrediente");
        bool first_ok = false;
        for (const auto& r : v.rows) if (r.kind == ImportKind::Ingredients && r.row_number == 2) first_ok = r.ok;
        TEST_CHECK(first_ok, "Las filas buenas se muestran como correctas");
        auto imp = e.import->import_batch(b);
        TEST_CHECK(!imp.is_success() && e.counts() == with_combo, "Con un error no se importa nada");
    }
    // Un archivo con encabezado incorrecto bloquea todo el lote
    {
        auto b = e.batch("nombre,medida\nNuevo,peso\n", "sku,nombre\nA,B\n", "");
        auto p = e.import->validate_batch(b);
        TEST_CHECK(p.is_success() && p.value().file_errors.size() == 1 && !p.value().can_import(), "Error de archivo");
        TEST_CHECK(!e.import->import_batch(b).is_success() && e.counts() == with_combo, "No importa nada");
        TEST_CHECK(!e.import->validate_batch(ImportBatchDto{}).is_success(), "Lote vacío");
    }
    // Dos directos con existencia y el mismo nombre: el segundo usa «nombre (SKU)»; si ambos nombres están tomados, error
    {
        auto b = e.batch(kIngHead + "Jugo,pieza,,,\nJugo (J-2),pieza,,,\n", kProdHead + "J-1,Jugo,Cat,5,,directo,si,si\n", "");
        auto p = e.import->validate_batch(b);
        TEST_CHECK(p.is_success() && p.value().can_import(), "J-1 usa «Jugo (J-1)»");
        auto bad = e.batch(kIngHead + "Jugo,pieza,,,\nJugo (J-2),pieza,,,\n", kProdHead + "J-2,Jugo,Cat,5,,directo,si,si\n", "");
        auto q = e.import->validate_batch(bad);
        expect_row_error(q.value(), ImportKind::Products, 2, "Ya existe un ingrediente con el nombre");
    }

    // 4. Todo o nada ante un error a mitad de la escritura
    {
        e.exec("CREATE TRIGGER b20_fallo BEFORE INSERT ON products WHEN NEW.sku = 'FALLA' BEGIN SELECT RAISE(ABORT, 'fallo forzado'); END");
        auto b = e.batch(kIngHead + "Cacao,peso,,1 kg,50\n",
                         kProdHead + "OK-1,Uno,Cat,10,,preparado,si,\nFALLA,Dos,Cat,10,,directo,si,no\n",
                         kRecHead + "OK-1,Cacao,5 g\n");
        auto p = e.import->validate_batch(b);
        TEST_CHECK(p.is_success() && p.value().can_import(), "La vista previa no ve el fallo forzado");
        const auto snapshot = e.counts();
        auto imp = e.import->import_batch(b);
        TEST_CHECK(!imp.is_success() && has(imp.error_message(), "No se importó nada") && has(imp.error_message(), "fila 3"),
                   "Falla a mitad: " + imp.error_message());
        TEST_CHECK(e.counts() == snapshot, "Todo o nada: ni ingredientes, ni productos, ni movimientos, ni bitácora");
        TEST_CHECK(e.num("SELECT COUNT(*) FROM ingredients WHERE name='Cacao'") == 0, "El ingrediente anterior al fallo no quedó");
        e.exec("DROP TRIGGER b20_fallo");
        TEST_CHECK(e.import->import_batch(b).is_success(), "Sin el fallo se importa completo");
    }

    // 5. Si el respaldo previo falla, no se importa
    {
        auto failing = std::make_shared<FailingBackup>();
        SqliteImportService blocked(e.db, e.account, failing);
        auto b = e.batch(kIngHead + "Canela,peso,,,\n", "", "");
        const auto snapshot = e.counts();
        auto imp = blocked.import_batch(b);
        TEST_CHECK(!imp.is_success() && imp.error_code() == ErrorCode::BackupFailure && has(imp.error_message(), "copia de seguridad")
                       && failing->calls == 1 && e.counts() == snapshot, "Respaldo fallido: " + imp.error_message());
        SqliteBackupService no_dir(e.db, e.account);
        TEST_CHECK(!no_dir.create_pre_import_backup().is_success(), "Sin carpeta de datos no hay respaldo");
    }

    // 6. Recetas para un producto preparado de la base sin receta, con punto y coma y Windows-1252
    {
        CreateProductDto prep;
        prep.sku = "SOLO-1"; prep.name = "Preparado sin receta"; prep.category = "Cat"; prep.price = Money::from_cents(100); prep.is_prepared = true;
        TEST_CHECK(e.catalog->create_product(prep).is_success(), "Preparado a mano");
        auto b = e.batch(std::string("nombre;medida;minimo;existencia_inicial;costo_total_inicial\r\n") + "Pi\xF1" "a;volumen;1,5 L;2 L;12,50\r\n", "",
                         std::string("sku_producto;ingrediente;cantidad\r\n") + "SOLO-1;PI\xD1" "A;0,25 L\r\n");
        auto p = e.import->validate_batch(b);
        TEST_CHECK(p.is_success() && p.value().can_import() && p.value().warnings.size() == 2, "Windows-1252 con aviso");
        auto imp = e.import->import_batch(b);
        TEST_CHECK(imp.is_success(), "Importar Windows-1252: " + imp.error_message());
        TEST_CHECK(e.num("SELECT current_stock FROM ingredients WHERE name='Piña'") == 2000, "Piña con acento y 2 L");
        TEST_CHECK(e.num("SELECT low_stock_threshold FROM ingredients WHERE name='Piña'") == 1500, "Mínimo 1,5 L");
        TEST_CHECK(e.num("SELECT quantity_base_units FROM recipe_items ri JOIN recipes r ON r.id = ri.recipe_id JOIN products p ON p.id = r.product_id WHERE p.sku='SOLO-1'") == 250, "0,25 L");
    }
    // Producto inactivo
    {
        auto b = e.batch("", kProdHead + "OFF-1,Apagado,Cat,10,,directo,no,no\n", "");
        TEST_CHECK(e.import->import_batch(b).is_success() && e.num("SELECT is_active FROM products WHERE sku='OFF-1'") == 0, "activo = no");
    }

    // 7. Limpieza de B6: las copias pre_importacion_* entran con su propio tipo
    {
        BackupRetentionPolicyDto policy;
        policy.keep_last = 1;
        policy.keep_days = 0;
        TEST_CHECK(e.backup->set_retention_policy(policy).is_success(), "Política de limpieza");
        auto clean = e.backup->preview_backup_cleanup();
        TEST_CHECK(clean.is_success(), "Vista previa de limpieza: " + clean.error_message());
        bool found = false;
        for (const auto& it : clean.value().to_delete) if (has(it.path, "pre_importacion_") && it.kind == "PRE_IMPORT") found = true;
        TEST_CHECK(found, "Las copias previas antiguas son candidatas a la limpieza");
    }

    // 8. Permisos
    {
        auto only = e.account->create_role({"Solo productos B20", "Importa sin existencias", {"inventory.manage_products"}});
        auto full = e.account->create_role({"Productos y ajustes B20", "Importa con existencias", {"inventory.manage_products", "inventory.adjust"}});
        TEST_CHECK(only.is_success() && full.is_success(), "Roles");
        TEST_CHECK(e.account->create_user({"solo_b20", "Solo", kUserPwd, only.value().id, "solo@cafeteria-itch.edu.mx"}).is_success(), "Usuario solo");
        TEST_CHECK(e.account->create_user({"full_b20", "Full", kUserPwd, full.value().id, "full@cafeteria-itch.edu.mx"}).is_success(), "Usuario full");
        TEST_CHECK(e.account->create_user({"cajero_b20", "Cajero", kUserPwd, "role-cashier", "caj@cafeteria-itch.edu.mx"}).is_success(), "Cajero");

        auto plain = e.batch(kIngHead + "Menta,peso,,,\n", "", "");
        auto stocked = e.batch(kIngHead + "Vainilla,peso,,1 kg,80\n", "", "");
        e.login("solo_b20", kUserPwd);
        TEST_CHECK(!e.account->has_permission("backup.manage"), "Sin backup.manage");
        TEST_CHECK(e.import->validate_batch(plain).is_success() && e.import->import_batch(plain).is_success(),
                   "Sin backup.manage se importa (la copia la hace la interfaz interna)");
        auto p = e.import->validate_batch(stocked);
        expect_row_error(p.value(), ImportKind::Ingredients, 2, "inventory.adjust");
        const auto snapshot = e.counts();
        auto imp = e.import->import_batch(stocked);
        TEST_CHECK(!imp.is_success() && imp.error_code() == ErrorCode::Forbidden && e.counts() == snapshot, "Existencia inicial sin permiso");
        e.login("full_b20", kUserPwd);
        TEST_CHECK(e.import->import_batch(stocked).is_success(), "Con inventory.adjust se importa");
        e.login("cajero_b20", kUserPwd);
        TEST_CHECK(e.import->validate_batch(plain).error_code() == ErrorCode::Forbidden
                       && e.import->import_batch(plain).error_code() == ErrorCode::Forbidden
                       && e.import->get_template(ImportKind::Products).error_code() == ErrorCode::Forbidden, "El cajero no puede");
        e.account->logout();
        TEST_CHECK(!e.import->validate_batch(plain).is_success() && !e.import->import_batch(plain).is_success(), "Sin sesión");
    }

    // 9. Simulado: revisa el formato sin guardar
    {
        MockImportService mock;
        auto p = mock.validate_batch(t);
        TEST_CHECK(p.is_success() && p.value().can_import() && p.value().ok_rows == 10, "Simulado valida las plantillas");
        TEST_CHECK(mock.import_batch(t).is_success(), "Simulado importa sin guardar");
    }
    std::cout << "ImportTest correcto." << std::endl;
}

// 31 importaciones y 5 respaldos manuales anteriores, todos de hace más de 90 días, con la política por omisión
// (30 de cada tipo y todo lo de 90 días): la limpieza respeta los 5 manuales y deja 30 PRE_IMPORT.
void test_cleanup_keeps_manual_backups() {
    Env e;
    std::vector<fs::path> manual;
    for (int i = 1; i <= 5; ++i) {
        const fs::path p = e.dir.root / fs::u8path("manual" + std::to_string(i) + ".db");
        auto r = e.backup->trigger_local_backup(p.u8string());
        TEST_CHECK(r.is_success(), "Respaldo manual: " + r.error_message());
        manual.push_back(p);
    }
    std::vector<fs::path> pre;
    for (int i = 1; i <= 31; ++i) {
        auto b = e.batch(kIngHead + "Insumo " + std::to_string(i) + ",peso,,,\n", "", "");
        auto r = e.import->import_batch(b);
        TEST_CHECK(r.is_success(), "Importación " + std::to_string(i) + ": " + r.error_message());
        pre.push_back(e.dir.root / "backups" / fs::u8path(r.value().backup_file_name));
    }
    TEST_CHECK(e.num("SELECT COUNT(*) FROM backup_files WHERE kind='PRE_IMPORT' AND status='ACTIVE'") == 31
                   && e.num("SELECT COUNT(*) FROM backup_files WHERE kind='LOCAL' AND status='ACTIVE'") == 5, "31 previas y 5 manuales");
    // Fechas viejas simuladas (conservando el orden de creación)
    e.exec("UPDATE backup_files SET created_at_utc = '2025-01-01T00:00:' || printf('%02d', rowid % 60) || '.000Z', "
           "created_at = '2025-01-01 00:00:' || printf('%02d', rowid % 60)");
    const auto policy = e.backup->get_retention_policy();
    TEST_CHECK(policy.is_success() && policy.value().keep_last == 30 && policy.value().keep_days == 90, "Política por omisión");

    auto preview = e.backup->preview_backup_cleanup();
    TEST_CHECK(preview.is_success(), "Vista previa: " + preview.error_message());
    TEST_CHECK(preview.value().to_delete.size() == 1 && preview.value().to_delete[0].kind == "PRE_IMPORT"
                   && has(preview.value().to_delete[0].path, pre.front().filename().u8string()),
               "Solo sobra la copia previa más antigua: " + std::to_string(preview.value().to_delete.size()));
    auto clean = e.backup->cleanup_old_backups();
    TEST_CHECK(clean.is_success() && clean.value().to_delete.size() == 1 && clean.value().failed.empty(), "Limpieza");
    for (const auto& m : manual) TEST_CHECK(fs::exists(m), "Los respaldos manuales siguen ahí");
    TEST_CHECK(e.num("SELECT COUNT(*) FROM backup_files WHERE kind='LOCAL' AND status='ACTIVE'") == 5, "5 manuales intactos");
    TEST_CHECK(e.num("SELECT COUNT(*) FROM backup_files WHERE kind='PRE_IMPORT' AND status='ACTIVE'") == 30, "Quedan 30 previas");
    TEST_CHECK(!fs::exists(pre.front()) && fs::exists(pre[1]) && fs::exists(pre.back()), "Se borró solo la más antigua");

    // La lista de respaldos las trae con su tipo y se pueden restaurar como las demás
    BackupListFilterDto filter;
    auto list = e.backup->list_backups(filter);
    TEST_CHECK(list.is_success(), "Lista de respaldos: " + list.error_message());
    bool listed = false;
    for (const auto& it : list.value()) listed = listed || it.kind == "PRE_IMPORT";
    TEST_CHECK(listed, "La lista incluye PRE_IMPORT");
    auto restored = e.backup->restore_from_backup(pre.back().u8string());
    TEST_CHECK(restored.is_success(), "Restaurar una copia previa: " + restored.error_message());
    TEST_CHECK(e.num("SELECT COUNT(*) FROM ingredients") == 30, "La copia previa a la importación 31 tiene 30 ingredientes");
}

// Migración 024 sobre una base de esquema 23 con respaldos ya registrados.
void test_migration_024_keeps_rows() {
    TempDir dir;
    const fs::path mig = fs::u8path(SOURCE_MIGRATIONS_DIR);
    SqliteDatabase db;
    TEST_CHECK(db.open(dir.root / "v23.db").is_success(), "Abrir base");
    MigrationRunner runner(db);
    for (int v = 1; v <= 23; ++v) {
        char prefix[16];
        std::snprintf(prefix, sizeof(prefix), "%03d_", v);
        fs::path found;
        for (const auto& entry : fs::directory_iterator(mig)) {
            if (entry.path().filename().string().rfind(prefix, 0) == 0) found = entry.path();
        }
        TEST_CHECK(!found.empty(), "Migración " + std::to_string(v));
        std::ifstream in(found, std::ios::binary);
        std::string sql((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        auto r = runner.apply_migration(v, found.filename().string(), sql);
        TEST_CHECK(r.is_success(), "Aplicar " + std::to_string(v) + ": " + r.error_message());
    }
    auto exec = [&](const std::string& sql) { return db.execute(sql).is_success(); };
    TEST_CHECK(!exec("INSERT INTO backup_files (id,kind,path,size_bytes,sha256,created_at,created_at_utc) VALUES ('x','PRE_IMPORT','p',1,'h','a','b')"),
               "Antes de la 024 no existe PRE_IMPORT");
    TEST_CHECK(exec("INSERT INTO backup_files (rowid,id,kind,path,size_bytes,sha256,created_at,created_at_utc,status,status_at,last_error,destination) VALUES "
                    "(3,'a','LOCAL','C:/x/a.db',10,'aa','2026-01-01 10:00:00','2026-01-01T16:00:00.000Z','ACTIVE',NULL,'','DATA'),"
                    "(7,'b','LOCAL','C:/x/b.db',20,'bb','2026-01-02 10:00:00','2026-01-02T16:00:00.000Z','DELETED','2026-02-01 00:00:00','error','SECONDARY'),"
                    "(8,'c','PRE_RESTORE','C:/x/c.db',30,'cc','2026-01-03 10:00:00','2026-01-03T16:00:00.000Z','ACTIVE',NULL,'','DATA'),"
                    "(11,'d','PRE_MIGRATION','C:/x/d.db',40,'dd','2026-01-04 10:00:00','2026-01-04T16:00:00.000Z','CHANGED',NULL,'','DATA'),"
                    "(12,'e','AUTO','C:/x/e.db',50,'ee','2026-01-05 10:00:00','2026-01-05T16:00:00.000Z','SUPERSEDED',NULL,'','SECONDARY')"),
               "Respaldos existentes");
    auto dump = [&]() {
        auto prep = db.prepare("SELECT group_concat(rowid||'|'||id||'|'||kind||'|'||path||'|'||size_bytes||'|'||sha256||'|'||created_at||'|'||"
                               "created_at_utc||'|'||status||'|'||ifnull(status_at,'-')||'|'||last_error||'|'||destination, ';') "
                               "FROM (SELECT rowid, * FROM backup_files ORDER BY rowid)");
        auto st = std::move(prep.value());
        TEST_CHECK(st.step().is_success(), "Leer filas");
        return st.get_text(0);
    };
    auto scalar = [&](const std::string& sql) {
        auto prep = db.prepare(sql);
        auto st = std::move(prep.value());
        TEST_CHECK(st.step().is_success(), "Escalar: " + sql);
        return st.get_int64(0);
    };
    const std::string before = dump();
    const auto versions = scalar("SELECT COUNT(*) FROM schema_migrations");
    auto m = runner.run_pending_migrations_from_dir(mig);
    TEST_CHECK(m.is_success(), "Aplicar 024: " + m.error_message());
    TEST_CHECK(scalar("SELECT COUNT(*) FROM schema_migrations") >= versions + 1
                   && scalar("SELECT COUNT(*) FROM schema_migrations WHERE version = 24") == 1, "024 registrada");
    TEST_CHECK(dump() == before, "Filas y rowid idénticos");
    for (const char* index : {"idx_backup_files_kind_created", "idx_backup_files_path", "idx_backup_files_kind_dest_created"}) {
        TEST_CHECK(scalar(std::string("SELECT COUNT(*) FROM sqlite_master WHERE type='index' AND tbl_name='backup_files' AND name='") + index + "'") == 1,
                   std::string("Índice ") + index);
    }
    TEST_CHECK(scalar("SELECT COUNT(*) FROM pragma_table_info('backup_files') WHERE name='id' AND pk=1") == 1, "Llave primaria");
    TEST_CHECK(exec("INSERT INTO backup_files (id,kind,path,size_bytes,sha256,created_at,created_at_utc) VALUES ('f','PRE_IMPORT','p',1,'h','a','b')"),
               "Acepta PRE_IMPORT");
    TEST_CHECK(!exec("INSERT INTO backup_files (id,kind,path,size_bytes,sha256,created_at,created_at_utc) VALUES ('g','OTRO','p',1,'h','a','b')"),
               "Rechaza otros tipos");
    TEST_CHECK(!exec("INSERT INTO backup_files (id,kind,path,size_bytes,sha256,created_at,created_at_utc) VALUES ('f','LOCAL','p',1,'h','a','b')"),
               "id sigue siendo único");
    TEST_CHECK(!exec("INSERT INTO backup_files (id,kind,path,size_bytes,sha256,created_at,created_at_utc,destination) VALUES ('h','LOCAL','p',1,'h','a','b','OTRA')"),
               "La restricción de destino sigue");
    const auto after = scalar("SELECT COUNT(*) FROM schema_migrations");
    TEST_CHECK(runner.run_pending_migrations_from_dir(mig).is_success() && scalar("SELECT COUNT(*) FROM schema_migrations") == after, "Repetible");
    db.close();
}

// ---------------------------------------------------------------------------------------------------- B23: impuestos
// Plantilla de productos tal como la guardaba B20, sin las columnas de B23.
const std::string kB20ProductTemplate =
    "\xEF\xBB\xBF"
    "sku,nombre,categoria,precio,codigo_barras,tipo,activo,controla_existencia\r\n"
    "CAF-01,Café con leche,Bebidas,35.00,7501000000011,preparado,si,\r\n"
    "GAL-01,Galleta de avena,Postres,$18.50,,directo,si,no\r\n"
    "REF-01,Refresco de lata,Bebidas,22.00,7501000000028,directo,si,si\r\n";
const std::string kTaxProdHead = "sku,nombre,categoria,precio,tipo,controla_existencia,impuesto,tasa_impuesto,clave_producto,clave_unidad\n";
const std::string kTaxFileHead = "sku,impuesto,tasa_impuesto,clave_producto,clave_unidad\n";

std::string tax_row(const std::string& sku, const std::string& tail) { return sku + ",Producto " + sku + ",Impuestos,10,directo,no," + tail + "\n"; }

const ImportRowDto& row_of(const ImportPreviewDto& p, ImportKind kind, std::size_t row) {
    for (const auto& r : p.rows) {
        if (r.kind == kind && r.row_number == row) return r;
    }
    TEST_CHECK(false, std::string("Sin fila ") + std::to_string(row) + " de " + import_kind_label(kind));
    return p.rows.front();
}

// Copia previa que ejecuta algo antes (como si cambiara la configuración mientras se copia).
struct HookBackup : ISafetyBackup {
    std::shared_ptr<SqliteBackupService> real;
    std::function<void()> hook;
    Result<std::string> create_pre_import_backup() override {
        hook();
        return real->create_pre_import_backup();
    }
};

ImportBatchDto tax_file(Env& e, const std::string& content) {
    static int seq = 0;
    ImportBatchDto b;
    b.product_taxes_path = e.dir.write("impuestos_productos" + std::to_string(++seq) + ".csv", content);
    return b;
}

// Impuesto y claves de un producto como «impuesto|clave de producto|clave de unidad».
std::string fiscal_of(Env& e, const std::string& sku) {
    return e.text("SELECT COALESCE(t.name || ' ' || t.rate_bp, '-') || '|' || p.tax_product_key || '|' || p.tax_unit_key FROM products p "
                  "LEFT JOIN taxes t ON t.id = p.tax_id WHERE p.sku = '" + sku + "'");
}

void test_taxes_new_products() {
    Env e;
    SqliteTaxService tax(e.db, e.account);
    auto add_tax = [&](const std::string& name, std::int64_t bp) {
        auto r = tax.create_tax(name, bp);
        TEST_CHECK(r.is_success(), "Impuesto " + name + ": " + r.error_message());
        return r.value().id;
    };
    // 1. La plantilla de B20, sin las columnas nuevas, se sigue importando igual
    {
        ImportBatchDto b;
        b.ingredients_path = e.dir.write("i.csv", e.import->get_template(ImportKind::Ingredients).value());
        b.products_path = e.dir.write("p_b20.csv", kB20ProductTemplate);
        b.recipes_path = e.dir.write("r.csv", e.import->get_template(ImportKind::Recipes).value());
        auto p = e.import->validate_batch(b);
        TEST_CHECK(p.is_success() && p.value().can_import() && p.value().ok_rows == 10, "La plantilla de B20 sigue siendo válida");
        for (const auto& r : p.value().rows) TEST_CHECK(r.message == "Se creará", "Sin datos fiscales el texto no cambia: " + r.message);
        auto done = e.import->import_batch(b);
        TEST_CHECK(done.is_success() && done.value().products_with_tax == 0 && done.value().products_with_keys == 0, "Importar plantilla B20");
        TEST_CHECK(e.num("SELECT COUNT(*) FROM products WHERE tax_id IS NOT NULL OR tax_product_key <> '' OR tax_unit_key <> ''") == 0, "Sin impuesto");
        TEST_CHECK(!has(e.text("SELECT details FROM audit_events WHERE event_type='DATA_IMPORTED'"), "mpuesto"), "La bitácora no habla de impuestos");
    }
    // 2. Plantilla de «Impuestos de productos»: con los productos ya creados, no cambia nada
    {
        const std::string text = e.import->get_template(ImportKind::ProductTaxes).value();
        TEST_CHECK(text.rfind("\xEF\xBB\xBF" "sku,impuesto,tasa_impuesto,clave_producto,clave_unidad\r\n", 0) == 0, "Encabezado de la plantilla");
        auto b = tax_file(e, text);
        auto p = e.import->validate_batch(b);
        TEST_CHECK(p.is_success() && p.value().can_import() && p.value().ok_rows == 2, "Plantilla de impuestos válida");
        for (const auto& r : p.value().rows) TEST_CHECK(r.message == "Sin cambios", r.message);
        auto done = e.import->import_batch(b);
        TEST_CHECK(done.is_success() && done.value().taxes_changed == 0 && done.value().taxes_unchanged == 2, "Sin cambios");
        TEST_CHECK(e.num("SELECT COUNT(*) FROM audit_events WHERE event_type='PRODUCT_TAX_SET'") == 0, "Sin bitácora por producto");
        Env empty;
        auto q = empty.import->validate_batch(tax_file(empty, text));
        expect_row_error(q.value(), ImportKind::ProductTaxes, 2, "No existe un producto con ese SKU");
        auto both = tax_file(empty, text);
        both.products_path = empty.dir.write("p.csv", empty.import->get_template(ImportKind::Products).value());
        auto w = empty.import->validate_batch(both);
        expect_row_error(w.value(), ImportKind::ProductTaxes, 2, "viene en el archivo de productos de este lote");
        TEST_CHECK(!w.value().can_import(), "Con ese error no se importa");
    }

    const std::string iva16 = add_tax("IVA", 1600);
    add_tax("IVA", 800);
    add_tax("Café especial", 1050);
    add_tax("Exento", 0);
    const std::string old_tax = add_tax("Viejo", 500);
    TEST_CHECK(tax.set_tax_active(old_tax, false).is_success(), "Desactivar");
    add_tax("Té", 100);
    add_tax("TÉ", 100);   // la base compara solo ASCII: se pueden dar de alta los dos

    // 3. Errores por fila: nada se importa y no hay copia previa nueva
    {
        const std::string long_key(21, 'A');
        auto b = e.batch("", kTaxProdHead
            + tax_row("E02", "Nada,16,,")
            + tax_row("E03", "IVA,8.25,,")
            + tax_row("E04", "IVA,0.16,,")
            + tax_row("E05", "Viejo,5,,")
            + tax_row("E06", "té,1,,")
            + tax_row("E07", "IVA,abc,,")
            + tax_row("E08", "IVA,101,,")
            + tax_row("E09", "IVA,1.234,,")
            + tax_row("E10", "IVA,,,")
            + tax_row("E11", ",16,,")
            + tax_row("E12", ",," + long_key + ",")
            + tax_row("E13", ",,A" "\xE2\x80\x8B" "B,")
            + tax_row("E14", ",,,A" "\xEF\xBB\xBF" "B")
            + tax_row("E15", ",,A" "\xC2\xAD" "B,")
            + tax_row("E16", ",,,AB" "\xE2\x80\x8C" "C")
            + tax_row("E17", "IVA,16,品品品品品品品品品品品品品品品品品品品品,\xD9\x85\xDB\x8C\xE2\x80\x8C\xD8\xAE")
            + tax_row("E18", "Viejo,,,"), "");
        const auto before = e.counts();
        const auto copies = e.num("SELECT COUNT(*) FROM backup_files");
        auto r = e.import->validate_batch(b);
        TEST_CHECK(r.is_success() && !r.value().can_import(), "Con errores");
        const auto& p = r.value();
        expect_row_error(p, ImportKind::Products, 2, "No existe el impuesto «Nada» con 16 %. Créalo en BackOffice > Configuración");
        expect_row_error(p, ImportKind::Products, 3, "ese nombre tiene 16 %, 8 %.");
        expect_row_error(p, ImportKind::Products, 4, "¿Quisiste escribir 16 %?");
        expect_row_error(p, ImportKind::Products, 5, "El impuesto «Viejo 5 %» está desactivado.");
        expect_row_error(p, ImportKind::Products, 6, "Hay varios impuestos que se llaman «té» con 1 %");
        for (std::size_t row : {7, 8, 9}) expect_row_error(p, ImportKind::Products, row, "no es válida: de 0 a 100");
        expect_row_error(p, ImportKind::Products, 10, "Falta tasa_impuesto");
        expect_row_error(p, ImportKind::Products, 11, "Falta impuesto");
        expect_row_error(p, ImportKind::Products, 12, "La clave de producto admite hasta 20 caracteres.");
        expect_row_error(p, ImportKind::Products, 13, "La clave de producto tiene caracteres no permitidos.");
        expect_row_error(p, ImportKind::Products, 14, "La clave de unidad tiene caracteres no permitidos.");
        expect_row_error(p, ImportKind::Products, 15, "La clave de producto tiene caracteres no permitidos.");
        expect_row_error(p, ImportKind::Products, 16, "La clave de unidad tiene caracteres no permitidos.");
        TEST_CHECK(row_of(p, ImportKind::Products, 17).ok, "Claves en chino (20) y en persa: " + row_of(p, ImportKind::Products, 17).message);
        expect_row_error(p, ImportKind::Products, 18, "Falta tasa_impuesto");
        TEST_CHECK(p.ok_rows == 1 && p.error_rows == 16, "Una correcta y 16 con error");
        auto imp = e.import->import_batch(b);
        TEST_CHECK(!imp.is_success() && imp.error_code() == ErrorCode::InvalidInput && e.counts() == before &&
                       e.num("SELECT COUNT(*) FROM backup_files") == copies, "Todo o nada y sin copia previa");
    }

    // 4. Coincidencias y formatos válidos; coma decimal con punto y coma; solo algunas columnas
    {
        auto b = e.batch("", kTaxProdHead
            + tax_row("V1", "iva,16,P-1,H87")
            + tax_row("V2", "IVA,16 %,,")
            + tax_row("V3", "IVA,8.00,,KG")
            + tax_row("V4", "CAFÉ ESPECIAL,10.5,,")
            + tax_row("V5", "TÉ,1,,")
            + tax_row("V6", "exento,0%,,")
            + tax_row("V7", ",,SOLO,"), "");
        auto p = e.import->validate_batch(b);
        TEST_CHECK(p.is_success() && p.value().can_import(), "Válidas: " + (p.value().rows.empty() ? "" : p.value().rows[0].message));
        TEST_CHECK(row_of(p.value(), ImportKind::Products, 2).message == "Se creará · impuesto IVA 16 % · clave de producto «P-1» · clave de unidad «H87»",
                   row_of(p.value(), ImportKind::Products, 2).message);
        TEST_CHECK(row_of(p.value(), ImportKind::Products, 8).message == "Se creará · clave de producto «SOLO»", "Solo clave");
        auto done = e.import->import_batch(b);
        TEST_CHECK(done.is_success() && done.value().products_created == 7 && done.value().products_with_tax == 6 &&
                       done.value().products_with_keys == 3, "Importar con impuesto: " + done.error_message());
        TEST_CHECK(fiscal_of(e, "V1") == "IVA 1600|P-1|H87" && fiscal_of(e, "V2") == "IVA 1600||" && fiscal_of(e, "V3") == "IVA 800||KG" &&
                       fiscal_of(e, "V4") == "Café especial 1050||" && fiscal_of(e, "V5") == "TÉ 100||" && fiscal_of(e, "V6") == "Exento 0||" &&
                       fiscal_of(e, "V7") == "-|SOLO|", "Guardado: " + fiscal_of(e, "V1"));
        TEST_CHECK(e.num("SELECT COUNT(*) FROM audit_events WHERE event_type='DATA_IMPORTED' AND details LIKE "
                         "'%Productos nuevos con impuesto: 6, con claves: 3. Archivos:%'") == 1, "Bitácora");
        TEST_CHECK(fs::exists(e.dir.root / "backups" / fs::u8path(done.value().backup_file_name)), "Copia previa");
        TEST_CHECK(e.num("SELECT COUNT(*) FROM audit_events WHERE event_type='PRODUCT_TAX_SET'") == 0, "Los nuevos no generan eventos por producto");
        auto only = e.batch("", "sku;nombre;categoria;precio;tipo;controla_existencia;tasa_impuesto;impuesto\n"
                                "V8;Ocho;Impuestos;1;directo;no;10,5;Caf\xE9 especial\n", "");
        auto q = e.import->validate_batch(only);
        TEST_CHECK(q.is_success() && q.value().can_import() && q.value().warnings.size() == 1, "Windows-1252, punto y coma y 10,5");
        TEST_CHECK(e.import->import_batch(only).is_success() && fiscal_of(e, "V8") == "Café especial 1050||", "Acentos del impuesto");
        auto key = e.batch("", "sku;nombre;categoria;precio;tipo;controla_existencia;clave_unidad\nV9;Nueve;Impuestos;1;directo;no;A\xD1O\n", "");
        TEST_CHECK(e.import->import_batch(key).is_success() && fiscal_of(e, "V9") == "-||AÑO", "Clave en Windows-1252");
    }

    // 5. Desactivar un impuesto entre validar e importar, o durante la copia previa
    {
        const std::string temp = add_tax("Temporal", 300);
        auto b = e.batch("", kTaxProdHead + tax_row("T1", "Temporal,3,,"), "");
        TEST_CHECK(e.import->validate_batch(b).value().can_import(), "Válido antes");
        TEST_CHECK(tax.set_tax_active(temp, false).is_success(), "Desactivar");
        const auto before = e.counts();
        TEST_CHECK(!e.import->import_batch(b).is_success() && e.counts() == before, "Impuesto desactivado después de validar");
        TEST_CHECK(tax.set_tax_active(temp, true).is_success(), "Activar");
        auto hook = std::make_shared<HookBackup>();
        hook->real = e.backup;
        hook->hook = [&]() { e.exec("UPDATE taxes SET is_active = 0 WHERE id = '" + temp + "'"); };
        SqliteImportService racing(e.db, e.account, hook);
        auto done = racing.import_batch(b);
        TEST_CHECK(!done.is_success() && has(done.error_message(), "Ese impuesto está desactivado.") && has(done.error_message(), "fila 2") &&
                       e.counts() == before, "Se comprueba dentro de la transacción: " + done.error_message());
        e.exec("UPDATE taxes SET is_active = 1 WHERE id = '" + temp + "'");
        auto change = tax_file(e, kTaxFileHead + "V7,Temporal,3,,\n");
        auto changed = racing.import_batch(change);
        TEST_CHECK(!changed.is_success() && has(changed.error_message(), "Ese impuesto está desactivado.") && fiscal_of(e, "V7") == "-|SOLO|" &&
                       e.counts() == before, "Tampoco al cambiar productos existentes");
    }
    (void)iva16;
}

void test_taxes_existing_products() {
    Env e;
    SqliteTaxService tax(e.db, e.account);
    const std::string iva16 = tax.create_tax("IVA", 1600).value().id;
    const std::string iva8 = tax.create_tax("IVA", 800).value().id;
    TEST_CHECK(tax.create_tax("Exento", 0).is_success(), "Exento");
    auto product = [&](const std::string& sku) {
        CreateProductDto dto;
        dto.sku = sku;
        dto.name = "Producto " + sku;
        dto.category = "Impuestos";
        dto.price = Money::from_cents(1000);
        auto r = e.catalog->create_product(dto);
        TEST_CHECK(r.is_success(), "Producto " + sku + ": " + r.error_message());
        return r.value().id;
    };
    product("P1");
    const std::string p2 = product("P2");
    const std::string p3 = product("P3");
    const std::string off = product("OFF");
    const std::string combo = product("COMBO");
    e.exec("UPDATE products SET is_combo = 1 WHERE id = '" + combo + "'");
    TEST_CHECK(e.catalog->deactivate_product(off).is_success(), "Dar de baja");
    TEST_CHECK(tax.set_product_tax(p2, iva8, "A", "B").is_success() && tax.set_product_tax(p3, iva16, "C", "").is_success(), "Asignar");
    e.exec("UPDATE products SET tax_product_key = 'X\xEF\xB8\x8F' WHERE sku = 'P3'");   // clave guardada antes de B22b (U+FE0F)

    // Errores del cuarto archivo
    {
        auto b = tax_file(e, kTaxFileHead + "NOPE,IVA,16,,\nP1,IVA,16,,\nP1,,,Z,\n,,,Z,\nP2,IVA,,,\nP2b,,16,,\n");
        auto r = e.import->validate_batch(b);
        TEST_CHECK(r.is_success() && !r.value().can_import(), "Con errores");
        expect_row_error(r.value(), ImportKind::ProductTaxes, 2, "No existe un producto con ese SKU.");
        expect_row_error(r.value(), ImportKind::ProductTaxes, 4, "El SKU está repetido en el archivo (fila 3).");
        expect_row_error(r.value(), ImportKind::ProductTaxes, 5, "Falta el SKU.");
        expect_row_error(r.value(), ImportKind::ProductTaxes, 6, "Falta tasa_impuesto");
        expect_row_error(r.value(), ImportKind::ProductTaxes, 7, "Falta impuesto");
        const auto before = e.counts();
        TEST_CHECK(!e.import->import_batch(b).is_success() && e.counts() == before && fiscal_of(e, "P1") == "-||", "Todo o nada");
        auto header = e.import->validate_batch(tax_file(e, "sku,impuesto,precio\nP1,IVA,3\n"));
        TEST_CHECK(header.value().file_errors.size() == 1 && has(header.value().file_errors[0], "«precio»"), "Columna de más");
    }

    // Usuario con inventory.manage_products y sin config.manage
    auto role = e.account->create_role({"Solo productos B23", "Asigna impuestos", {"inventory.manage_products"}});
    TEST_CHECK(role.is_success() && e.account->create_user({"solo_b23", "Solo", kUserPwd, role.value().id, "solo23@cafeteria-itch.edu.mx"}).is_success(),
               "Usuario");
    e.login("solo_b23", kUserPwd);
    TEST_CHECK(!e.account->has_permission("config.manage"), "Sin config.manage");

    auto b = tax_file(e, kTaxFileHead
        + "P1,IVA,16,K1,\n"
        + "P2,,,,H87\n"
        + "P3,,,,\n"
        + "OFF,Exento,0,,\n"
        + "COMBO,iva,8,90101700,E48\n");
    auto r = e.import->validate_batch(b);
    TEST_CHECK(r.is_success() && r.value().can_import() && r.value().ok_rows == 5, "Vista previa");
    const auto& p = r.value();
    TEST_CHECK(row_of(p, ImportKind::ProductTaxes, 2).message == "Cambia: impuesto según su categoría → IVA 16 %; clave de producto «» → «K1»",
               row_of(p, ImportKind::ProductTaxes, 2).message);
    TEST_CHECK(row_of(p, ImportKind::ProductTaxes, 3).message == "Cambia: clave de unidad «B» → «H87»", row_of(p, ImportKind::ProductTaxes, 3).message);
    TEST_CHECK(row_of(p, ImportKind::ProductTaxes, 4).message == "Sin cambios", "Celdas vacías no cambian");
    TEST_CHECK(row_of(p, ImportKind::ProductTaxes, 2).label == "P1 Producto P1", "Etiqueta de la fila");
    TEST_CHECK(fiscal_of(e, "P1") == "-||", "Validar no escribe");
    const std::int64_t events = e.num("SELECT COUNT(*) FROM audit_events WHERE event_type='PRODUCT_TAX_SET'");
    const std::string before_others = e.text("SELECT group_concat(sku || name || category || price_cents || is_active, ';') FROM products");
    auto done = e.import->import_batch(b);
    TEST_CHECK(done.is_success() && done.value().taxes_changed == 4 && done.value().taxes_unchanged == 1 && done.value().products_created == 0,
               "Importar: " + done.error_message());
    TEST_CHECK(fiscal_of(e, "P1") == "IVA 1600|K1|" && fiscal_of(e, "P2") == "IVA 800|A|H87" && fiscal_of(e, "P3") == "IVA 1600|X\xEF\xB8\x8F|" &&
                   fiscal_of(e, "OFF") == "Exento 0||" && fiscal_of(e, "COMBO") == "IVA 800|90101700|E48", "Guardado: " + fiscal_of(e, "P2"));
    TEST_CHECK(e.text("SELECT group_concat(sku || name || category || price_cents || is_active, ';') FROM products") == before_others,
               "No cambia nada más");
    TEST_CHECK(e.num("SELECT COUNT(*) FROM audit_events WHERE event_type='PRODUCT_TAX_SET'") == events + 4, "Un evento por producto cambiado");
    const std::string logged = e.text("SELECT details FROM audit_events WHERE event_type='PRODUCT_TAX_SET' AND details LIKE '%(P2)%'");
    TEST_CHECK(logged == "Producto «Producto P2» (P2), importación CSV: antes [impuesto IVA 8 %; clave de producto «A»; clave de unidad «B»]; "
                         "ahora [impuesto IVA 8 %; clave de producto «A»; clave de unidad «H87»]", logged);
    const std::string imported = e.text("SELECT details FROM audit_events WHERE event_type='DATA_IMPORTED'");
    TEST_CHECK(has(imported, "Impuestos de productos: 4 cambiados, 1 sin cambios. Archivos: impuestos_productos") && !has(imported, "\\") &&
                   !has(imported, "/"), "Bitácora sin rutas: " + imported);
    TEST_CHECK(fs::exists(e.dir.root / "backups" / fs::u8path(done.value().backup_file_name)), "Copia previa");

    // Un producto con una clave antigua no permitida admite otros cambios; la clave nueva sí se revisa
    auto legacy = tax_file(e, kTaxFileHead + "P3,,,,KG\n");
    TEST_CHECK(e.import->import_batch(legacy).is_success() && fiscal_of(e, "P3") == "IVA 1600|X\xEF\xB8\x8F|KG", "Clave antigua conservada");

    // Sin permiso
    e.login("dueno_b20", kOwnerPwd);
    TEST_CHECK(e.account->create_user({"cajero_b23", "Cajero", kUserPwd, "role-cashier", "caj23@cafeteria-itch.edu.mx"}).is_success(), "Cajero");
    e.login("cajero_b23", kUserPwd);
    TEST_CHECK(e.import->validate_batch(b).error_code() == ErrorCode::Forbidden && e.import->import_batch(b).error_code() == ErrorCode::Forbidden &&
                   e.import->get_template(ImportKind::ProductTaxes).error_code() == ErrorCode::Forbidden, "El cajero no puede");

    // El simulado revisa el formato sin base
    MockImportService mock;
    auto m = mock.validate_batch(b);
    TEST_CHECK(m.is_success() && m.value().can_import() && mock.import_batch(b).is_success(), "Simulado");
    std::cout << "ImportTaxTest correcto." << std::endl;
}

} // namespace

int main(int argc, char** argv) {
    const std::string which = argc > 1 ? argv[1] : "all";
    if (which == "csv" || which == "all") test_csv();
    if (which == "quantity" || which == "all") test_quantity();
    if (which == "import" || which == "all") {
        test_import();
        test_cleanup_keeps_manual_backups();
        test_migration_024_keeps_rows();
        std::cout << "Respaldos previos a importar (PRE_IMPORT) y migración 024 correctos." << std::endl;
    }
    if (which == "taxes" || which == "all") {
        test_taxes_new_products();
        test_taxes_existing_products();
    }
    std::cout << "[OK] Prueba B20: " << which << std::endl;
    return 0;
}
