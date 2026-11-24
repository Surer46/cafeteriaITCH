#ifndef APP_CONTRACTS_SHOPPING_LIST_HPP
#define APP_CONTRACTS_SHOPPING_LIST_HPP

#include <cstdint>
#include <string>
#include <vector>
#include "app/contracts/sale_service.hpp"
#include "app/domain/quantity_format.hpp"

namespace app::contracts {

// B19: un ingrediente de la lista de compras. stock_status es el mismo que muestra Existencias:
// "OUT" (sin existencia: <= 0) o "LOW" (con umbral > 0 y existencia <= umbral).
struct ShoppingListItemDto {
    std::string ingredient_id;
    std::string name;
    std::string unit_dimension;   // MASS, VOLUME, COUNT
    std::string base_unit;        // mg, ml, pz
    std::int64_t current_stock_base{0};
    std::int64_t threshold_base{0};   // 0 = el ingrediente no tiene mínimo
    std::string stock_status;         // OUT | LOW
};

// B19: lista de compras de lo que está en poco o agotado. Los agotados van primero, luego los de poco; dentro de cada
// grupo por nombre. El texto del comprobante sale de aquí para que cualquier pantalla lo imprima igual.
struct ShoppingListDto {
    std::string business_name{"Cafetería ITCH II"};
    std::string generated_at;   // hora local «AAAA-MM-DD HH:MM:SS»
    std::string printed_by;     // quien la imprime
    std::vector<ShoppingListItemDto> items;

    static std::string quantity_text(std::int64_t amount_base, const std::string& unit_dimension) {
        if (amount_base == 0) {
            // «0 g», «0 ml», «0 pz»: un cero no necesita la escala de miligramos.
            return std::string("0 ") + (unit_dimension == "MASS" ? "g" : unit_dimension == "VOLUME" ? "ml" : "pz");
        }
        return domain::format_quantity(amount_base, unit_dimension, domain::kIngredientQuantityStyle);
    }

    // «hay X / mínimo Y»; sin mínimo (umbral 0): «hay X / sin mínimo».
    static std::string detail_text(const ShoppingListItemDto& it) {
        std::string d = "hay " + quantity_text(it.current_stock_base, it.unit_dimension) + " / ";
        d += it.threshold_base > 0 ? "mínimo " + quantity_text(it.threshold_base, it.unit_dimension) : std::string("sin mínimo");
        return d;
    }

    // Comprobante como documento del ticket: el ticket lo dibuja a 32 columnas (55 mm), 42 (80 mm) o las que sean.
    TicketDto to_ticket() const {
        TicketDto t;
        t.business_name = business_name;
        t.created_at = generated_at;
        t.cashier_name = printed_by;
        t.cashier_label = "Imprime: ";
        t.document_title = "LISTA DE COMPRAS";
        t.thanks_text.clear();
        t.dialog_title = "Lista de compras — Cafetería ITCH II";
        t.banner_text = "Lista de compras lista para imprimir";
        t.print_job_name = "Lista de compras";
        t.dialog_question = "¿Deseas imprimir la lista de compras?";
        t.dialog_hint = "Es una impresión de consulta: no modifica el inventario ni se guarda. Puedes generarla otra vez cuando quieras.";
        t.outcome_note = "La lista no modifica el inventario; puedes generarla e imprimirla otra vez cuando quieras.";

        std::size_t out_count = 0, low_count = 0;
        for (const auto& it : items) (it.stock_status == "OUT" ? out_count : low_count)++;
        auto add_group = [&](const char* title, const char* status, std::size_t count) {
            if (count == 0) return;
            TicketDocumentLine h;
            h.kind = TicketDocumentLine::Kind::Heading;
            h.text = std::string(title) + " (" + std::to_string(count) + ")";
            t.document_lines.push_back(h);
            for (const auto& it : items) {
                if (it.stock_status != status) continue;
                TicketDocumentLine l;
                l.kind = TicketDocumentLine::Kind::Item;
                l.text = it.name;
                l.detail = detail_text(it);
                t.document_lines.push_back(l);
            }
        };
        add_group("AGOTADOS", "OUT", out_count);
        add_group("POCO", "LOW", low_count);

        TicketDocumentLine sep;
        sep.kind = TicketDocumentLine::Kind::Separator;
        t.document_lines.push_back(sep);
        TicketDocumentLine total;
        total.kind = TicketDocumentLine::Kind::Text;
        const std::size_t n = items.size();
        total.text = "Total: " + std::to_string(n) + (n == 1 ? " ingrediente" : " ingredientes");
        t.document_lines.push_back(total);
        return t;
    }

    std::string to_formatted_text(std::size_t max_cols = 42) const { return to_ticket().to_formatted_text(max_cols); }
};

} // namespace app::contracts

#endif // APP_CONTRACTS_SHOPPING_LIST_HPP
