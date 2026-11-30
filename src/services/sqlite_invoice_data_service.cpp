#include "app/services/sqlite_invoice_data_service.hpp"

#include <algorithm>
#include "app/domain/clock.hpp"
#include "app/services/export_writer.hpp"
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
               ", \"forma_pago\": " + json_string(s.payment_method) + ", \"desglose\": " + json_string(breakdown_text(s.breakdown)) + ",\n";
        out += "     \"emisor\": " + json_issuer(s.issuer_origin, s.issuer) + ",\n";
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
    const std::vector<std::string> header = {
        "Tipo de fila", "Folio", "Fecha", "Forma de pago", "Nombre del identificador", "Identificador", "Razón social", "Régimen",
        "Dirección", "Código postal", "Origen del emisor", "Tipo de concepto", "Descripción", "Clave de producto", "Clave de unidad",
        "Cantidad", "Precio unitario", "Importe bruto", "Descuento", "Importe", "Impuesto", "Tasa (%)", "Base", "Importe del impuesto",
        "Desglose", "Piezas reembolsadas", "Importe reembolsado", "Base reembolsada", "Impuesto reembolsado", "Neto después de reembolsos"};
    std::vector<std::vector<std::string>> rows;
    auto head = [&](const char* type, const std::string& folio, const std::string& date, const std::string& method,
                    IssuerOrigin origin, const contracts::FiscalDataDto& f) {
        return std::vector<std::string>{type, csv_text(folio), csv_text(date), csv_text(method), csv_text(f.tax_id_label), csv_text(f.tax_id),
                                        csv_text(f.legal_name), csv_text(f.tax_regime), csv_text(f.address), csv_text(f.postal_code),
                                        origin_text(origin)};
    };
    auto total_cells = [&](std::vector<std::string> row, const InvoiceTotalsDto& t, BreakdownStatus status, std::int64_t refunded_base,
                           std::int64_t refunded_tax) {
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
        rows.push_back(std::move(row));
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
            rows.push_back(std::move(row));
            refunded_base += c.refunded_base.cents();
            refunded_tax += c.refunded_tax.cents();
        }
        total_cells(head("total_venta", s.folio, s.created_at, method_label(s.payment_method), s.issuer_origin, s.issuer), s.totals,
                    s.breakdown, refunded_base, refunded_tax);
        all_refunded_base += refunded_base;
        all_refunded_tax += refunded_tax;
    }
    total_cells(head("total_general", d.folio, "", "", d.issuer_origin, d.issuer), d.totals, overall_status(d), all_refunded_base,
                all_refunded_tax);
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
        "s.surcharge_tax_rate_bp, s.surcharge_tax_base_cents, s.surcharge_tax_cents, s.surcharge_product_key, s.surcharge_unit_key "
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
            "COALESCE((SELECT SUM(r.tax_cents) FROM refund_items r WHERE r.sale_item_id = si.id), 0) "
            "FROM sale_items si WHERE si.sale_id = ? ORDER BY si.rowid;",
            {x.id}, [&](storage::SqliteStatement& st) {
                InvoiceConceptDto c;
                c.description = st.get_text(0);
                c.quantity = st.get_int64(1);
                c.unit_price = Money::from_cents(st.get_int64(2));
                c.gross = Money::from_cents(st.get_int64(3));
                c.discount = Money::from_cents(st.get_int64(4));
                c.amount = c.gross - c.discount;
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

} // namespace app::services
