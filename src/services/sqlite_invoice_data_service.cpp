#include "app/services/sqlite_invoice_data_service.hpp"

#include <algorithm>
#include "app/domain/clock.hpp"
#include "app/services/export_writer.hpp"
#include "app/services/fiscal_text.hpp"
#include "app/services/local_date.hpp"
#include "app/services/sale_taxes.hpp"

namespace app::services {

using contracts::BreakdownStatus;
using contracts::ErrorCode;
using contracts::InvoiceConceptDto;
using contracts::InvoiceDataDto;
using contracts::InvoiceSaleDto;
using contracts::InvoiceTaxDto;
using contracts::InvoiceTotalsDto;
using contracts::IssuerOrigin;
using contracts::Money;

namespace {

template <typename Fn>
std::string each_row(storage::SqliteDatabase& db, const std::string& sql, const std::vector<std::string>& params, Fn fn) {
    auto prep = db.prepare(sql);
    if (!prep.is_success()) return prep.error_message();
    auto st = std::move(prep.value());
    for (std::size_t i = 0; i < params.size(); ++i) st.bind_text(static_cast<int>(i) + 1, params[i]);
    while (true) {
        auto step = st.step();
        if (!step.is_success()) return step.error_message();
        if (!step.value()) return "";
        fn(st);
    }
}

bool same_issuer(const contracts::FiscalDataDto& a, const contracts::FiscalDataDto& b) {
    return a.tax_id_label == b.tax_id_label && a.tax_id == b.tax_id && a.legal_name == b.legal_name && a.tax_regime == b.tax_regime &&
           a.address == b.address && a.postal_code == b.postal_code;
}

void add_totals(InvoiceTotalsDto& to, const InvoiceTotalsDto& from) {
    to.amount = to.amount + from.amount;
    to.base = to.base + from.base;
    to.tax = to.tax + from.tax;
    to.untaxed = to.untaxed + from.untaxed;
    to.refunded = to.refunded + from.refunded;
    to.net_after_refunds = to.amount - to.refunded;
}

void add_tax(std::vector<InvoiceTaxDto>& list, const InvoiceTaxDto& tax) {
    for (auto& t : list) {
        if (t.name == tax.name && t.rate_bp == tax.rate_bp) {
            t.base = t.base + tax.base;
            t.tax = t.tax + tax.tax;
            return;
        }
    }
    list.push_back(tax);
}

void sort_taxes(std::vector<InvoiceTaxDto>& list) {
    std::sort(list.begin(), list.end(), [](const InvoiceTaxDto& a, const InvoiceTaxDto& b) {
        return a.rate_bp != b.rate_bp ? a.rate_bp > b.rate_bp : a.name < b.name;
    });
}

const char* origin_text(IssuerOrigin o) {
    switch (o) {
        case IssuerOrigin::Sale: return "venta";
        case IssuerOrigin::CurrentConfig: return "configuracion_actual";
        case IssuerOrigin::Mixed: return "varios";
        case IssuerOrigin::None: break;
    }
    return "sin_datos";
}

const char* breakdown_text(BreakdownStatus s) {
    switch (s) {
        case BreakdownStatus::Complete: return "completo";
        case BreakdownStatus::Partial: return "parcial";
        case BreakdownStatus::None: break;
    }
    return "sin_desglose";
}

std::string method_label(const std::string& m) {
    if (m == "EFECTIVO") return "Efectivo";
    if (m == "TARJETA") return "Tarjeta";
    if (m == "TRANSFERENCIA") return "Transferencia";
    return m;
}

contracts::InvoiceReceiverDto read_receiver(storage::SqliteStatement& st) {
    contracts::InvoiceReceiverDto r;
    r.tax_id_label = st.get_text(0);
    r.tax_id = st.get_text(1);
    r.legal_name = st.get_text(2);
    r.postal_code = st.get_text(3);
    r.tax_regime = st.get_text(4);
    r.invoice_use = st.get_text(5);
    r.email = st.get_text(6);
    return r;
}

std::string trimmed(const std::string& s) {
    const std::size_t b = s.find_first_not_of(" \t");
    if (b == std::string::npos) return "";
    return s.substr(b, s.find_last_not_of(" \t") - b + 1);
}

// Motivo por el que no se pueden guardar esos datos del cliente (vacío = son válidos). Nunca repite un valor.
std::string check_receiver(const contracts::InvoiceReceiverDto& r) {
    if (r.tax_id_label.empty() || r.tax_id.empty() || r.legal_name.empty()) {
        return "Escriba el nombre del identificador, el identificador y el nombre o razón social del cliente. "
               "Sin identificador, la venta se factura como público en general (sin datos del cliente).";
    }
    for (const std::string& e : {check_fiscal_text(r.tax_id_label, "El nombre del identificador", 2, 20),
                                 check_fiscal_text(r.tax_id, "El identificador", 3, 30, " -./&"),
                                 check_fiscal_text(r.legal_name, "El nombre o razón social", 1, 150),
                                 check_fiscal_text(r.postal_code, "El código postal", 0, 12, " -"),
                                 check_fiscal_text(r.tax_regime, "El régimen", 0, 100),
                                 check_fiscal_text(r.invoice_use, "El uso de la factura", 0, 100), check_email(r.email)}) {
        if (!e.empty()) return e;
    }
    return "";
}

BreakdownStatus status_of(std::size_t taxed, std::size_t total) {
    if (taxed == 0) return BreakdownStatus::None;
    return taxed == total ? BreakdownStatus::Complete : BreakdownStatus::Partial;
}

BreakdownStatus overall_status(const InvoiceDataDto& d) {
    std::size_t taxed = 0, total = 0;
    for (const auto& s : d.sales) {
        for (const auto& c : s.concepts) {
            ++total;
            if (c.has_tax) ++taxed;
        }
    }
    return status_of(taxed, total);
}

// ------------------------------------------------------------------------------------------------------------ JSON

using exporting::json_string;

std::string num(const Money& m) { return std::to_string(m.cents()); }

std::string json_issuer(IssuerOrigin origin, const contracts::FiscalDataDto& d) {
    return "{\"origen\": " + json_string(origin_text(origin)) + ", \"identificador_nombre\": " + json_string(d.tax_id_label) +
           ", \"identificador\": " + json_string(d.tax_id) + ", \"razon_social\": " + json_string(d.legal_name) +
           ", \"regimen\": " + json_string(d.tax_regime) + ", \"direccion\": " + json_string(d.address) +
           ", \"codigo_postal\": " + json_string(d.postal_code) + "}";
}

std::string json_receiver(const contracts::InvoiceReceiverDto& r) {
    return "{\"identificador_nombre\": " + json_string(r.tax_id_label) + ", \"identificador\": " + json_string(r.tax_id) +
           ", \"razon_social\": " + json_string(r.legal_name) + ", \"regimen\": " + json_string(r.tax_regime) +
           ", \"codigo_postal\": " + json_string(r.postal_code) + ", \"uso\": " + json_string(r.invoice_use) +
           ", \"correo\": " + json_string(r.email) + "}";
}

std::string json_totals_fields(const InvoiceTotalsDto& t) {
    return "\"importe_centavos\": " + num(t.amount) + ", \"base_centavos\": " + num(t.base) + ", \"impuesto_centavos\": " + num(t.tax) +
           ", \"sin_desglose_centavos\": " + num(t.untaxed) + ", \"reembolsado_centavos\": " + num(t.refunded) +
           ", \"neto_despues_reembolsos_centavos\": " + num(t.net_after_refunds);
}

std::string json_tax(const InvoiceTaxDto& t) {
    return "{\"nombre\": " + json_string(t.name) + ", \"tasa_pb\": " + std::to_string(t.rate_bp) + ", \"base_centavos\": " + num(t.base) +
           ", \"importe_centavos\": " + num(t.tax) + "}";
}

std::string json_concept(const InvoiceConceptDto& c) {
    return std::string("{\"tipo\": ") + json_string(c.is_card_surcharge ? "cargo_tarjeta" : "producto") +
           ", \"descripcion\": " + json_string(c.description) + ", \"clave_producto\": " + json_string(c.product_key) +
           ", \"clave_unidad\": " + json_string(c.unit_key) + ", \"cantidad\": " + std::to_string(c.quantity) +
           ", \"precio_unitario_centavos\": " + num(c.unit_price) + ", \"bruto_centavos\": " + num(c.gross) +
           ", \"descuento_centavos\": " + num(c.discount) + ", \"importe_centavos\": " + num(c.amount) +
           ", \"impuesto\": " + (c.has_tax ? json_tax(c.tax) : std::string("null")) +
           ", \"reembolsado\": {\"cantidad\": " + std::to_string(c.refunded_quantity) + ", \"importe_centavos\": " + num(c.refunded_amount) +
           ", \"base_centavos\": " + num(c.refunded_base) + ", \"impuesto_centavos\": " + num(c.refunded_tax) + "}}";
}

std::string to_json(const InvoiceDataDto& d) {
    std::string out = "{\n";
    out += "  \"esquema\": \"cafeteria.datos_factura\",\n  \"version\": 1,\n";
    out += "  \"generado\": " + json_string(d.generated_at) + ",\n";
    out += "  \"alcance\": {\"tipo\": " + json_string(d.is_range ? "rango" : "venta") + ", \"folio\": " + json_string(d.folio) +
           ", \"desde\": " + json_string(d.from_date) + ", \"hasta\": " + json_string(d.to_date) + "},\n";
    out += "  \"emisor\": " + json_issuer(d.issuer_origin, d.issuer) + ",\n";
    out += "  \"ventas\": [";
    for (std::size_t i = 0; i < d.sales.size(); ++i) {
        const auto& s = d.sales[i];
        out += i == 0 ? "\n" : ",\n";
        out += "    {\"folio\": " + json_string(s.folio) + ", \"fecha\": " + json_string(s.created_at) +
               ", \"forma_pago\": " + json_string(s.payment_method) + ", \"desglose\": " + json_string(breakdown_text(s.breakdown)) +
               (s.taxes_added ? ", \"modo_precios\": \"sin_impuesto\"" : "") + ",\n";
        out += "     \"emisor\": " + json_issuer(s.issuer_origin, s.issuer) + ",\n";
        if (s.has_receiver) out += "     \"receptor\": " + json_receiver(s.receiver) + ",\n";   // B24: solo si existe
        out += "     \"conceptos\": [";
        for (std::size_t k = 0; k < s.concepts.size(); ++k) {
            out += k == 0 ? "\n" : ",\n";
            out += "       " + json_concept(s.concepts[k]);
        }
        out += s.concepts.empty() ? "],\n" : "\n     ],\n";
        out += "     \"totales\": {" + json_totals_fields(s.totals) + "}}";
    }
    out += d.sales.empty() ? "],\n" : "\n  ],\n";
    out += "  \"totales\": {" + json_totals_fields(d.totals) + ",\n    \"impuestos\": [";
    for (std::size_t i = 0; i < d.taxes.size(); ++i) {
        if (i > 0) out += ", ";
        out += json_tax(d.taxes[i]);
    }
    out += "]}\n}\n";
    return out;
}

// ------------------------------------------------------------------------------------------------------------ CSV

std::string rate_cell(std::int64_t rate_bp) {
    std::string rate = contracts::format_tax_rate(rate_bp);
    rate.resize(rate.size() - 2);   // la columna ya dice «(%)»
    return rate;
}

std::string to_csv(const InvoiceDataDto& d) {
    using exporting::csv_text;
    using exporting::cents_text;
    std::vector<std::string> header = {
        "Tipo de fila", "Folio", "Fecha", "Forma de pago", "Nombre del identificador", "Identificador", "Razón social", "Régimen",
        "Dirección", "Código postal", "Origen del emisor", "Tipo de concepto", "Descripción", "Clave de producto", "Clave de unidad",
        "Cantidad", "Precio unitario", "Importe bruto", "Descuento", "Importe", "Impuesto", "Tasa (%)", "Base", "Importe del impuesto",
        "Desglose", "Piezas reembolsadas", "Importe reembolsado", "Base reembolsada", "Impuesto reembolsado", "Neto después de reembolsos"};
    // B25: la columna «Modo de precios» solo existe si alguna venta del archivo se hizo con precios sin impuesto.
    const bool with_modes = std::any_of(d.sales.begin(), d.sales.end(), [](const InvoiceSaleDto& s) { return s.taxes_added; });
    if (with_modes) header.push_back("Modo de precios");
    // B24: las columnas del receptor solo existen si alguna venta del archivo lo tiene (sin él, el CSV es el de B22).
    const bool with_receivers = std::any_of(d.sales.begin(), d.sales.end(), [](const InvoiceSaleDto& s) { return s.has_receiver; });
    if (with_receivers) {
        for (const char* name : {"Receptor: nombre del identificador", "Receptor: identificador", "Receptor: razón social",
                                 "Receptor: régimen", "Receptor: código postal", "Receptor: uso", "Receptor: correo"}) {
            header.push_back(name);
        }
    }
    std::vector<std::vector<std::string>> rows;
    auto push = [&](std::vector<std::string> row, const InvoiceSaleDto* sale) {
        if (with_modes) row.push_back(sale && sale->taxes_added ? "sin_impuesto" : "");
        if (with_receivers) {
            const bool has = sale && sale->has_receiver;
            const contracts::InvoiceReceiverDto r = has ? sale->receiver : contracts::InvoiceReceiverDto{};
            for (const std::string* v : {&r.tax_id_label, &r.tax_id, &r.legal_name, &r.tax_regime, &r.postal_code, &r.invoice_use, &r.email}) {
                row.push_back(csv_text(*v));
            }
        }
        rows.push_back(std::move(row));
    };
    auto head = [&](const char* type, const std::string& folio, const std::string& date, const std::string& method,
                    IssuerOrigin origin, const contracts::FiscalDataDto& f) {
        return std::vector<std::string>{type, csv_text(folio), csv_text(date), csv_text(method), csv_text(f.tax_id_label), csv_text(f.tax_id),
                                        csv_text(f.legal_name), csv_text(f.tax_regime), csv_text(f.address), csv_text(f.postal_code),
                                        origin_text(origin)};
    };
    auto total_cells = [&](std::vector<std::string> row, const InvoiceTotalsDto& t, BreakdownStatus status, std::int64_t refunded_base,
                           std::int64_t refunded_tax, const InvoiceSaleDto* sale) {
        for (int i = 0; i < 8; ++i) row.push_back("");   // de «Tipo de concepto» a «Descuento»
        row.push_back(cents_text(t.amount.cents()));
        row.push_back("");
        row.push_back("");
        row.push_back(cents_text(t.base.cents()));
        row.push_back(cents_text(t.tax.cents()));
        row.push_back(breakdown_text(status));
        row.push_back("");
        row.push_back(cents_text(t.refunded.cents()));
        row.push_back(cents_text(refunded_base));
        row.push_back(cents_text(refunded_tax));
        row.push_back(cents_text(t.net_after_refunds.cents()));
        push(std::move(row), sale);
    };
    std::int64_t all_refunded_base = 0, all_refunded_tax = 0;
    for (const auto& s : d.sales) {
        std::int64_t refunded_base = 0, refunded_tax = 0;
        for (const auto& c : s.concepts) {
            auto row = head("concepto", s.folio, s.created_at, method_label(s.payment_method), s.issuer_origin, s.issuer);
            const std::vector<std::string> cells = {
                c.is_card_surcharge ? "cargo_tarjeta" : "producto", csv_text(c.description), csv_text(c.product_key), csv_text(c.unit_key),
                std::to_string(c.quantity), cents_text(c.unit_price.cents()), cents_text(c.gross.cents()), cents_text(c.discount.cents()),
                cents_text(c.amount.cents()), c.has_tax ? csv_text(c.tax.name) : std::string(),
                c.has_tax ? rate_cell(c.tax.rate_bp) : std::string(), c.has_tax ? cents_text(c.tax.base.cents()) : std::string(),
                c.has_tax ? cents_text(c.tax.tax.cents()) : std::string(), c.has_tax ? "completo" : "sin_desglose",
                std::to_string(c.refunded_quantity), cents_text(c.refunded_amount.cents()), cents_text(c.refunded_base.cents()),
                cents_text(c.refunded_tax.cents()), cents_text(c.amount.cents() - c.refunded_amount.cents())};
            row.insert(row.end(), cells.begin(), cells.end());
            push(std::move(row), &s);
            refunded_base += c.refunded_base.cents();
            refunded_tax += c.refunded_tax.cents();
        }
        total_cells(head("total_venta", s.folio, s.created_at, method_label(s.payment_method), s.issuer_origin, s.issuer), s.totals,
                    s.breakdown, refunded_base, refunded_tax, &s);
        all_refunded_base += refunded_base;
        all_refunded_tax += refunded_tax;
    }
    total_cells(head("total_general", d.folio, "", "", d.issuer_origin, d.issuer), d.totals, overall_status(d), all_refunded_base,
                all_refunded_tax, nullptr);
    return exporting::csv_document(header, rows);
}

} // namespace

SqliteInvoiceDataService::SqliteInvoiceDataService(storage::SqliteDatabase& db, std::shared_ptr<contracts::IAccountService> account_service)
    : db_(db), account_service_(std::move(account_service)) {}

std::string SqliteInvoiceDataService::load_sales(const std::string& where, const std::vector<std::string>& params,
                                                 std::vector<InvoiceSaleDto>& out) {
    out.clear();
    struct SaleExtra {
        std::string id, surcharge_name, surcharge_product_key, surcharge_unit_key;
        std::int64_t surcharge{0}, rate{0}, base{0}, tax{0};
        bool surcharge_taxed{false};
    };
    std::vector<SaleExtra> extras;
    const contracts::FiscalDataDto current = read_fiscal_data(db_);
    std::string err = each_row(db_,
        "SELECT s.id, s.folio, s.created_at, COALESCE(p.payment_method, 'EFECTIVO'), s.issuer_tax_id_label, s.issuer_tax_id, "
        "s.issuer_legal_name, s.issuer_tax_regime, s.issuer_address, s.issuer_postal_code, s.card_surcharge_cents, s.surcharge_tax_name, "
        "s.surcharge_tax_rate_bp, s.surcharge_tax_base_cents, s.surcharge_tax_cents, s.surcharge_product_key, s.surcharge_unit_key, "
        "s.price_tax_mode "
        "FROM sales s LEFT JOIN payment_records p ON p.sale_id = s.id WHERE " + where + " ORDER BY s.created_at, s.rowid;",
        params, [&](storage::SqliteStatement& st) {
            InvoiceSaleDto sale;
            SaleExtra x;
            x.id = st.get_text(0);
            sale.folio = st.get_text(1);
            sale.created_at = st.get_text(2);
            sale.payment_method = st.get_text(3);
            sale.issuer.tax_id_label = st.get_text(4);
            sale.issuer.tax_id = st.get_text(5);
            sale.issuer.legal_name = st.get_text(6);
            sale.issuer.tax_regime = st.get_text(7);
            sale.issuer.address = st.get_text(8);
            sale.issuer.postal_code = st.get_text(9);
            if (!sale.issuer.tax_id.empty()) {
                sale.issuer_origin = IssuerOrigin::Sale;
            } else if (!current.empty()) {
                sale.issuer = current;
                sale.issuer.updated_at.clear();
                sale.issuer_origin = IssuerOrigin::CurrentConfig;
            } else {
                sale.issuer = contracts::FiscalDataDto{};
                sale.issuer_origin = IssuerOrigin::None;
            }
            x.surcharge = st.get_int64(10);
            x.surcharge_name = st.get_text(11);
            x.surcharge_taxed = !st.is_null(12);
            if (x.surcharge_taxed) { x.rate = st.get_int64(12); x.base = st.get_int64(13); x.tax = st.get_int64(14); }
            x.surcharge_product_key = st.get_text(15);
            x.surcharge_unit_key = st.get_text(16);
            sale.taxes_added = st.get_text(17) == "ADDED";
            out.push_back(std::move(sale));
            extras.push_back(std::move(x));
        });
    if (!err.empty()) return err;

    for (std::size_t i = 0; i < out.size(); ++i) {
        auto& sale = out[i];
        const auto& x = extras[i];
        err = each_row(db_,
            "SELECT si.product_name, si.quantity, si.unit_price_cents, si.subtotal_cents, si.discount_cents, si.tax_name, si.tax_rate_bp, "
            "si.tax_base_cents, si.tax_cents, si.tax_product_key, si.tax_unit_key, "
            "COALESCE((SELECT SUM(r.quantity) FROM refund_items r WHERE r.sale_item_id = si.id), 0), "
            "COALESCE((SELECT SUM(r.amount_cents) FROM refund_items r WHERE r.sale_item_id = si.id), 0), "
            "COALESCE((SELECT SUM(r.tax_base_cents) FROM refund_items r WHERE r.sale_item_id = si.id), 0), "
            "COALESCE((SELECT SUM(r.tax_cents) FROM refund_items r WHERE r.sale_item_id = si.id), 0), si.tax_added_cents "
            "FROM sale_items si WHERE si.sale_id = ? ORDER BY si.rowid;",
            {x.id}, [&](storage::SqliteStatement& st) {
                InvoiceConceptDto c;
                c.description = st.get_text(0);
                c.quantity = st.get_int64(1);
                c.unit_price = Money::from_cents(st.get_int64(2));
                c.gross = Money::from_cents(st.get_int64(3));
                c.discount = Money::from_cents(st.get_int64(4));
                c.amount = c.gross - c.discount + Money::from_cents(st.get_int64(15));   // B25: más el impuesto agregado
                c.has_tax = !st.is_null(6);
                if (c.has_tax) {
                    c.tax = InvoiceTaxDto{st.get_text(5), st.get_int64(6), Money::from_cents(st.get_int64(7)), Money::from_cents(st.get_int64(8))};
                }
                c.product_key = st.get_text(9);
                c.unit_key = st.get_text(10);
                c.refunded_quantity = st.get_int64(11);
                c.refunded_amount = Money::from_cents(st.get_int64(12));
                c.refunded_base = Money::from_cents(st.get_int64(13));
                c.refunded_tax = Money::from_cents(st.get_int64(14));
                sale.concepts.push_back(std::move(c));
            });
        if (!err.empty()) return err;
        err = each_row(db_,
            "SELECT tax_id_label, tax_id, legal_name, postal_code, tax_regime, invoice_use, email FROM sale_invoice_receivers "
            "WHERE sale_id = ?;",
            {x.id}, [&](storage::SqliteStatement& st) {
                sale.has_receiver = true;
                sale.receiver = read_receiver(st);
            });
        if (!err.empty()) return err;
        if (x.surcharge > 0) {   // el cargo por tarjeta no se devuelve
            InvoiceConceptDto c;
            c.is_card_surcharge = true;
            c.description = "Cargo por pago con tarjeta";
            c.unit_price = c.gross = c.amount = Money::from_cents(x.surcharge);
            c.has_tax = x.surcharge_taxed;
            if (c.has_tax) c.tax = InvoiceTaxDto{x.surcharge_name, x.rate, Money::from_cents(x.base), Money::from_cents(x.tax)};
            c.product_key = x.surcharge_product_key;
            c.unit_key = x.surcharge_unit_key;
            sale.concepts.push_back(std::move(c));
        }
        std::size_t taxed = 0;
        for (const auto& c : sale.concepts) {
            sale.totals.amount = sale.totals.amount + c.amount;
            sale.totals.refunded = sale.totals.refunded + c.refunded_amount;
            if (c.has_tax) {
                ++taxed;
                sale.totals.base = sale.totals.base + c.tax.base;
                sale.totals.tax = sale.totals.tax + c.tax.tax;
            } else {
                sale.totals.untaxed = sale.totals.untaxed + c.amount;
            }
        }
        sale.totals.net_after_refunds = sale.totals.amount - sale.totals.refunded;
        sale.breakdown = status_of(taxed, sale.concepts.size());
    }
    return "";
}

namespace {

InvoiceDataDto assemble(std::vector<InvoiceSaleDto> sales) {
    InvoiceDataDto out;
    out.generated_at = domain::now().local;
    out.sales = std::move(sales);
    for (const auto& s : out.sales) {
        add_totals(out.totals, s.totals);
        for (const auto& c : s.concepts) {
            if (c.has_tax) add_tax(out.taxes, c.tax);
        }
    }
    sort_taxes(out.taxes);
    return out;
}

} // namespace

contracts::Result<InvoiceDataDto> SqliteInvoiceDataService::get_sale_invoice_data(const std::string& folio) {
    using R = contracts::Result<InvoiceDataDto>;
    if (!account_service_ || !account_service_->is_authenticated()) return R::fail(ErrorCode::Forbidden, "Se requiere inicio de sesión");
    if (!account_service_->has_permission("pos.reprint") && !account_service_->has_permission("reports.view")) {
        return R::fail(ErrorCode::Forbidden, "No tienes permiso para obtener los datos para facturar de una venta.");
    }
    std::vector<InvoiceSaleDto> sales;
    const std::string err = load_sales("s.folio = ?", {folio}, sales);
    if (!err.empty()) return R::fail(ErrorCode::StorageFailure, err);
    if (sales.empty()) return R::fail(ErrorCode::NotFound, "No se encontró la venta con folio " + folio + ".");
    InvoiceDataDto out = assemble(std::move(sales));
    out.folio = out.sales.front().folio;
    out.issuer_origin = out.sales.front().issuer_origin;
    out.issuer = out.sales.front().issuer;
    return R::ok(std::move(out));
}

contracts::Result<InvoiceDataDto> SqliteInvoiceDataService::get_range_invoice_data(const std::string& from_date, const std::string& to_date) {
    using R = contracts::Result<InvoiceDataDto>;
    if (!account_service_ || !account_service_->is_authenticated()) return R::fail(ErrorCode::Forbidden, "Se requiere inicio de sesión");
    if (!account_service_->has_permission("reports.view")) {
        return R::fail(ErrorCode::Forbidden, "No tienes permiso para obtener los datos para facturar de un rango de fechas.");
    }
    std::string start, end;
    const std::string bad_range = local_date::range_bounds(from_date, to_date, start, end);
    if (!bad_range.empty()) return R::fail(ErrorCode::InvalidInput, bad_range);
    std::vector<InvoiceSaleDto> sales;
    const std::string err = load_sales("s.created_at >= ? AND s.created_at < ?", {start, end}, sales);
    if (!err.empty()) return R::fail(ErrorCode::StorageFailure, err);
    InvoiceDataDto out = assemble(std::move(sales));
    out.is_range = true;
    out.from_date = from_date;
    out.to_date = to_date;
    if (out.sales.empty()) {
        const auto current = read_fiscal_data(db_);
        out.issuer_origin = current.empty() ? IssuerOrigin::None : IssuerOrigin::CurrentConfig;
        out.issuer = current;
        out.issuer.updated_at.clear();
    } else {
        out.issuer_origin = out.sales.front().issuer_origin;
        out.issuer = out.sales.front().issuer;
        for (const auto& s : out.sales) {
            if (s.issuer_origin != out.issuer_origin || !same_issuer(s.issuer, out.issuer)) {
                out.issuer_origin = IssuerOrigin::Mixed;
                out.issuer = contracts::FiscalDataDto{};
                break;
            }
        }
    }
    return R::ok(std::move(out));
}

contracts::Result<contracts::InvoiceExportResultDto> SqliteInvoiceDataService::write(const InvoiceDataDto& data, contracts::InvoiceFormat format,
                                                                                    const std::string& file_path, bool overwrite) {
    using R = contracts::Result<contracts::InvoiceExportResultDto>;
    const bool csv = format == contracts::InvoiceFormat::Csv;
    contracts::InvoiceExportResultDto out;
    const auto written = exporting::write_export_file(file_path, csv ? to_csv(data) : to_json(data), overwrite, out.file_name);
    if (!written.is_success()) return R::fail(written.error_code(), written.error_message());
    out.sales_written = static_cast<std::int64_t>(data.sales.size());
    for (const auto& s : data.sales) out.concepts_written += static_cast<std::int64_t>(s.concepts.size());
    const std::string scope = data.is_range ? "del " + data.from_date + " al " + data.to_date : "de la venta " + data.folio;
    auto audit = account_service_->record_audit_event(
        "INVOICE_DATA_EXPORTED",
        "Datos para facturar " + scope + " exportados a " + (csv ? "CSV" : "JSON") + " (" + out.file_name + ")");
    (void)audit;   // el archivo ya está guardado; una falla de la bitácora no lo borra
    return R::ok(std::move(out));
}

contracts::Result<contracts::InvoiceExportResultDto> SqliteInvoiceDataService::export_sale_invoice_data(
    const std::string& folio, contracts::InvoiceFormat format, const std::string& file_path, bool overwrite) {
    using R = contracts::Result<contracts::InvoiceExportResultDto>;
    auto data = get_sale_invoice_data(folio);
    if (!data.is_success()) return R::fail(data.error_code(), data.error_message());
    return write(data.value(), format, file_path, overwrite);
}

contracts::Result<contracts::InvoiceExportResultDto> SqliteInvoiceDataService::export_range_invoice_data(
    const std::string& from_date, const std::string& to_date, contracts::InvoiceFormat format, const std::string& file_path, bool overwrite) {
    using R = contracts::Result<contracts::InvoiceExportResultDto>;
    auto data = get_range_invoice_data(from_date, to_date);
    if (!data.is_success()) return R::fail(data.error_code(), data.error_message());
    return write(data.value(), format, file_path, overwrite);
}

contracts::Result<contracts::TicketDto> SqliteInvoiceDataService::get_sale_invoice_document(const std::string& folio) {
    using R = contracts::Result<contracts::TicketDto>;
    using Line = contracts::TicketDocumentLine;
    auto data = get_sale_invoice_data(folio);
    if (!data.is_success()) return R::fail(data.error_code(), data.error_message());
    const InvoiceSaleDto& sale = data.value().sales.front();

    contracts::TicketDto doc;
    doc.folio = sale.folio;
    doc.created_at = sale.created_at;
    doc.issuer_tax_label = sale.issuer.tax_id_label;
    doc.issuer_tax_id = sale.issuer.tax_id;
    doc.document_title = "DATOS PARA FACTURAR";
    doc.dialog_title = "Datos para facturar — Cafetería ITCH II";
    doc.banner_text = "Datos para facturar de la venta " + sale.folio;
    doc.print_job_name = "Datos para facturar " + sale.folio;
    doc.dialog_question = "¿Deseas imprimir este comprobante?";
    doc.dialog_hint = "Es una copia de los datos de la venta; imprimirla no cambia nada.";
    doc.outcome_note = "La venta no cambió.";
    doc.thanks_text.clear();

    auto text = [&doc](const std::string& t) { doc.document_lines.push_back(Line{Line::Kind::Text, t, ""}); };
    auto item = [&doc](const std::string& t, const std::string& d) { doc.document_lines.push_back(Line{Line::Kind::Item, t, d}); };
    auto separator = [&doc]() { doc.document_lines.push_back(Line{Line::Kind::Separator, "", ""}); };

    text("Folio: " + sale.folio);
    text("Forma de pago: " + method_label(sale.payment_method));
    if (sale.issuer_origin == IssuerOrigin::None) {
        text("Emisor: sin datos fiscales");
    } else {
        if (sale.issuer_origin == IssuerOrigin::CurrentConfig) {
            text("Emisor: datos actuales de Configuración (la venta no guardó emisor)");
        }
        text("Razón social: " + sale.issuer.legal_name);
        if (!sale.issuer.tax_regime.empty()) text("Régimen: " + sale.issuer.tax_regime);
        if (!sale.issuer.address.empty()) text("Dirección: " + sale.issuer.address);
        if (!sale.issuer.postal_code.empty()) text("Código postal: " + sale.issuer.postal_code);
    }
    if (sale.has_receiver) {   // B24
        const auto& r = sale.receiver;
        separator();
        text("Cliente:");
        text(contracts::keep_left_to_right(r.tax_id_label) + ": " + r.tax_id);
        text("Nombre o razón social: " + r.legal_name);
        if (!r.tax_regime.empty()) text("Régimen: " + r.tax_regime);
        if (!r.postal_code.empty()) text("Código postal: " + r.postal_code);
        if (!r.invoice_use.empty()) text("Uso: " + r.invoice_use);
        if (!r.email.empty()) text("Correo: " + r.email);
    }
    separator();
    for (const auto& c : sale.concepts) {
        item(std::to_string(c.quantity) + " x " + c.description, c.amount.to_string());
        if (!c.product_key.empty()) text("  Clave de producto: " + c.product_key);
        if (!c.unit_key.empty()) text("  Clave de unidad: " + c.unit_key);
        if (c.has_tax) {
            item("  Base " + c.tax.base.to_string(), contracts::tax_label(c.tax.name, c.tax.rate_bp) + ": " + c.tax.tax.to_string());
        } else {
            text("  Sin desglose");
        }
        if (c.refunded_amount.cents() > 0) {
            item("  Reembolsado (" + std::to_string(c.refunded_quantity) + ")", c.refunded_amount.to_string());
        }
    }
    separator();
    item("Base", sale.totals.base.to_string());
    for (const auto& t : data.value().taxes) item(contracts::tax_label(t.name, t.rate_bp), t.tax.to_string());
    if (sale.totals.untaxed.cents() > 0) item("Sin desglose", sale.totals.untaxed.to_string());
    item("Total", sale.totals.amount.to_string());
    if (sale.totals.refunded.cents() > 0) {
        item("Reembolsado", sale.totals.refunded.to_string());
        item("Neto después de reembolsos", sale.totals.net_after_refunds.to_string());
    }
    doc.extra_lines.push_back("Este comprobante no es una factura.");
    return R::ok(std::move(doc));
}

contracts::Result<contracts::InvoiceReceiverDto> SqliteInvoiceDataService::get_sale_receiver(const std::string& folio) {
    using R = contracts::Result<contracts::InvoiceReceiverDto>;
    if (!account_service_ || !account_service_->is_authenticated()) return R::fail(ErrorCode::Forbidden, "Se requiere inicio de sesión");
    if (!account_service_->has_permission("pos.reprint") && !account_service_->has_permission("reports.view")) {
        return R::fail(ErrorCode::Forbidden, "No tienes permiso para ver los datos del cliente de una venta.");
    }
    contracts::InvoiceReceiverDto out;
    bool sale_found = false;
    const std::string err = each_row(db_,
        "SELECT r.tax_id_label, r.tax_id, r.legal_name, r.postal_code, r.tax_regime, r.invoice_use, r.email, r.sale_id "
        "FROM sales s LEFT JOIN sale_invoice_receivers r ON r.sale_id = s.id WHERE s.folio = ?;",
        {folio}, [&](storage::SqliteStatement& st) {
            sale_found = true;
            if (!st.is_null(7)) out = read_receiver(st);
        });
    if (!err.empty()) return R::fail(ErrorCode::StorageFailure, err);
    if (!sale_found) return R::fail(ErrorCode::NotFound, "No se encontró la venta con folio " + folio + ".");
    out.can_delete = account_service_->has_permission("reports.view");
    return R::ok(std::move(out));
}

contracts::OperationResult SqliteInvoiceDataService::set_sale_receiver(const std::string& folio,
                                                                      const contracts::InvoiceReceiverDto& input) {
    using contracts::OperationResult;
    if (!account_service_ || !account_service_->is_authenticated()) return OperationResult::fail(ErrorCode::Forbidden, "Se requiere inicio de sesión");
    if (!account_service_->has_permission("pos.reprint") && !account_service_->has_permission("reports.view")) {
        return OperationResult::fail(ErrorCode::Forbidden, "No tienes permiso para capturar los datos del cliente de una venta.");
    }
    contracts::InvoiceReceiverDto r;
    r.tax_id_label = trimmed(input.tax_id_label);
    r.tax_id = trimmed(input.tax_id);
    r.legal_name = trimmed(input.legal_name);
    r.postal_code = trimmed(input.postal_code);
    r.tax_regime = trimmed(input.tax_regime);
    r.invoice_use = trimmed(input.invoice_use);
    r.email = trimmed(input.email);
    const std::string bad = check_receiver(r);
    if (!bad.empty()) return OperationResult::fail(ErrorCode::InvalidInput, bad);
    return write_receiver(folio, &r);
}

contracts::OperationResult SqliteInvoiceDataService::delete_sale_receiver(const std::string& folio) {
    using contracts::OperationResult;
    if (!account_service_ || !account_service_->is_authenticated()) return OperationResult::fail(ErrorCode::Forbidden, "Se requiere inicio de sesión");
    if (!account_service_->has_permission("reports.view")) {
        return OperationResult::fail(ErrorCode::Forbidden, "No tienes permiso para borrar los datos del cliente.");
    }
    return write_receiver(folio, nullptr);
}

contracts::OperationResult SqliteInvoiceDataService::write_receiver(const std::string& folio,
                                                                   const contracts::InvoiceReceiverDto* receiver) {
    using contracts::OperationResult;
    auto user = account_service_->current_user();
    if (!user.is_success()) return OperationResult::fail(ErrorCode::Forbidden, "No hay usuario activo");

    // Datos personales: lo que se reemplaza o borra se sobrescribe con ceros en la base activa.
    std::string secure_before = "0";
    each_row(db_, "PRAGMA secure_delete;", {}, [&](storage::SqliteStatement& st) { secure_before = std::to_string(st.get_int64(0)); });
    auto secure = db_.execute("PRAGMA secure_delete = ON;");
    if (!secure.is_success()) return OperationResult::fail(secure.error_code(), secure.error_message());

    bool removed_old_value = false;
    auto work = [&]() -> OperationResult {
        std::string sale_id;
        bool exists = false;
        contracts::InvoiceReceiverDto before;
        const std::string read = each_row(db_,
            "SELECT r.tax_id_label, r.tax_id, r.legal_name, r.postal_code, r.tax_regime, r.invoice_use, r.email, r.sale_id, s.id "
            "FROM sales s LEFT JOIN sale_invoice_receivers r ON r.sale_id = s.id WHERE s.folio = ?;",
            {folio}, [&](storage::SqliteStatement& st) {
                sale_id = st.get_text(8);
                exists = !st.is_null(7);
                if (exists) before = read_receiver(st);
            });
        if (!read.empty()) return OperationResult::fail(ErrorCode::StorageFailure, read);
        if (sale_id.empty()) return OperationResult::fail(ErrorCode::NotFound, "No se encontró la venta con folio " + folio + ".");

        std::string sql;
        std::vector<std::string> params;
        std::string event = "INVOICE_RECEIVER_SET", details;
        if (!receiver) {
            if (!exists) return OperationResult::fail(ErrorCode::NotFound, "Esta venta no tiene datos del cliente.");
            sql = "DELETE FROM sale_invoice_receivers WHERE sale_id = ?;";
            params = {sale_id};
            event = "INVOICE_RECEIVER_DELETED";
            details = "Datos del cliente para facturar borrados de la venta " + folio;
        } else {
            if (exists && before.tax_id_label == receiver->tax_id_label && before.tax_id == receiver->tax_id &&
                before.legal_name == receiver->legal_name && before.postal_code == receiver->postal_code &&
                before.tax_regime == receiver->tax_regime && before.invoice_use == receiver->invoice_use && before.email == receiver->email) {
                return OperationResult::ok();   // sin cambios
            }
            const std::string now = domain::now().local;
            params = {receiver->tax_id_label, receiver->tax_id, receiver->legal_name, receiver->postal_code, receiver->tax_regime,
                      receiver->invoice_use, receiver->email, now, user.value().id};
            if (exists) {
                sql = "UPDATE sale_invoice_receivers SET tax_id_label = ?, tax_id = ?, legal_name = ?, postal_code = ?, tax_regime = ?, "
                      "invoice_use = ?, email = ?, updated_at = ?, updated_by = ? WHERE sale_id = ?;";
                details = "Datos del cliente para facturar corregidos en la venta " + folio;
            } else {
                sql = "INSERT INTO sale_invoice_receivers (tax_id_label, tax_id, legal_name, postal_code, tax_regime, invoice_use, email, "
                      "updated_at, updated_by, sale_id, created_at, created_by) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?);";
                details = "Datos del cliente para facturar capturados en la venta " + folio;
            }
            params.push_back(sale_id);
            if (!exists) {
                params.push_back(now);
                params.push_back(user.value().id);
            }
        }
        const std::string written = each_row(db_, sql, params, [](storage::SqliteStatement&) {});
        if (!written.empty()) return OperationResult::fail(ErrorCode::StorageFailure, "No se pudieron guardar los datos del cliente. " + written);
        removed_old_value = exists;
        auto audit = account_service_->record_audit_event(event, details);
        if (!audit.is_success()) return OperationResult::fail(audit.error_code(), "No se pudo registrar en la bitácora: " + audit.error_message());
        return OperationResult::ok();
    };

    OperationResult result = db_.execute("BEGIN IMMEDIATE;");
    if (result.is_success()) {
        result = work();
        if (result.is_success()) result = db_.execute("COMMIT;");
        if (!result.is_success()) db_.execute("ROLLBACK;");
    }
    db_.execute("PRAGMA secure_delete = " + secure_before + ";");
    // El valor anterior también sale del registro de escritura (WAL). Si hay lectores activos el punto de control no se
    // completa y no pasa nada: el dato ya quedó reemplazado en la tabla.
    if (result.is_success() && removed_old_value) db_.execute("PRAGMA wal_checkpoint(TRUNCATE);");
    return result;
}

} // namespace app::services
