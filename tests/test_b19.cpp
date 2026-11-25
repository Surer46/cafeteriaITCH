// Pruebas B19: lista de compras (ingredientes agotados y en poco) y formato de unidades. Sin GUI, sin red y sin escribir
// ningún .exe. Uso: test_b19 shopping | test_b19 units | test_b19 text
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <memory>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <vector>
#include "app/domain/quantity_format.hpp"
#include "app/storage/migration_runner.hpp"
#include "app/storage/sqlite_database.hpp"
#include "app/services/sqlite_account_service.hpp"
#include "app/services/sqlite_inventory_service.hpp"
#include "app/services/mock_services.hpp"
#include "units_golden_b19.hpp"

#define TEST_CHECK(condition, message) \
    do { \
        if (!(condition)) { \
            std::cerr << "\n[FALLO DE PRUEBA B19] " << (message) \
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

std::vector<std::string> split_lines(const std::string& text) {
    std::vector<std::string> lines;
    std::istringstream in(text);
    std::string l;
    while (std::getline(in, l)) lines.push_back(l);
    return lines;
}

struct Env {
    fs::path root;
    SqliteDatabase db;
    std::shared_ptr<SqliteAccountService> account;
    std::shared_ptr<SqliteInventoryService> inventory;

    Env() {
        std::random_device rd;
        std::mt19937_64 gen(rd());
        root = fs::temp_directory_path() / fs::u8path("itch_b19_" + std::to_string(gen()));
        fs::create_directories(root);
        TEST_CHECK(db.open(root / "cafeteria.db").is_success(), "Abrir base");
        MigrationRunner runner(db);
        auto m = runner.run_pending_migrations_from_dir(fs::u8path(SOURCE_MIGRATIONS_DIR));
        TEST_CHECK(m.is_success(), "Migraciones: " + m.error_message());
        account = std::make_shared<SqliteAccountService>(db);
        inventory = std::make_shared<SqliteInventoryService>(db, account);
        TEST_CHECK(account->create_initial_owner("dueno_b19", "Dueño B19", kOwnerPwd, "dueno@cafeteria-itch.edu.mx").is_success(), "Alta del Dueño");
        login("dueno_b19", kOwnerPwd);
    }
    ~Env() {
        db.close();
        std::error_code ec;
        fs::remove_all(root, ec);
    }
    void login(const std::string& user, const std::string& pwd) {
        account->logout();
        TEST_CHECK(account->login(user, pwd).is_success(), "Login " + user);
    }
    void exec(const std::string& sql) {
        auto r = db.execute(sql);
        TEST_CHECK(r.is_success(), "SQL: " + sql + " -> " + r.error_message());
    }
    // Ingrediente con existencia y umbral exactos (unidades base).
    std::string ingredient(const std::string& name, const std::string& dim, const std::string& unit,
                           std::int64_t stock, std::int64_t threshold) {
        auto r = inventory->create_ingredient({name, dim, unit, threshold});
        TEST_CHECK(r.is_success(), "Ingrediente " + name + ": " + r.error_message());
        exec("UPDATE ingredients SET current_stock = " + std::to_string(stock) + " WHERE id = '" + r.value().id + "'");
        return r.value().id;
    }
};

// ---------------------------------------------------------------------------------------------------- unidades
void test_units() {
    using namespace app::domain;
    // Contra el código de ANTES de B19 (tabla generada, no escrita a mano)
    for (const auto& row : units_golden::kRows) {
        TEST_CHECK(format_quantity(row.amount, row.dimension, kIngredientQuantityStyle) == row.ingredient_style,
                   std::string("Estilo Ingredientes: ") + row.dimension + " " + std::to_string(row.amount)
                       + " esperado «" + row.ingredient_style + "» y salió «"
                       + format_quantity(row.amount, row.dimension, kIngredientQuantityStyle) + "»");
        TEST_CHECK(format_quantity(row.amount, row.dimension, kStockQuantityStyle) == row.stock_style,
                   std::string("Estilo Existencias: ") + row.dimension + " " + std::to_string(row.amount)
                       + " esperado «" + row.stock_style + "» y salió «"
                       + format_quantity(row.amount, row.dimension, kStockQuantityStyle) + "»");
    }
    // Ejemplos de la lista de compras
    TEST_CHECK(format_quantity(2500000, "MASS", kIngredientQuantityStyle) == "2.5 kg", "2500000 mg -> 2.5 kg");
    TEST_CHECK(format_quantity(750, "VOLUME", kIngredientQuantityStyle) == "750 ml", "750 ml -> 750 ml");
    TEST_CHECK(ShoppingListDto::quantity_text(0, "MASS") == "0 g", "cero de masa");
    TEST_CHECK(ShoppingListDto::quantity_text(0, "VOLUME") == "0 ml", "cero de volumen");
    TEST_CHECK(ShoppingListDto::quantity_text(0, "COUNT") == "0 pz", "cero de piezas");
    TEST_CHECK(ShoppingListDto::quantity_text(1500, "VOLUME") == "1.5 L", "1500 ml -> 1.5 L");
    std::cout << "UnitFormatTest: " << (sizeof(units_golden::kRows) / sizeof(units_golden::kRows[0]))
              << " valores iguales al código de antes en los dos estilos." << std::endl;
}

// ---------------------------------------------------------------------------------------------------- texto
ShoppingListDto sample_list() {
    ShoppingListDto l;
    l.generated_at = "2026-11-23 20:15:03";
    l.printed_by = "Dueño B19";
    auto add = [&](const char* name, const char* dim, std::int64_t cur, std::int64_t thr, const char* st) {
        ShoppingListItemDto i;
        i.ingredient_id = name; i.name = name; i.unit_dimension = dim; i.current_stock_base = cur;
        i.threshold_base = thr; i.stock_status = st;
        l.items.push_back(i);
    };
    add("Fruta T18", "MASS", 0, 0, "OUT");
    add("Leche entera de la marca La Granja", "VOLUME", 0, 2000, "OUT");
    add("Harina de trigo", "MASS", 2500000, 5000000, "LOW");
    return l;
}

size_t cols_of(const std::string& s) { return TicketDto::utf8_column_width(s); }

void test_text() {
    const auto l = sample_list();
    for (size_t cols : {size_t(32), size_t(42)}) {
        const std::string text = l.to_formatted_text(cols);
        const auto lines = split_lines(text);
        for (const auto& line : lines) {
            TEST_CHECK(cols_of(line) <= cols, "Línea de " + std::to_string(cols_of(line)) + " columnas en un ancho de "
                                                  + std::to_string(cols) + ": «" + line + "»");
        }
        TEST_CHECK(text.find("LISTA DE COMPRAS") != std::string::npos, "Título");
        TEST_CHECK(text.find("Fecha:   2026-11-23 20:15:03") != std::string::npos, "Fecha y hora local");
        TEST_CHECK(text.find("Imprime: Dueño B19") != std::string::npos, "Quien la imprime");
        TEST_CHECK(text.find("AGOTADOS (2)") != std::string::npos && text.find("POCO (1)") != std::string::npos, "Grupos");
        TEST_CHECK(text.find("Total: 3 ingredientes") != std::string::npos, "Total");
        TEST_CHECK(text.find("Folio") == std::string::npos && text.find("TOTAL:") == std::string::npos
                       && text.find("Metodo de Pago") == std::string::npos && text.find("Cant.") == std::string::npos,
                   "Sin cuerpo de venta");
        // El nombre largo nunca se corta: todas sus palabras salen completas, en una o dos líneas.
        for (const char* word : {"Leche", "entera", "de", "la", "marca", "La", "Granja"}) {
            TEST_CHECK(text.find(word) != std::string::npos, std::string("Palabra completa del nombre largo: ") + word);
        }
        // «hay X / mínimo Y» con unidades legibles
        TEST_CHECK(text.find("hay 2.5 kg / mínimo 5 kg") != std::string::npos, "hay 2.5 kg / mínimo 5 kg");
        TEST_CHECK(text.find("hay 0 ml / mínimo 2 L") != std::string::npos, "hay 0 ml / mínimo 2 L");
        TEST_CHECK(text.find("sin mínimo") != std::string::npos, "Agotado sin mínimo");
    }

    // Una línea con tildes mide EXACTAMENTE 32 columnas (33 bytes) y cabe en una línea a 32.
    {
        ShoppingListDto one;
        one.generated_at = "2026-11-23 20:15:03";
        one.printed_by = "X";
        ShoppingListItemDto i;
        i.name = "Fruta T18"; i.unit_dimension = "MASS"; i.stock_status = "OUT";
        one.items.push_back(i);
        const std::string expected = "Fruta T18 - hay 0 g / sin mínimo";
        TEST_CHECK(cols_of(expected) == 32 && expected.size() == 33, "El ejemplo mide 32 columnas y 33 bytes");
        const auto lines = split_lines(one.to_formatted_text(32));
        bool found = false;
        for (const auto& line : lines) if (line == expected) found = true;
        TEST_CHECK(found, "El ejemplo de 32 columnas cabe en una sola línea a 32");
        for (const auto& line : lines) TEST_CHECK(cols_of(line) <= 32, "Ninguna línea pasa de 32 columnas");
    }

    // Texto completo de referencia a 42 y a 32 columnas
    const std::string expected42 =
        "==========================================\n"
        "            Cafetería ITCH II             \n"
        "==========================================\n"
        "             LISTA DE COMPRAS             \n"
        "==========================================\n"
        "Fecha:   2026-11-23 20:15:03\n"
        "Imprime: Dueño B19\n"
        "------------------------------------------\n"
        "AGOTADOS (2)\n"
        "Fruta T18 - hay 0 g / sin mínimo\n"
        "Leche entera de la marca La Granja\n"
        "  hay 0 ml / mínimo 2 L\n"
        "POCO (1)\n"
        "Harina de trigo - hay 2.5 kg / mínimo 5 kg\n"
        "------------------------------------------\n"
        "Total: 3 ingredientes\n"
        "==========================================\n";
    const std::string expected32 =
        "================================\n"
        "       Cafetería ITCH II        \n"
        "================================\n"
        "        LISTA DE COMPRAS        \n"
        "================================\n"
        "Fecha:   2026-11-23 20:15:03\n"
        "Imprime: Dueño B19\n"
        "--------------------------------\n"
        "AGOTADOS (2)\n"
        "Fruta T18 - hay 0 g / sin mínimo\n"
        "Leche entera de la marca La\n"
        "Granja\n"
        "  hay 0 ml / mínimo 2 L\n"
        "POCO (1)\n"
        "Harina de trigo\n"
        "  hay 2.5 kg / mínimo 5 kg\n"
        "--------------------------------\n"
        "Total: 3 ingredientes\n"
        "================================\n";
    const std::string got42 = l.to_formatted_text(42);
    const std::string got32 = l.to_formatted_text(32);
    if (got42 != expected42) std::cerr << "---- 42 columnas (obtenido)\n" << got42 << "----" << std::endl;
    if (got32 != expected32) std::cerr << "---- 32 columnas (obtenido)\n" << got32 << "----" << std::endl;
    TEST_CHECK(got42 == expected42, "Texto completo a 42 columnas");
    TEST_CHECK(got32 == expected32, "Texto completo a 32 columnas");

    // Los datos del documento son copiables y comparables
    const auto t1 = l.to_ticket();
    const auto t2 = t1;
    TEST_CHECK(t1.document_lines == t2.document_lines && !t1.document_lines.empty(), "document_lines copiable y comparable");
    TEST_CHECK(t1.dialog_title.find("Lista de compras") == 0 && t1.banner_text.find("Folio") == std::string::npos,
               "Título y aviso del diálogo explícitos y sin folio");

    // Un ticket de venta sin document_lines no cambia (el golden de B18 lo prueba byte a byte)
    TicketDto sale;
    TEST_CHECK(sale.document_lines.empty() && sale.dialog_title.empty() && sale.banner_text.empty()
                   && sale.cashier_label == "Cajero:  ", "Valores por omisión del ticket de venta");
    std::cout << "ShoppingListTextTest: texto a 32 y 42 columnas correcto." << std::endl;
}

// ---------------------------------------------------------------------------------------------------- servicio
void test_shopping() {
    Env e;
    // Existencias y umbrales exactos
    e.ingredient("Harina Zeta", "MASS", "mg", 2500000, 5000000);     // LOW (2.5 kg de 5 kg)
    e.ingredient("Fruta Alfa", "MASS", "mg", 0, 0);                  // OUT sin mínimo (umbral 0)
    e.ingredient("Leche Granja", "VOLUME", "ml", 0, 2000);           // OUT con mínimo
    e.ingredient("Vasos", "COUNT", "pz", 10, 10);                    // LOW (igual al umbral)
    e.ingredient("Azucar", "MASS", "mg", 500, 1000);                 // LOW
    e.ingredient("Sal suficiente", "MASS", "mg", 5000, 100);         // OK
    e.ingredient("Sin aviso", "MASS", "mg", 7, 0);                   // OK: umbral 0 con existencia

    auto res = e.inventory->get_shopping_list();
    TEST_CHECK(res.is_success(), "get_shopping_list: " + res.error_message());
    const auto& list = res.value();

    // Orden: agotados primero (por nombre), luego los de poco (por nombre)
    std::vector<std::string> names;
    for (const auto& i : list.items) names.push_back(i.name);
    const std::vector<std::string> expected_names{"Fruta Alfa", "Leche Granja", "Azucar", "Harina Zeta", "Vasos"};
    TEST_CHECK(names == expected_names, "Orden de la lista: agotados primero y luego poco, por nombre");
    for (const auto& i : list.items) {
        TEST_CHECK(i.stock_status == "OUT" || i.stock_status == "LOW", "Solo OUT y LOW");
    }
    TEST_CHECK(!list.generated_at.empty() && list.generated_at.size() == 19, "Fecha y hora local");
    TEST_CHECK(list.printed_by == "Dueño B19", "Quien la imprime es el usuario actual: " + list.printed_by);

    // Mismo conjunto que get_stock_alerts, incluido el umbral 0 con existencia 0
    auto alerts = e.inventory->get_stock_alerts();
    TEST_CHECK(alerts.is_success(), "get_stock_alerts");
    std::set<std::string> alert_ids, list_ids;
    for (const auto& a : alerts.value()) alert_ids.insert(a.ingredient_id);
    for (const auto& i : list.items) list_ids.insert(i.ingredient_id);
    TEST_CHECK(alert_ids == list_ids, "El conjunto de la lista es exactamente el de get_stock_alerts");
    TEST_CHECK(list_ids.size() == 5, "Cinco ingredientes en la lista");

    // Cada item tiene el stock_status que muestra Existencias (list_ingredients y get_ingredient)
    auto all = e.inventory->list_ingredients();
    TEST_CHECK(all.is_success(), "list_ingredients");
    std::set<std::string> shown_not_ok;
    for (const auto& ing : all.value()) {
        if (ing.stock_status != "OK") shown_not_ok.insert(ing.id);
    }
    TEST_CHECK(shown_not_ok == list_ids, "Los ingredientes que Existencias marca como OUT/LOW son los de la lista");
    for (const auto& i : list.items) {
        auto g = e.inventory->get_ingredient(i.ingredient_id);
        TEST_CHECK(g.is_success() && g.value().stock_status == i.stock_status,
                   "stock_status de " + i.name + " igual al de Existencias");
    }
    // Existencia, mínimo y unidad
    for (const auto& i : list.items) {
        if (i.name == "Harina Zeta") {
            TEST_CHECK(i.current_stock_base == 2500000 && i.threshold_base == 5000000 && i.unit_dimension == "MASS"
                           && i.base_unit == "mg", "Harina: existencia, mínimo y unidad");
        }
        if (i.name == "Fruta Alfa") {
            TEST_CHECK(i.threshold_base == 0 && i.stock_status == "OUT", "Agotado sin mínimo sale en la lista");
        }
    }
    // El comprobante sale del servicio
    const std::string txt = list.to_formatted_text(42);
    TEST_CHECK(txt.find("hay 2.5 kg / mínimo 5 kg") != std::string::npos, "Texto con unidades legibles");
    TEST_CHECK(txt.find("Fruta Alfa - hay 0 g / sin mínimo") != std::string::npos, "Texto del agotado sin mínimo");

    // Sin nada en poco ni agotado: lista vacía (la interfaz avisa y no imprime)
    e.exec("UPDATE ingredients SET current_stock = 1000000, low_stock_threshold = 1");
    auto empty = e.inventory->get_shopping_list();
    TEST_CHECK(empty.is_success() && empty.value().items.empty(), "Con todo en orden la lista está vacía");

    // Permisos: sin sesión, sin inventory.view y con inventory.view
    e.account->logout();
    auto no_session = e.inventory->get_shopping_list();
    TEST_CHECK(!no_session.is_success() && no_session.error_code() == ErrorCode::Forbidden, "Sin sesión: Forbidden");
    e.login("dueno_b19", kOwnerPwd);
    auto role_view = e.account->create_role({"Solo ver B19", "Consulta de inventario", {"inventory.view"}});
    TEST_CHECK(role_view.is_success(), "Rol con inventory.view: " + role_view.error_message());
    CreateUserDto v{"ver_b19", "Ver B19", kUserPwd, role_view.value().id, "ver@cafeteria-itch.edu.mx"};
    TEST_CHECK(e.account->create_user(v).is_success(), "Alta de quien solo ve");
    auto role_none = e.account->create_role({"Sin inventario B19", "Solo vende", {"pos.sell"}});
    TEST_CHECK(role_none.is_success(), "Rol sin inventory.view");
    CreateUserDto n{"vende_b19", "Vende B19", kUserPwd, role_none.value().id, "vende@cafeteria-itch.edu.mx"};
    TEST_CHECK(e.account->create_user(n).is_success(), "Alta de quien solo vende");
    e.exec("UPDATE ingredients SET current_stock = 0 WHERE name = 'Fruta Alfa'");
    e.login("vende_b19", kUserPwd);
    auto denied = e.inventory->get_shopping_list();
    TEST_CHECK(!denied.is_success() && denied.error_code() == ErrorCode::Forbidden, "Sin inventory.view: Forbidden");
    e.login("ver_b19", kUserPwd);
    auto allowed = e.inventory->get_shopping_list();
    TEST_CHECK(allowed.is_success() && allowed.value().items.size() == 1 && allowed.value().printed_by == "Ver B19",
               "Con inventory.view se obtiene la lista y quien la imprime");

    // Mock: misma regla
    MockInventoryService mock;
    auto mres = mock.get_shopping_list();
    TEST_CHECK(mres.is_success(), "Mock: get_shopping_list");
    bool seen_low = false;
    for (const auto& i : mres.value().items) {
        if (i.stock_status == "LOW") seen_low = true;
        TEST_CHECK(!(seen_low && i.stock_status == "OUT"), "Mock: los agotados van antes que los de poco");
    }
    std::cout << "ShoppingListTest: orden, filtro OUT y LOW, umbral 0, mismo conjunto que get_stock_alerts, permisos y mock correctos." << std::endl;
}

} // namespace

int main(int argc, char** argv) {
    const std::string which = argc > 1 ? argv[1] : "all";
    if (which == "units" || which == "all") test_units();
    if (which == "text" || which == "all") test_text();
    if (which == "shopping" || which == "all") test_shopping();
    std::cout << "[OK] Prueba B19: " << which << std::endl;
    return 0;
}
