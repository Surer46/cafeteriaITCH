#include "app/services/import_parsing.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include "app/domain/csv_reader.hpp"
#include "app/domain/quantity_format.hpp"
#include "app/contracts/tax_rate.hpp"
#include "app/services/fiscal_text.hpp"

namespace app::services::importing {

namespace fs = std::filesystem;
using contracts::ImportKind;

namespace {

std::string trim(const std::string& s) {
    const std::size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    const std::size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}

// Nombre de columna normalizado: minúsculas, sin acentos y sin espacios alrededor.
std::string column_key(const std::string& header) {
    const std::string folded = fold_case(trim(header));
    std::string out;
    for (std::size_t i = 0; i < folded.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(folded[i]);
        if (c == 0xC3 && i + 1 < folded.size()) {
            const unsigned char d = static_cast<unsigned char>(folded[i + 1]);
            const char plain = d == 0xA1 ? 'a' : d == 0xA9 ? 'e' : d == 0xAD ? 'i' : d == 0xB3 ? 'o' : (d == 0xBA || d == 0xBC) ? 'u' : 0;
            if (plain) {
                out.push_back(plain);
                ++i;
                continue;
            }
        }
        out.push_back(folded[i]);
    }
    return out;
}

struct ColumnSet {
    std::vector<std::string> required;
    std::vector<std::string> optional;
};

ColumnSet columns_of(ImportKind kind) {
    switch (kind) {
        case ImportKind::Products:
            return {{"sku", "nombre", "categoria", "precio", "tipo", "controla_existencia"},
                    {"codigo_barras", "activo", "impuesto", "tasa_impuesto", "clave_producto", "clave_unidad"}};
        case ImportKind::Ingredients:
            return {{"nombre", "medida"}, {"minimo", "existencia_inicial", "costo_total_inicial"}};
        case ImportKind::Recipes:
            return {{"sku_producto", "ingrediente", "cantidad"}, {}};
        case ImportKind::ProductTaxes:
            return {{"sku"}, {"impuesto", "tasa_impuesto", "clave_producto", "clave_unidad"}};
    }
    return {};
}

std::string join(const std::vector<std::string>& parts, const std::string& sep) {
    std::string out;
    for (const auto& p : parts) {
        if (!out.empty()) out += sep;
        out += p;
    }
    return out;
}

std::vector<std::string> quoted(const std::vector<std::string>& names) {
    std::vector<std::string> out;
    for (const auto& n : names) out.push_back("«" + n + "»");
    return out;
}

// Una fila ya separada: valores por nombre de columna.
struct Row {
    std::size_t number{0};
    std::map<std::string, std::string> values;
    std::string column_error;   // la fila no tiene las mismas columnas que el encabezado
    std::string get(const std::string& key) const {
        auto it = values.find(key);
        return it == values.end() ? std::string() : it->second;
    }
};

struct Table {
    std::vector<std::string> file_errors;
    std::vector<std::string> warnings;
    std::vector<Row> rows;
};

Table read_table(const std::string& path, ImportKind kind) {
    Table table;
    std::error_code ec;
    const fs::path file = fs::u8path(path);
    if (!fs::is_regular_file(file, ec)) {
        table.file_errors.push_back("No se encontró el archivo.");
        return table;
    }
    const auto size = fs::file_size(file, ec);
    if (ec) {
        table.file_errors.push_back("No se pudo leer el archivo.");
        return table;
    }
    if (size > kMaxFileBytes) {
        table.file_errors.push_back("El archivo pasa de 5 MB. Divídelo en archivos más pequeños.");
        return table;
    }
    std::ifstream in(file, std::ios::binary);
    if (!in) {
        table.file_errors.push_back("No se pudo abrir el archivo (¿está abierto en otro programa?).");
        return table;
    }
    std::string bytes((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (bytes.size() > kMaxFileBytes) {
        table.file_errors.push_back("El archivo pasa de 5 MB. Divídelo en archivos más pequeños.");
        return table;
    }
    if (bytes.find('\0') != std::string::npos) {
        table.file_errors.push_back("El archivo no es un CSV de texto (guárdalo como CSV desde tu hoja de cálculo).");
        return table;
    }
    bool cp1252 = false;
    const std::string text = domain::decode_csv_bytes(bytes, cp1252);
    if (cp1252) {
        table.warnings.push_back("El archivo no está en UTF-8; se leyó como Windows-1252. Revisa los acentos.");
    }

    // Separador: coma o punto y coma, el que produzca el encabezado esperado.
    const ColumnSet expected = columns_of(kind);
    const std::set<std::string> required(expected.required.begin(), expected.required.end());
    std::set<std::string> known = required;
    known.insert(expected.optional.begin(), expected.optional.end());

    char delimiter = 0;
    std::vector<std::string> keys;
    std::vector<std::string> best_missing, best_unknown;
    std::size_t best_score = 0;
    bool any_header = false;
    bool have_best = false;   // el motivo se toma del separador que reconoce más columnas
    for (char candidate : {',', ';'}) {
        const auto head = domain::parse_csv(text, candidate, 1);
        if (head.records.empty()) continue;
        any_header = true;
        std::vector<std::string> names;
        std::set<std::string> seen;
        std::vector<std::string> unknown, missing;
        bool duplicated = false;
        std::size_t score = 0;
        for (const auto& f : head.records.front().fields) {
            const std::string key = column_key(f);
            names.push_back(key);
            if (!seen.insert(key).second) duplicated = true;
            if (known.count(key)) ++score; else unknown.push_back(trim(f));
        }
        for (const auto& r : expected.required) {
            if (!seen.count(r)) missing.push_back(r);
        }
        if (missing.empty() && unknown.empty() && !duplicated) {
            delimiter = candidate;
            keys = names;
            break;
        }
        if (!have_best || score > best_score) {
            have_best = true;
            best_score = score;
            best_missing = missing;
            best_unknown = unknown;
        }
    }
    if (delimiter == 0) {
        if (!any_header) {
            table.file_errors.push_back("El archivo está vacío.");
            return table;
        }
        std::string msg = "Encabezado incorrecto para " + std::string(contracts::import_kind_label(kind)) + ".";
        if (!best_missing.empty()) msg += " Faltan: " + join(quoted(best_missing), ", ") + ".";
        if (!best_unknown.empty()) msg += " Sobran o no se reconocen: " + join(quoted(best_unknown), ", ") + ".";
        if (best_missing.empty() && best_unknown.empty()) msg += " Hay columnas repetidas.";
        msg += " Usa la plantilla (Guardar plantilla).";
        table.file_errors.push_back(msg);
        return table;
    }

    const auto parsed = domain::parse_csv(text, delimiter, kMaxDataRows + 1);
    if (parsed.records.size() > kMaxDataRows + 1) {
        table.file_errors.push_back("El archivo tiene más de 5000 filas. Divídelo en archivos más pequeños.");
        return table;
    }
    if (!parsed.error.empty()) {
        table.file_errors.push_back(parsed.error);
        return table;
    }
    if (parsed.records.size() <= 1) {
        table.file_errors.push_back("El archivo no tiene filas de datos, solo el encabezado.");
        return table;
    }
    for (std::size_t i = 1; i < parsed.records.size(); ++i) {
        const auto& rec = parsed.records[i];
        Row row;
        row.number = rec.number;
        if (rec.fields.size() != keys.size()) {
            row.column_error = "La fila tiene " + std::to_string(rec.fields.size()) + " columnas y el encabezado "
                               + std::to_string(keys.size())
                               + "; si usas coma decimal, guarda con punto y coma o pon el valor entre comillas.";
        }
        for (std::size_t c = 0; c < keys.size() && c < rec.fields.size(); ++c) {
            row.values[keys[c]] = trim(rec.fields[c]);
        }
        table.rows.push_back(std::move(row));
    }
    return table;
}

// Precio o costo: «$» opcional y hasta 2 decimales; se admite coma decimal si no hay punto; sin separadores de miles.
bool parse_amount(const std::string& raw, const std::string& what, contracts::Money& out, std::string& error) {
    std::string text = trim(raw);
    const std::size_t comma = text.find(',');
    if (comma != std::string::npos) {
        const std::string tail = text.substr(comma + 1);
        const bool decimal_comma = text.find('.') == std::string::npos && tail.find(',') == std::string::npos &&
                                   !tail.empty() && tail.size() <= 2 &&
                                   tail.find_first_not_of("0123456789") == std::string::npos;
        if (!decimal_comma) {
            error = what + " «" + raw + "» no es válido: no se admiten separadores de miles y como máximo 2 decimales.";
            return false;
        }
        text[comma] = '.';
    }
    auto res = contracts::Money::try_parse(text);
    if (!res.is_success()) {
        error = what + " «" + raw + "» no es válido: " + res.error_message();
        return false;
    }
    out = res.value();
    return true;
}

// «si»/«sí»/«no»: devuelve false si no es ninguno.
bool parse_yes_no(const std::string& raw, bool& out) {
    const std::string v = column_key(raw);
    if (v == "si") { out = true; return true; }
    if (v == "no") { out = false; return true; }
    return false;
}

template <class Record>
void fill_file_info(ParsedFile<Record>& file, const std::string& path, const Table& table) {
    file.present = true;
    file.file_name = file_name_of(path);
    file.file_errors = table.file_errors;
    file.warnings = table.warnings;
}

void parse_ingredients(const std::string& path, ParsedFile<IngredientRecord>& out) {
    const Table table = read_table(path, ImportKind::Ingredients);
    fill_file_info(out, path, table);
    std::map<std::string, std::size_t> names;
    for (const auto& row : table.rows) {
        IngredientRecord r;
        r.row = row.number;
        r.name = row.get("nombre");
        if (!row.column_error.empty()) {
            r.errors.push_back(row.column_error);
            out.records.push_back(std::move(r));
            continue;
        }
        if (r.name.empty()) r.errors.push_back("Falta el nombre del ingrediente.");
        else {
            auto ins = names.emplace(fold_case(r.name), row.number);
            if (!ins.second) r.errors.push_back("El nombre está repetido en el archivo (fila " + std::to_string(ins.first->second) + ").");
        }
        const std::string measure = column_key(row.get("medida"));
        if (measure == "peso") { r.dimension = "MASS"; r.base_unit = "mg"; }
        else if (measure == "volumen") { r.dimension = "VOLUME"; r.base_unit = "ml"; }
        else if (measure == "pieza" || measure == "piezas") { r.dimension = "COUNT"; r.base_unit = "pz"; }
        else r.errors.push_back("La medida debe ser peso, volumen o pieza.");

        if (!r.dimension.empty()) {
            const std::string minimum = row.get("minimo");
            if (!minimum.empty()) {
                auto q = domain::parse_quantity(minimum, r.dimension);
                if (q.is_success()) r.minimum = q.value();
                else r.errors.push_back("Mínimo: " + q.error_message());
            }
            const std::string initial = row.get("existencia_inicial");
            bool initial_ok = true;
            if (!initial.empty()) {
                auto q = domain::parse_quantity(initial, r.dimension);
                if (q.is_success()) r.initial = q.value();
                else { r.errors.push_back("Existencia inicial: " + q.error_message()); initial_ok = false; }
            }
            const std::string cost = row.get("costo_total_inicial");
            if (initial_ok && r.initial > 0 && cost.empty()) {
                r.errors.push_back("Falta el costo total inicial: es obligatorio si hay existencia inicial.");
            } else if (!cost.empty()) {
                std::string error;
                if (!parse_amount(cost, "El costo total inicial", r.initial_cost, error)) r.errors.push_back(error);
                else if (initial_ok && r.initial == 0) r.errors.push_back("Hay un costo total inicial sin existencia inicial.");
            }
        }
        out.records.push_back(std::move(r));
    }
}

// B23: impuesto (nombre y tasa, siempre las dos columnas) y claves, con la validación del diálogo «Impuesto y claves».
void parse_tax_fields(const Row& row, TaxFields& out, std::vector<std::string>& errors) {
    out.tax_name = row.get("impuesto");
    const std::string rate = row.get("tasa_impuesto");
    if (!rate.empty()) {
        out.rate_ok = contracts::parse_tax_rate(rate, out.rate_bp);
        if (!out.rate_ok) {
            errors.push_back("La tasa «" + rate + "» no es válida: de 0 a 100, con hasta 2 decimales (por ejemplo 16 o 10.5).");
        }
    }
    if (!out.tax_name.empty() && rate.empty()) {
        errors.push_back("Falta tasa_impuesto: escribe el impuesto y su tasa, o deja vacías las dos columnas.");
    } else if (out.tax_name.empty() && !rate.empty()) {
        errors.push_back("Falta impuesto: hay una tasa sin el nombre del impuesto (escribe las dos columnas o ninguna).");
    }
    out.product_key = row.get("clave_producto");
    out.unit_key = row.get("clave_unidad");
    for (const auto& e : {check_fiscal_text(out.product_key, "La clave de producto", 0, kMaxTaxKeyChars),
                          check_fiscal_text(out.unit_key, "La clave de unidad", 0, kMaxTaxKeyChars)}) {
        if (!e.empty()) errors.push_back(e);
    }
}

void parse_product_taxes(const std::string& path, ParsedFile<ProductTaxRecord>& out) {
    const Table table = read_table(path, ImportKind::ProductTaxes);
    fill_file_info(out, path, table);
    std::map<std::string, std::size_t> skus;
    for (const auto& row : table.rows) {
        ProductTaxRecord r;
        r.row = row.number;
        r.sku = row.get("sku");
        if (!row.column_error.empty()) {
            r.errors.push_back(row.column_error);
            out.records.push_back(std::move(r));
            continue;
        }
        if (r.sku.empty()) r.errors.push_back("Falta el SKU.");
        else {
            auto ins = skus.emplace(r.sku, row.number);
            if (!ins.second) r.errors.push_back("El SKU está repetido en el archivo (fila " + std::to_string(ins.first->second) + ").");
        }
        parse_tax_fields(row, r.tax, r.errors);
        out.records.push_back(std::move(r));
    }
}

void parse_products(const std::string& path, ParsedFile<ProductRecord>& out) {
    const Table table = read_table(path, ImportKind::Products);
    fill_file_info(out, path, table);
    std::map<std::string, std::size_t> skus, barcodes;
    for (const auto& row : table.rows) {
        ProductRecord r;
        r.row = row.number;
        r.sku = row.get("sku");
        r.name = row.get("nombre");
        if (!row.column_error.empty()) {
            r.errors.push_back(row.column_error);
            out.records.push_back(std::move(r));
            continue;
        }
        r.category = row.get("categoria");
        r.barcode = row.get("codigo_barras");
        if (r.sku.empty()) r.errors.push_back("Falta el SKU.");
        else {
            auto ins = skus.emplace(r.sku, row.number);
            if (!ins.second) r.errors.push_back("El SKU está repetido en el archivo (fila " + std::to_string(ins.first->second) + ").");
        }
        if (!r.barcode.empty()) {
            auto ins = barcodes.emplace(r.barcode, row.number);
            if (!ins.second) r.errors.push_back("El código de barras está repetido en el archivo (fila " + std::to_string(ins.first->second) + ").");
        }
        if (r.name.empty()) r.errors.push_back("Falta el nombre del producto.");
        if (r.category.empty()) r.errors.push_back("Falta la categoría.");
        const std::string price = row.get("precio");
        if (price.empty()) r.errors.push_back("Falta el precio.");
        else {
            std::string error;
            if (!parse_amount(price, "El precio", r.price, error)) r.errors.push_back(error);
        }
        const std::string type = column_key(row.get("tipo"));
        const bool is_direct = type == "directo";
        if (type == "preparado") r.prepared = true;
        else if (!is_direct) r.errors.push_back("El tipo debe ser directo o preparado.");
        const std::string active = row.get("activo");
        if (!active.empty() && !parse_yes_no(active, r.active)) r.errors.push_back("La columna activo debe ser si o no.");
        const std::string stock = row.get("controla_existencia");
        if (is_direct) {
            if (!parse_yes_no(stock, r.track_stock)) r.errors.push_back("controla_existencia es obligatoria (si o no) para un producto directo.");
        } else if (r.prepared && !stock.empty()) {
            r.errors.push_back("controla_existencia debe ir vacía en un producto preparado (sus existencias salen de la receta).");
        }
        parse_tax_fields(row, r.tax, r.errors);
        out.records.push_back(std::move(r));
    }
}

void parse_recipes(const std::string& path, ParsedFile<RecipeRecord>& out) {
    const Table table = read_table(path, ImportKind::Recipes);
    fill_file_info(out, path, table);
    std::map<std::pair<std::string, std::string>, std::size_t> lines;
    for (const auto& row : table.rows) {
        RecipeRecord r;
        r.row = row.number;
        r.sku = row.get("sku_producto");
        r.ingredient = row.get("ingrediente");
        r.quantity_text = row.get("cantidad");
        if (!row.column_error.empty()) {
            r.errors.push_back(row.column_error);
            out.records.push_back(std::move(r));
            continue;
        }
        if (r.sku.empty()) r.errors.push_back("Falta el SKU del producto.");
        if (r.ingredient.empty()) r.errors.push_back("Falta el ingrediente.");
        if (r.quantity_text.empty()) r.errors.push_back("Falta la cantidad.");
        if (!r.sku.empty() && !r.ingredient.empty()) {
            auto ins = lines.emplace(std::make_pair(r.sku, fold_case(r.ingredient)), row.number);
            if (!ins.second) r.errors.push_back("El ingrediente está repetido en la receta de este producto (fila " + std::to_string(ins.first->second) + ").");
        }
        out.records.push_back(std::move(r));
    }
}

} // namespace

std::string fold_case(const std::string& text) {
    std::string out = text;
    for (std::size_t i = 0; i < out.size(); ++i) {
        const unsigned char c = static_cast<unsigned char>(out[i]);
        if (c >= 'A' && c <= 'Z') {
            out[i] = static_cast<char>(c - 'A' + 'a');
        } else if (c == 0xC3 && i + 1 < out.size()) {
            const unsigned char d = static_cast<unsigned char>(out[i + 1]);
            if (d >= 0x80 && d <= 0x9E && d != 0x97) out[i + 1] = static_cast<char>(d + 0x20);
            ++i;
        }
    }
    return out;
}

std::string file_name_of(const std::string& path) {
    const std::size_t cut = path.find_last_of("/\\");
    return cut == std::string::npos ? path : path.substr(cut + 1);
}

ParsedBatch parse_batch(const contracts::ImportBatchDto& batch) {
    ParsedBatch parsed;
    if (!batch.ingredients_path.empty()) parse_ingredients(batch.ingredients_path, parsed.ingredients);
    if (!batch.products_path.empty()) parse_products(batch.products_path, parsed.products);
    if (!batch.recipes_path.empty()) parse_recipes(batch.recipes_path, parsed.recipes);
    if (!batch.product_taxes_path.empty()) parse_product_taxes(batch.product_taxes_path, parsed.product_taxes);

    // Reglas entre archivos que no dependen de la base de datos.
    std::map<std::string, const ProductRecord*> batch_products;
    for (const auto& p : parsed.products.records) {
        if (!p.sku.empty()) batch_products.emplace(p.sku, &p);
    }
    for (auto& t : parsed.product_taxes.records) {
        if (!t.sku.empty() && batch_products.count(t.sku)) {
            t.errors.push_back("Este SKU viene en el archivo de productos de este lote: pon ahí su impuesto y sus claves.");
        }
    }
    std::set<std::string> with_recipe;
    for (auto& r : parsed.recipes.records) {
        if (r.sku.empty()) continue;
        with_recipe.insert(r.sku);
        auto it = batch_products.find(r.sku);
        if (it != batch_products.end() && !it->second->prepared && it->second->errors.empty()) {
            r.errors.push_back("Un producto directo no lleva receta.");
        }
    }
    // Si el archivo de recetas no se pudo leer, no se acusa además a los preparados de no tener receta.
    const bool recipes_unreadable = parsed.recipes.present && !parsed.recipes.file_errors.empty();
    for (auto& p : parsed.products.records) {
        if (p.prepared && !recipes_unreadable && !p.sku.empty() && !with_recipe.count(p.sku)) {
            p.errors.push_back("Un producto preparado necesita su receta en el archivo de recetas de este mismo lote.");
        }
    }
    return parsed;
}

namespace {

// Texto de una fila correcta: lo que hará la importación.
std::string ok_message(const ProductRecord& r) {
    std::string out = "Se creará";
    if (r.tax.names_tax()) {
        const std::string label = r.tax.tax_label.empty() ? contracts::tax_label(r.tax.tax_name, r.tax.rate_bp) : r.tax.tax_label;
        out += " · impuesto " + label;
    }
    if (!r.tax.product_key.empty()) out += " · clave de producto «" + r.tax.product_key + "»";
    if (!r.tax.unit_key.empty()) out += " · clave de unidad «" + r.tax.unit_key + "»";
    return out;
}
std::string ok_message(const ProductTaxRecord& r) { return r.note.empty() ? std::string("Se asignará") : r.note; }
std::string ok_message(const IngredientRecord&) { return "Se creará"; }
std::string ok_message(const RecipeRecord&) { return "Se creará"; }

} // namespace

contracts::ImportPreviewDto build_preview(const ParsedBatch& batch) {
    contracts::ImportPreviewDto preview;
    auto add_file = [&](const auto& file, ImportKind kind, const auto& label_of) {
        if (!file.present) return;
        for (const auto& e : file.file_errors) preview.file_errors.push_back(file.file_name + ": " + e);
        for (const auto& w : file.warnings) preview.warnings.push_back(file.file_name + ": " + w);
        for (const auto& rec : file.records) {
            contracts::ImportRowDto row;
            row.kind = kind;
            row.file_name = file.file_name;
            row.row_number = rec.row;
            row.ok = rec.errors.empty();
            row.label = label_of(rec);
            row.message = row.ok ? ok_message(rec) : join(rec.errors, " ");
            if (row.ok) ++preview.ok_rows; else ++preview.error_rows;
            preview.rows.push_back(std::move(row));
        }
    };
    add_file(batch.ingredients, ImportKind::Ingredients, [](const IngredientRecord& r) { return r.name; });
    add_file(batch.products, ImportKind::Products,
             [](const ProductRecord& r) { return r.name.empty() ? r.sku : r.sku + " " + r.name; });
    add_file(batch.recipes, ImportKind::Recipes,
             [](const RecipeRecord& r) { return r.sku + " / " + r.ingredient; });
    add_file(batch.product_taxes, ImportKind::ProductTaxes,
             [](const ProductTaxRecord& r) { return r.name.empty() ? r.sku : r.sku + " " + r.name; });
    return preview;
}

std::string template_text(ImportKind kind) {
    std::vector<std::string> lines;
    switch (kind) {
        case ImportKind::Products:
            lines = {"sku,nombre,categoria,precio,codigo_barras,tipo,activo,controla_existencia,impuesto,tasa_impuesto,"
                     "clave_producto,clave_unidad",
                     "CAF-01,Café con leche,Bebidas,35.00,7501000000011,preparado,si,,,,,",
                     "GAL-01,Galleta de avena,Postres,$18.50,,directo,si,no,,,,",
                     "REF-01,Refresco de lata,Bebidas,22.00,7501000000028,directo,si,si,,,,"};
            break;
        case ImportKind::Ingredients:
            lines = {"nombre,medida,minimo,existencia_inicial,costo_total_inicial",
                     "Café molido,peso,500 g,2 kg,360.00",
                     "Leche entera,volumen,2 L,10 L,240.00",
                     "Vasos,pieza,50 pz,200 pz,$300.00",
                     "Azúcar,peso,1 kg,,"};
            break;
        case ImportKind::Recipes:
            lines = {"sku_producto,ingrediente,cantidad",
                     "CAF-01,Café molido,18 g",
                     "CAF-01,Leche entera,200 ml",
                     "CAF-01,Vasos,1 pz"};
            break;
        case ImportKind::ProductTaxes:
            // Los SKU de la plantilla de productos; con las demás celdas vacías no cambia nada.
            lines = {"sku,impuesto,tasa_impuesto,clave_producto,clave_unidad",
                     "CAF-01,,,,",
                     "GAL-01,,,,"};
            break;
    }
    std::string out = "\xEF\xBB\xBF";
    for (const auto& l : lines) out += l + "\r\n";
    return out;
}

} // namespace app::services::importing
