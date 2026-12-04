#include "src/frontend/invoice_data_dialog.hpp"
#include <wx/filedlg.h>
#include "src/frontend/confirm_action_dialog.hpp"
#include "src/frontend/dialog_controls.hpp"
#include "src/frontend/invoice_receiver_dialog.hpp"
#include "src/frontend/ticket_print_dialog.hpp"

namespace app::frontend {

namespace {

wxString from_utf8(const std::string& s) { return wxString::FromUTF8(s.c_str()); }
std::string to_utf8(const wxString& s) { return std::string(s.ToUTF8().data()); }
constexpr int kWidth = 640;
constexpr std::size_t kPreviewColumns = 42;

// Resumen de un rango: quién factura, cuántas ventas y los totales del servicio.
std::string range_summary(const contracts::InvoiceDataDto& d) {
    std::string out = "Del " + d.from_date + " al " + d.to_date + "\n";
    out += "Ventas: " + std::to_string(d.sales.size()) + "\n";
    switch (d.issuer_origin) {
        case contracts::IssuerOrigin::Sale:
            out += "Emisor: " + d.issuer.legal_name + "\n" + d.issuer.tax_id_label + ": " + d.issuer.tax_id + "\n";
            break;
        case contracts::IssuerOrigin::CurrentConfig:
            out += "Emisor: datos actuales de Configuración\n(las ventas no guardaron emisor)\n";
            out += d.issuer.legal_name + "\n" + d.issuer.tax_id_label + ": " + d.issuer.tax_id + "\n";
            break;
        case contracts::IssuerOrigin::Mixed:
            out += "Emisor: varios en el rango; cada venta\nlleva el suyo en el archivo.\n";
            break;
        case contracts::IssuerOrigin::None:
            out += "Emisor: sin datos fiscales\n";
            break;
    }
    out += "------------------------------------------\n";
    out += "Importe:  " + d.totals.amount.to_string() + "\n";
    out += "Base:     " + d.totals.base.to_string() + "\n";
    for (const auto& t : d.taxes) out += contracts::tax_label(t.name, t.rate_bp) + ":  " + t.tax.to_string() + "\n";
    if (d.totals.untaxed.cents() > 0) out += "Sin desglose: " + d.totals.untaxed.to_string() + "\n";
    if (d.totals.refunded.cents() > 0) {
        out += "Reembolsado:  " + d.totals.refunded.to_string() + "\n";
        out += "Neto después de reembolsos: " + d.totals.net_after_refunds.to_string() + "\n";
    }
    return out;
}

} // namespace

InvoiceDataDialog::InvoiceDataDialog(wxWindow* parent, std::shared_ptr<contracts::IInvoiceDataService> service,
                                     std::shared_ptr<contracts::IPrintConfigService> print_config, const std::string& folio)
    : wxDialog(parent, wxID_ANY, wxString::FromUTF8("Datos para facturar")), service_(std::move(service)),
      print_config_(std::move(print_config)), folio_(folio) {
    build(wxString::FromUTF8("Venta ") + from_utf8(folio_));
    if (!refresh_sale()) {
        btn_csv_->Disable();
        btn_json_->Disable();
        if (btn_print_) btn_print_->Disable();
        if (btn_client_) btn_client_->Disable();
    }
}

bool InvoiceDataDialog::refresh_sale() {
    auto doc = service_->get_sale_invoice_document(folio_);
    if (!doc.is_success()) {
        show_message(from_utf8(doc.error_message()), true);
        return false;
    }
    txt_preview_->ChangeValue(from_utf8(doc.value().to_formatted_text(kPreviewColumns)));
    auto receiver = service_->get_sale_receiver(folio_);
    const wxString client = !receiver.is_success() || receiver.value().empty() ? wxString::FromUTF8("sin datos")
                                                                              : from_utf8(receiver.value().legal_name);
    // SetLabelText: un «&» del nombre se muestra tal cual. Si no cabe, se recorta con puntos suspensivos.
    lbl_client_->SetLabelText(wxT("Cliente: ") + client);
    lbl_client_->Refresh();
    Layout();
    return true;
}

void InvoiceDataDialog::on_receiver() {
    InvoiceReceiverDialog dlg(this, service_, folio_);
    if (dlg.ShowModal() != wxID_OK) return;
    if (refresh_sale()) show_message(dlg.outcome(), false);
}

InvoiceDataDialog::InvoiceDataDialog(wxWindow* parent, std::shared_ptr<contracts::IInvoiceDataService> service,
                                     const std::string& from_date, const std::string& to_date)
    : wxDialog(parent, wxID_ANY, wxString::FromUTF8("Datos para facturar")), service_(std::move(service)), from_(from_date), to_(to_date) {
    build(wxString::FromUTF8("Factura global por fechas"));
    auto data = service_->get_range_invoice_data(from_, to_);
    if (data.is_success()) {
        txt_preview_->ChangeValue(from_utf8(range_summary(data.value())));
    } else {
        show_message(from_utf8(data.error_message()), true);
        btn_csv_->Disable();
        btn_json_->Disable();
    }
}

void InvoiceDataDialog::build(const wxString& heading) {
    Theme::apply_app_icon(this);
    SetBackgroundColour(Theme::ColorSurface);
    const bool touch = Theme::is_touch();
    const int btn_h = touch ? 48 : 36;
    auto* root = new wxBoxSizer(wxVERTICAL);
    auto* title = new wxStaticText(this, wxID_ANY, heading);
    title->SetFont(Theme::get_font_subtitle(wxFONTWEIGHT_BOLD));
    title->SetForegroundColour(Theme::ColorBrandDeep);
    root->Add(title, 0, wxALL, Theme::px(this, 12));

    if (!folio_.empty()) {   // B24: el cliente de la venta; el nombre largo se recorta sin empujar el botón
        auto* client_row = new wxBoxSizer(wxHORIZONTAL);
        lbl_client_ = new wxStaticText(this, wxID_ANY, wxT("Cliente: sin datos"), wxDefaultPosition, wxDefaultSize,
                                       wxST_ELLIPSIZE_END | wxST_NO_AUTORESIZE);
        lbl_client_->SetFont(Theme::get_font_body());
        lbl_client_->SetForegroundColour(Theme::ColorText);
        lbl_client_->SetMinSize(wxSize(Theme::px(this, 40), -1));
        btn_client_ = ui::dialog_action(this, wxT("Datos del cliente..."), btn_h, false);
        client_row->Add(lbl_client_, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, Theme::px(this, 8));
        client_row->Add(btn_client_, 0, wxALIGN_CENTER_VERTICAL);
        root->Add(client_row, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, Theme::px(this, 12));
        btn_client_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { on_receiver(); });
    }

    // La vista previa tiene 42 columnas como mucho: cabe sin barra horizontal.
    txt_preview_ = new wxTextCtrl(this, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize,
                                  wxTE_MULTILINE | wxTE_READONLY | wxTE_WORDWRAP);
    txt_preview_->SetFont(wxFont(wxFontInfo(10).Family(wxFONTFAMILY_TELETYPE)));
    root->Add(txt_preview_, 1, wxEXPAND | wxLEFT | wxRIGHT, Theme::px(this, 12));

    lbl_message_ = new wxStaticText(this, wxID_ANY, wxEmptyString);
    lbl_message_->SetFont(Theme::get_font_body(wxFONTWEIGHT_BOLD));
    lbl_message_->SetMinSize(wxSize(Theme::px(this, kWidth - 24), 2 * lbl_message_->GetTextExtent(wxT("Ag")).GetHeight() + Theme::px(this, 4)));
    root->Add(lbl_message_, 0, wxEXPAND | wxALL, Theme::px(this, 12));

    auto* buttons = new wxBoxSizer(wxHORIZONTAL);
    btn_csv_ = ui::dialog_action(this, wxT("Guardar CSV..."), btn_h, false);
    btn_json_ = ui::dialog_action(this, wxT("Guardar JSON..."), btn_h, false);
    buttons->Add(btn_csv_, 0, wxRIGHT, Theme::px(this, 8));
    buttons->Add(btn_json_, 0, wxRIGHT, Theme::px(this, 8));
    if (!folio_.empty()) {
        btn_print_ = ui::dialog_action(this, wxT("Imprimir"), btn_h, true);
        buttons->Add(btn_print_, 0);
        btn_print_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { on_print(); });
    }
    buttons->AddStretchSpacer(1);
    buttons->Add(ui::dialog_action(this, wxT("Cerrar"), btn_h, false, wxID_CANCEL), 0);
    root->Add(buttons, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, Theme::px(this, 12));
    SetSizer(root);
    SetClientSize(Theme::px(this, wxSize(kWidth, 520)));
    CentreOnParent();

    btn_csv_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { on_save(contracts::InvoiceFormat::Csv); });
    btn_json_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { on_save(contracts::InvoiceFormat::Json); });
}

void InvoiceDataDialog::show_message(const wxString& text, bool is_error) {
    lbl_message_->SetForegroundColour(is_error ? Theme::ColorError : Theme::ColorSuccess);
    lbl_message_->SetLabel(text);
    if (!text.empty()) lbl_message_->Wrap(Theme::px(this, kWidth - 32));
    lbl_message_->Refresh();
    Layout();
}

void InvoiceDataDialog::on_save(contracts::InvoiceFormat format) {
    const bool csv = format == contracts::InvoiceFormat::Csv;
    const std::string scope = folio_.empty() ? from_ + "_a_" + to_ : folio_;
    const std::string suggested = "datos_factura_" + scope + (csv ? ".csv" : ".json");
    // Sin wxFD_OVERWRITE_PROMPT: el servicio avisa con Conflict y aquí se pregunta Reemplazar / Cancelar.
    wxFileDialog dlg(this, wxString::FromUTF8("Guardar datos para facturar"), wxEmptyString, from_utf8(suggested),
                     csv ? wxT("Archivo CSV (*.csv)|*.csv") : wxT("Archivo JSON (*.json)|*.json"), wxFD_SAVE);
    if (dlg.ShowModal() != wxID_OK) return;
    const std::string path = to_utf8(dlg.GetPath());
    auto save = [&](bool overwrite) {
        return folio_.empty() ? service_->export_range_invoice_data(from_, to_, format, path, overwrite)
                              : service_->export_sale_invoice_data(folio_, format, path, overwrite);
    };
    auto res = save(false);
    if (!res.is_success() && res.error_code() == contracts::ErrorCode::Conflict) {
        ConfirmActionDialog ask(
            this,
            wxT("Archivo existente"),
            wxT("Archivo existente"),
            from_utf8("El archivo ya existe:\n" + path + "\n\n¿Deseas reemplazarlo?"),
            wxT("Cancelar"),
            wxT("Reemplazar"),
            false,
            wxEmptyString,
            wxEmptyString,
            wxEmptyString,
            false
        );
        if (ask.ShowModal() != wxID_OK) return;
        res = save(true);
    }
    if (!res.is_success()) {
        show_message(from_utf8(res.error_message()), true);
        return;
    }
    show_message(wxString::Format(wxString::FromUTF8("Guardado: %s (%lld venta(s), %lld concepto(s))"), from_utf8(res.value().file_name),
                                  static_cast<long long>(res.value().sales_written), static_cast<long long>(res.value().concepts_written)),
                 false);
}

void InvoiceDataDialog::on_print() {
    auto doc = service_->get_sale_invoice_document(folio_);
    if (!doc.is_success()) {
        show_message(from_utf8(doc.error_message()), true);
        return;
    }
    contracts::PrinterStationConfig cfg;
    if (print_config_) {
        auto res = print_config_->get_station_config();
        if (res.is_success()) cfg = res.value();
    }
    TicketPrintDialog dlg(this, doc.value(), cfg);
    dlg.ShowModal();
}

} // namespace app::frontend
