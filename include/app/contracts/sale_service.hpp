#ifndef APP_CONTRACTS_SALE_SERVICE_HPP
#define APP_CONTRACTS_SALE_SERVICE_HPP

#include <string>
#include <vector>
#include <optional>
#include <sstream>
#include <iomanip>
#include "app/contracts/result.hpp"
#include "app/contracts/money.hpp"
#include "app/contracts/dto.hpp"
#include "app/contracts/tax_rate.hpp"
#include "app/contracts/text_width.hpp"

namespace app::contracts {

enum class PaymentMethod {
    Efectivo,
    Tarjeta,
    Transferencia
};

inline const char* to_string(PaymentMethod method) {
    switch (method) {
        case PaymentMethod::Efectivo: return "EFECTIVO";
        case PaymentMethod::Tarjeta: return "TARJETA";
        case PaymentMethod::Transferencia: return "TRANSFERENCIA";
        default: return "DESCONOCIDO";
    }
}

struct SaleConfirmationDto {
    std::string sale_id;
    std::string folio;
    // B18: lo COBRADO (neto de productos + cargo por tarjeta). Con el cargo desactivado es el neto, como siempre.
    Money total;
    Money cash_received;
    Money change;
    PaymentMethod payment_method;
    std::string created_at;
    Money products_total{Money::zero()};   // B18: neto de productos (ya con descuentos)
    Money card_surcharge{Money::zero()};   // B18: cargo extra por pago con tarjeta (0 si no es Tarjeta o está desactivado)
    Money added_tax{Money::zero()};        // B25: impuesto sumado a los precios sin impuesto (ya dentro de products_total)
};

// B18: lo que se cobraría con el método elegido, para mostrarlo ANTES de confirmar.
struct CheckoutPreviewDto {
    PaymentMethod payment_method{PaymentMethod::Efectivo};
    Money products_total{Money::zero()};    // neto de productos del carrito, ya con descuentos (B25: con el impuesto agregado)
    // B25: con precios sin impuesto, products_total = products_net + added_tax. Con el impuesto incluido: added_tax 0.
    PriceTaxMode price_mode{PriceTaxMode::Included};
    Money products_net{Money::zero()};      // productos con descuentos, sin el impuesto agregado
    Money added_tax{Money::zero()};
    Money discount{Money::zero()};          // descuento de promociones incluido en el neto
    Money manual_discount{Money::zero()};   // B21: descuento manual incluido en el neto
    Money card_surcharge{Money::zero()};    // solo con Tarjeta
    Money charged_total{Money::zero()};     // products_total + card_surcharge
    std::int64_t percent_hundredths{0};     // configuración usada (150 = 1.50 %)
    Money fixed{Money::zero()};
};

// B18: reembolso de una venta, como aparece en el ticket y la consulta de la venta.
struct TicketRefundLineDto {
    std::string product_name;
    std::int64_t quantity{0};
    Money amount{Money::zero()};
};

struct TicketRefundDto {
    std::string refund_folio;
    std::string created_at;
    Money amount{Money::zero()};
    std::string reason;
    std::vector<TicketRefundLineDto> lines;
};

// B22: impuesto incluido en la venta, sumado por (nombre, tasa).
struct TicketTaxLineDto {
    std::string name;
    std::int64_t rate_bp{0};
    Money tax{Money::zero()};
};

struct TicketLineItemDto {
    std::string product_name;
    std::int64_t quantity{1};
    Money unit_price{Money::zero()};
    Money subtotal{Money::zero()};   // cantidad * precio, sin descuento
    std::string notes;
    // B14: instantánea de la promoción aplicada al cobrar (no cambia si luego se edita la promoción).
    Money discount{Money::zero()};
    std::string promotion_name;
    bool show_unit_detail{true};   // T17: false oculta la línea «(2 x $5.00)» (comprobante de reembolso)
};

// B19: línea de un documento impreso que no es una venta (por ejemplo la lista de compras). Son solo datos: el ticket
// los dibuja a cualquier ancho de columnas.
//   Heading:   texto de encabezado de grupo (se parte por palabras).
//   Item:      «text - detail» en una línea si cabe; si no, text partido por palabras y detail en una línea sangrada.
//   Separator: línea de guiones.
//   Text:      texto libre (se parte por palabras).
struct TicketDocumentLine {
    enum class Kind { Heading, Item, Separator, Text };
    Kind kind{Kind::Text};
    std::string text;
    std::string detail;

    bool operator==(const TicketDocumentLine& o) const { return kind == o.kind && text == o.text && detail == o.detail; }
};

struct TicketDto {
    std::string business_name{"Cafetería ITCH II"};
    std::string folio;
    std::string created_at;
    std::string cashier_name;
    std::vector<TicketLineItemDto> items;
    Money subtotal{Money::zero()};
    Money discount{Money::zero()};
    Money total{Money::zero()};
    PaymentMethod payment_method{PaymentMethod::Efectivo};
    Money cash_received{Money::zero()};
    Money change{Money::zero()};
    // B18. total = lo cobrado (products_total + card_surcharge). subtotal = products_total + discount.
    Money products_total{Money::zero()};
    Money card_surcharge{Money::zero()};
    Money refunded_total{Money::zero()};
    std::vector<TicketRefundDto> refunds;
    // T17: presentación opcional para reutilizar el ticket como comprobante (por ejemplo de un reembolso). Con los
    // valores por omisión el texto de una venta sale idéntico al de siempre.
    std::string document_title;                       // título centrado bajo el nombre del negocio
    std::string total_label{"TOTAL:"};                // etiqueta de la línea del total
    bool show_subtotal{true};
    bool show_cash_details{true};                     // «Recibido» y «Cambio» (solo efectivo)
    std::vector<std::string> extra_lines;             // líneas de texto antes del agradecimiento
    std::string thanks_text{"Gracias por su preferencia!"};   // vacío = sin agradecimiento
    // B19: documento sin partidas de venta. Si document_lines no está vacío, NO se imprime el cuerpo de venta (folio,
    // partidas, totales, pago, recibido y cambio): se dibujan el encabezado del negocio, document_title, «Fecha:», el
    // campo de quien lo imprime (cashier_label + cashier_name) y las líneas del documento.
    std::vector<TicketDocumentLine> document_lines;
    // B21: parte de `discount` autorizada a mano y su motivo (0 = sin descuento manual: el ticket sale igual que antes).
    Money manual_discount{Money::zero()};
    std::string manual_discount_reason;
    std::string cashier_label{"Cajero:  "};           // rótulo de cashier_name (9 columnas, como los demás rótulos)
    // B19: textos del diálogo de impresión. Vacíos = los de una venta («Venta Registrada…», «¡Venta confirmada! Folio: …»,
    // «Ticket <folio>»); cada documento los llena explícitamente (ya no se infieren de document_title).
    std::string dialog_title;
    std::string banner_text;
    std::string print_job_name;
    std::string dialog_question;   // «¿Deseas imprimir el ticket?»
    std::string dialog_hint;       // aclaración bajo la pregunta (vacío = la de una venta)
    std::string outcome_note;      // frase de los avisos de impresión que sustituye a las que hablan de la venta
    // B22: identificador fiscal guardado en la venta. Vacío = la venta no guardó emisor y el ticket sale como siempre
    // (sin identificador, sin líneas de impuesto ni «Sin desglose»).
    std::string issuer_tax_label;
    std::string issuer_tax_id;
    std::vector<TicketTaxLineDto> tax_lines;   // de la tasa mayor a la menor
    Money untaxed_total{Money::zero()};        // importe de los conceptos sin impuesto
    // B25: venta con precios sin impuesto. Las líneas de impuesto son el impuesto sumado por tasa (sin el del cargo por
    // tarjeta), salen siempre (aunque no haya emisor) y subtotal = suma de las líneas antes de descuentos y de impuesto.
    bool taxes_added{false};

    // Columnas que ocupa el texto en el ticket (B22b): los caracteres anchos (chino, japonés, coreano) valen 2 y las
    // marcas combinantes que no avanzan, 0.
    static size_t utf8_column_width(const std::string& str) { return display_columns(str); }

    static std::string pad_right_utf8(const std::string& str, size_t target_cols) {
        size_t w = utf8_column_width(str);
        if (w < target_cols) {
            return str + std::string(target_cols - w, ' ');
        }
        return str;
    }

    // Divide una palabra larga en fragmentos de hasta max_cols columnas.
    // El corte se realiza estrictamente en límites de puntos de código UTF-8 (code points),
    // preservando caracteres multibyte completos y evitando fragmentos inválidos.
    // Nota: la segmentación opera a nivel de puntos de código UTF-8, no de cúmulos de grafemas extendidos; una marca
    // que no avanza se queda con el carácter anterior.
    static void split_long_word_utf8(const std::string& word, size_t max_cols,
                                     std::vector<std::string>& out_lines, std::string& remainder) {
        remainder.clear();
        if (word.empty() || max_cols == 0) return;

        size_t i = 0;
        size_t cur_w = 0;
        std::string part;

        while (i < word.length()) {
            std::uint32_t cp = 0;
            const size_t char_len = next_code_point(word, i, cp);
            const size_t char_w = static_cast<size_t>(code_point_columns(cp));

            if (char_w > 0 && cur_w + char_w > max_cols && !part.empty()) {
                out_lines.push_back(part);
                part.clear();
                cur_w = 0;
            }
            part.append(word, i, char_len);
            i += char_len;
            cur_w += char_w;
        }
        if (cur_w >= max_cols) {
            out_lines.push_back(part);
            part.clear();
        }
        remainder = part;
    }

    static std::vector<std::string> wrap_text_words(const std::string& text, size_t max_cols) {
        std::vector<std::string> result_lines;
        if (text.empty() || max_cols == 0) return result_lines;
        
        std::istringstream line_stream(text);
        std::string raw_line;
        while (std::getline(line_stream, raw_line)) {
            if (raw_line.empty()) {
                result_lines.push_back("");
                continue;
            }
            std::istringstream iss(raw_line);
            std::string word;
            std::string current_line;

            while (iss >> word) {
                // B22b: ningún renglón empieza con un unificador (ZWNJ o ZWJ).
                word = without_leading_joiners(word);
                if (word.empty()) continue;
                if (current_line.empty()) {
                    if (utf8_column_width(word) <= max_cols) {
                        current_line = word;
                    } else {
                        split_long_word_utf8(word, max_cols, result_lines, current_line);
                    }
                } else {
                    size_t needed = utf8_column_width(current_line) + 1 + utf8_column_width(word);
                    if (needed <= max_cols) {
                        current_line += " " + word;
                    } else {
                        result_lines.push_back(current_line);
                        current_line.clear();
                        if (utf8_column_width(word) <= max_cols) {
                            current_line = word;
                        } else {
                            split_long_word_utf8(word, max_cols, result_lines, current_line);
                        }
                    }
                }
            }
            if (!current_line.empty()) {
                result_lines.push_back(current_line);
            }
        }
        return result_lines;
    }

    std::string to_formatted_text(size_t max_cols = 40) const {
        if (max_cols < 20) max_cols = 20;

        std::stringstream ss;
        std::string sep_double(max_cols, '=');
        std::string sep_single(max_cols, '-');

        ss << sep_double << "\n";
        {
            auto bname_lines = wrap_text_words(business_name, max_cols);
            if (bname_lines.empty()) bname_lines.push_back("");
            for (const auto& bline : bname_lines) {
                size_t bname_len = utf8_column_width(bline);
                size_t pad_total = (bname_len < max_cols) ? (max_cols - bname_len) : 0;
                size_t pad_left = pad_total / 2;
                size_t pad_right = pad_total - pad_left;
                ss << std::string(pad_left, ' ') << bline << std::string(pad_right, ' ') << "\n";
            }
        }
        if (!issuer_tax_id.empty()) {   // B22
            for (const auto& iline : wrap_text_words(keep_left_to_right(issuer_tax_label) + ": " + issuer_tax_id, max_cols)) {
                const size_t w = utf8_column_width(iline);
                const size_t pad_total = (w < max_cols) ? (max_cols - w) : 0;
                ss << std::string(pad_total / 2, ' ') << iline << std::string(pad_total - pad_total / 2, ' ') << "\n";
            }
        }
        ss << sep_double << "\n";
        if (!document_title.empty()) {
            auto title_lines = wrap_text_words(document_title, max_cols);
            for (const auto& tline : title_lines) {
                size_t tw = utf8_column_width(tline);
                size_t pad_total = (tw < max_cols) ? (max_cols - tw) : 0;
                size_t pad_left = pad_total / 2;
                ss << std::string(pad_left, ' ') << tline << std::string(pad_total - pad_left, ' ') << "\n";
            }
            ss << sep_double << "\n";
        }

        auto append_labeled_field = [&](const std::string& label, const std::string& value) {
            size_t label_w = utf8_column_width(label);
            if (max_cols > label_w + 3) {
                size_t val_avail_w = max_cols - label_w;
                auto val_lines = wrap_text_words(value, val_avail_w);
                if (val_lines.empty()) val_lines.push_back("");
                ss << label << val_lines[0] << "\n";
                for (size_t i = 1; i < val_lines.size(); ++i) {
                    ss << std::string(label_w, ' ') << val_lines[i] << "\n";
                }
            } else {
                ss << label << "\n";
                size_t val_w = (max_cols > 2) ? (max_cols - 2) : max_cols;
                auto val_lines = wrap_text_words(value, val_w);
                for (const auto& vl : val_lines) {
                    ss << "  " << vl << "\n";
                }
            }
        };

        if (!document_lines.empty()) {
            append_labeled_field("Fecha:   ", created_at);
            if (!cashier_name.empty()) {
                append_labeled_field(cashier_label, cashier_name);
            }
            ss << sep_single << "\n";
            for (const auto& dl : document_lines) {
                switch (dl.kind) {
                    case TicketDocumentLine::Kind::Separator:
                        ss << sep_single << "\n";
                        break;
                    case TicketDocumentLine::Kind::Heading:
                    case TicketDocumentLine::Kind::Text:
                        for (const auto& tl : wrap_text_words(dl.text, max_cols)) ss << tl << "\n";
                        break;
                    case TicketDocumentLine::Kind::Item: {
                        const std::string joined = dl.detail.empty() ? dl.text : keep_left_to_right(dl.text) + " - " + dl.detail;
                        if (utf8_column_width(joined) <= max_cols) {
                            ss << joined << "\n";
                        } else {
                            for (const auto& nl : wrap_text_words(dl.text, max_cols)) ss << nl << "\n";
                            if (!dl.detail.empty()) {
                                const size_t indent = max_cols > 4 ? 2 : 0;
                                for (const auto& dtl : wrap_text_words(dl.detail, max_cols - indent)) {
                                    ss << std::string(indent, ' ') << dtl << "\n";
                                }
                            }
                        }
                        break;
                    }
                }
            }
            ss << sep_double << "\n";
            for (const auto& extra : extra_lines) {
                for (const auto& el : wrap_text_words(extra, max_cols)) ss << el << "\n";
            }
            if (!thanks_text.empty()) {
                for (const auto& tyl : wrap_text_words(thanks_text, max_cols)) {
                    const size_t ty_w = utf8_column_width(tyl);
                    const size_t pad_total = (max_cols > ty_w) ? (max_cols - ty_w) : 0;
                    ss << std::string(pad_total / 2, ' ') << tyl << std::string(pad_total - pad_total / 2, ' ') << "\n";
                }
                ss << sep_double << "\n";
            }
            return ss.str();
        }

        append_labeled_field("Folio:   ", folio);
        append_labeled_field("Fecha:   ", created_at);
        if (!cashier_name.empty()) {
            append_labeled_field("Cajero:  ", cashier_name);
        }
        ss << sep_single << "\n";

        {
            std::string col_cant = "Cant. ";
            std::string col_imp = " Importe";
            std::string desc_label = (max_cols >= 25) ? "Descripcion" : "Desc.";
            size_t fixed_w = utf8_column_width(col_cant) + utf8_column_width(col_imp);
            if (max_cols >= fixed_w + utf8_column_width(desc_label)) {
                size_t desc_w = max_cols - fixed_w;
                ss << col_cant << pad_right_utf8(desc_label, desc_w) << col_imp << "\n";
            } else {
                std::string short_cant = "Cant ";
                std::string short_imp = " Imp";
                size_t sw = utf8_column_width(short_cant) + utf8_column_width(short_imp);
                size_t dw = (max_cols > sw) ? (max_cols - sw) : 0;
                ss << short_cant << pad_right_utf8("Desc", dw) << short_imp << "\n";
            }
        }
        ss << sep_single << "\n";

        for (const auto& item : items) {
            std::string qty_str = std::to_string(item.quantity) + "x ";
            std::string sub_str = item.subtotal.to_string();
            size_t qty_w = utf8_column_width(qty_str);
            size_t sub_w = utf8_column_width(sub_str);

            if (max_cols >= qty_w + sub_w + 7) {
                size_t name_avail_w = max_cols - qty_w - sub_w - 1;
                auto name_lines = wrap_text_words(item.product_name, name_avail_w);
                if (name_lines.empty()) {
                    name_lines.push_back("");
                }
                std::string padded_name = pad_right_utf8(keep_left_to_right(name_lines[0]), name_avail_w + 1);
                ss << qty_str << padded_name << sub_str << "\n";
                for (size_t i = 1; i < name_lines.size(); ++i) {
                    ss << std::string(qty_w, ' ') << name_lines[i] << "\n";
                }
            } else {
                auto name_lines = wrap_text_words(item.product_name, max_cols);
                if (name_lines.empty()) {
                    name_lines.push_back("");
                }
                for (const auto& nl : name_lines) {
                    ss << nl << "\n";
                }
                if (max_cols >= qty_w + sub_w) {
                    size_t pad_w = max_cols - qty_w - sub_w;
                    ss << qty_str << std::string(pad_w, ' ') << sub_str << "\n";
                } else {
                    ss << qty_str << "\n";
                    if (max_cols >= sub_w) {
                        size_t pad_w = max_cols - sub_w;
                        ss << std::string(pad_w, ' ') << sub_str << "\n";
                    } else {
                        auto sub_lines = wrap_text_words(sub_str, max_cols);
                        for (const auto& sl : sub_lines) {
                            ss << sl << "\n";
                        }
                    }
                }
            }

            if (item.discount.cents() > 0) {
                // «  Desc. <promoción>            -$5.00»: si no cabe, se recorta el nombre de la promoción, nunca el importe.
                const std::string amount = "-" + item.discount.to_string();
                const std::string prefix = "  Desc. ";
                const size_t amount_w = utf8_column_width(amount);
                const size_t prefix_w = utf8_column_width(prefix);
                if (max_cols > prefix_w + amount_w + 1) {
                    size_t name_room = max_cols - prefix_w - amount_w - 1;
                    std::string pname = item.promotion_name;
                    if (utf8_column_width(pname) > name_room) {
                        std::string cut;
                        size_t cols = 0, i = 0;
                        while (i < pname.size()) {
                            std::uint32_t cp = 0;
                            const size_t len = next_code_point(pname, i, cp);
                            const size_t w = static_cast<size_t>(code_point_columns(cp));
                            if (cols + w >= name_room) break;
                            cut.append(pname, i, len);
                            i += len;
                            cols += w;
                        }
                        pname = cut + (name_room >= 2 ? "." : "");
                    }
                    ss << prefix << pad_right_utf8(keep_left_to_right(pname), name_room + 1) << amount << "\n";
                } else {
                    ss << pad_right_utf8("", max_cols > amount_w ? max_cols - amount_w : 0) << amount << "\n";
                }
            }

            if (item.quantity > 1 && item.show_unit_detail) {
                std::string up_str = "  (" + std::to_string(item.quantity) + " x " + item.unit_price.to_string() + ")";
                auto up_lines = wrap_text_words(up_str, max_cols);
                for (const auto& upl : up_lines) {
                    ss << upl << "\n";
                }
            }

            if (!item.notes.empty()) {
                std::string note_pfx = "  Nota: ";
                size_t pfx_w = utf8_column_width(note_pfx);
                size_t note_avail_w = (max_cols > pfx_w + 2) ? (max_cols - pfx_w) : max_cols;
                auto note_lines = wrap_text_words(item.notes, note_avail_w);
                if (!note_lines.empty()) {
                    if (max_cols > pfx_w + 2) {
                        ss << note_pfx << note_lines[0] << "\n";
                        for (size_t i = 1; i < note_lines.size(); ++i) {
                            ss << std::string(pfx_w, ' ') << note_lines[i] << "\n";
                        }
                    } else {
                        ss << "Nota:\n";
                        size_t sub_w = (max_cols > 2) ? (max_cols - 2) : max_cols;
                        auto sub_lines = wrap_text_words(item.notes, sub_w);
                        for (const auto& nl : sub_lines) {
                            ss << "  " << nl << "\n";
                        }
                    }
                }
            }
        }
        ss << sep_single << "\n";

        auto format_kv_line = [&](const std::string& plain_label, const std::string& val_str) -> std::string {
            const std::string label = keep_left_to_right(plain_label);
            size_t label_w = utf8_column_width(label);
            size_t val_w = utf8_column_width(val_str);
            if (max_cols >= label_w + val_w) {
                size_t pad_w = max_cols - label_w - val_w;
                return label + std::string(pad_w, ' ') + val_str + "\n";
            } else {
                std::string res;
                auto lbl_lines = wrap_text_words(label, max_cols);
                for (const auto& ll : lbl_lines) res += ll + "\n";
                if (max_cols >= val_w) {
                    size_t pad_w = max_cols - val_w;
                    res += std::string(pad_w, ' ') + val_str + "\n";
                } else {
                    auto v_lines = wrap_text_words(val_str, max_cols);
                    for (const auto& vl : v_lines) res += vl + "\n";
                }
                return res;
            }
        };

        if (show_subtotal) ss << format_kv_line("Subtotal:", subtotal.to_string());
        // B21: «Descuento» son las promociones; el autorizado va aparte con su motivo, antes del total.
        const Money promo_discount = discount - manual_discount;
        if (promo_discount.cents() > 0) {
            ss << format_kv_line("Descuento:", promo_discount.to_string());
        }
        if (manual_discount.cents() > 0) {
            ss << format_kv_line("Descuento autorizado:", manual_discount.to_string());
            if (!manual_discount_reason.empty()) {
                const std::string prefix = "  Motivo: ";
                const size_t prefix_w = utf8_column_width(prefix);
                const auto lines = wrap_text_words(manual_discount_reason, max_cols - prefix_w);
                for (size_t i = 0; i < lines.size(); ++i) {
                    ss << (i == 0 ? prefix : std::string(prefix_w, ' ')) << lines[i] << "\n";
                }
            }
        }
        if (taxes_added) {   // B25: el impuesto se suma al subtotal: va antes del cargo por tarjeta
            for (const auto& tl : tax_lines) {
                ss << format_kv_line(keep_left_to_right(tl.name) + " " + format_tax_rate(tl.rate_bp) + ":", tl.tax.to_string());
            }
        }
        if (card_surcharge.cents() > 0) {
            ss << format_kv_line("Cargo por pago con tarjeta:", card_surcharge.to_string());
        }
        if (!taxes_added && !issuer_tax_id.empty()) {   // B22: impuestos incluidos, antes del total
            for (const auto& tl : tax_lines) {
                ss << format_kv_line(keep_left_to_right(tl.name) + " incluido " + format_tax_rate(tl.rate_bp) + ":", tl.tax.to_string());
            }
            if (untaxed_total.cents() > 0) ss << format_kv_line("Sin desglose:", untaxed_total.to_string());
        }
        ss << format_kv_line(total_label, total.to_string());
        for (const auto& rf : refunds) {
            ss << format_kv_line("Reembolso " + rf.refund_folio + ":", "-" + rf.amount.to_string());
        }
        ss << sep_single << "\n";
        ss << format_kv_line("Metodo de Pago:", to_string(payment_method));
        if (payment_method == PaymentMethod::Efectivo && show_cash_details) {
            ss << format_kv_line("Recibido:", cash_received.to_string());
            ss << format_kv_line("Cambio:", change.to_string());
        }
        ss << sep_double << "\n";

        for (const auto& extra : extra_lines) {
            for (const auto& el : wrap_text_words(extra, max_cols)) ss << el << "\n";
        }
        if (!extra_lines.empty()) ss << sep_single << "\n";

        std::string ty = thanks_text;
        auto ty_lines = wrap_text_words(ty, max_cols);
        for (const auto& tyl : ty_lines) {
            size_t ty_w = utf8_column_width(tyl);
            size_t pad_total = (max_cols > ty_w) ? (max_cols - ty_w) : 0;
            size_t pad_left = pad_total / 2;
            size_t pad_right = pad_total - pad_left;
            ss << std::string(pad_left, ' ') << tyl << std::string(pad_right, ' ') << "\n";
        }
        ss << sep_double << "\n";
        return ss.str();
    }
};

struct TicketSummaryDto {
    std::string folio;
    std::string created_at;
    Money total{Money::zero()};   // B18: lo cobrado (productos + cargo por tarjeta)
    std::string cashier_name;
    PaymentMethod payment_method{PaymentMethod::Efectivo};
    std::int64_t items_count{0};
    Money card_surcharge{Money::zero()};   // B18
    Money refunded_total{Money::zero()};   // B18
};

class ISaleService {
public:
    virtual ~ISaleService() = default;

    virtual Result<SaleConfirmationDto> confirm_sale(
        PaymentMethod payment_method,
        Money cash_received,
        const std::string& idempotency_key = ""
    ) = 0;

    virtual Result<SaleConfirmationDto> get_sale_by_folio(const std::string& folio) = 0;
    virtual Result<TicketDto> get_ticket(const std::string& folio) = 0;
    virtual Result<std::vector<TicketSummaryDto>> get_recent_tickets(int limit = 50) = 0;

    // B18: total con el cargo del método elegido, sobre el carrito actual. Requiere pos.sell. Con el cargo desactivado
    // (0 % y $0) o con un método distinto de Tarjeta, charged_total = products_total.
    virtual Result<CheckoutPreviewDto> preview_checkout(PaymentMethod payment_method) = 0;
};

} // namespace app::contracts

#endif // APP_CONTRACTS_SALE_SERVICE_HPP
