#include "src/frontend/invoice_receiver_dialog.hpp"
#include "src/frontend/confirm_action_dialog.hpp"
#include "src/frontend/dialog_controls.hpp"

namespace app::frontend {

namespace {
wxString from_utf8(const std::string& s) { return wxString::FromUTF8(s.c_str()); }
std::string to_utf8(const wxString& s) { return std::string(s.ToUTF8().data()); }
constexpr int kContentWidth = 600;
constexpr int kGap = 12;
constexpr int kHalfWidth = (kContentWidth - kGap) / 2;
} // namespace

InvoiceReceiverDialog::InvoiceReceiverDialog(wxWindow* parent, std::shared_ptr<contracts::IInvoiceDataService> service,
                                             const std::string& folio)
    : wxDialog(parent, wxID_ANY, wxString::FromUTF8("Datos del cliente")), service_(std::move(service)), folio_(folio) {
    Theme::apply_app_icon(this);
    SetBackgroundColour(Theme::ColorSurface);
    const bool touch = Theme::is_touch();
    const int field_h = touch ? 48 : 34;
    const int btn_h = touch ? 48 : 36;
    auto* col = new wxBoxSizer(wxVERTICAL);

    auto* title = new wxStaticText(this, wxID_ANY, wxString::FromUTF8("Venta ") + from_utf8(folio_));
    title->SetFont(Theme::get_font_subtitle(wxFONTWEIGHT_BOLD));
    title->SetForegroundColour(Theme::ColorBrandDeep);
    col->Add(title, 0, wxBOTTOM, Theme::px(this, 10));

    // Un campo con su rótulo. El límite lo aplica el servicio; el control cuenta unidades UTF-16, hasta dos por carácter.
    auto field = [&](wxSizer* into, const char* caption, wxTextCtrl*& out, int width, int max_chars) {
        auto* box = new wxBoxSizer(wxVERTICAL);
        box->Add(ui::dialog_caption(this, wxString::FromUTF8(caption)), 0, wxBOTTOM, Theme::px(this, 4));
        wxWindow* wrapper = ui::make_text_field(this, out, field_h, -1, Theme::get_font_body());
        wrapper->SetMinSize(wxSize(Theme::px(this, width), wrapper->GetMinSize().GetHeight()));
        box->Add(wrapper, 0, wxEXPAND);
        out->SetMaxLength(2 * static_cast<unsigned long>(max_chars));
        into->Add(box, 1, wxEXPAND);
    };
    auto pair = [&]() {
        auto* row = new wxBoxSizer(wxHORIZONTAL);
        col->Add(row, 0, wxEXPAND | wxBOTTOM, Theme::px(this, 8));
        return row;
    };

    auto* first = pair();
    field(first, "Nombre del identificador", txt_label_, kHalfWidth, 20);
    first->AddSpacer(Theme::px(this, kGap));
    field(first, "Identificador", txt_id_, kHalfWidth, 30);
    txt_label_->SetHint(wxString::FromUTF8("RFC, NIF, CUIT..."));
    field(pair(), "Nombre o razón social", txt_name_, kContentWidth, 150);
    auto* third = pair();
    field(third, "Código postal (opcional)", txt_postal_, kHalfWidth, 12);
    third->AddSpacer(Theme::px(this, kGap));
    field(third, "Régimen fiscal (opcional)", txt_regime_, kHalfWidth, 100);
    auto* fourth = pair();
    field(fourth, "Uso de la factura (opcional)", txt_use_, kHalfWidth, 100);
    fourth->AddSpacer(Theme::px(this, kGap));
    field(fourth, "Correo (opcional)", txt_email_, kHalfWidth, 254);

    lbl_error_ = new wxStaticText(this, wxID_ANY, wxEmptyString);
    lbl_error_->SetFont(Theme::get_font_body(wxFONTWEIGHT_BOLD));
    lbl_error_->SetForegroundColour(Theme::ColorError);
    lbl_error_->SetMinSize(wxSize(Theme::px(this, kContentWidth), 3 * lbl_error_->GetTextExtent(wxT("Ag")).GetHeight() + Theme::px(this, 4)));
    col->Add(lbl_error_, 0, wxEXPAND | wxBOTTOM, Theme::px(this, 8));

    auto* buttons = new wxBoxSizer(wxHORIZONTAL);
    btn_remove_ = ui::dialog_action(this, wxT("Quitar datos"), btn_h, false);
    buttons->Add(btn_remove_, 0);
    buttons->AddStretchSpacer(1);
    buttons->Add(ui::dialog_action(this, wxT("Cancelar"), btn_h, false, wxID_CANCEL), 0, wxRIGHT, Theme::px(this, 8));
    btn_save_ = ui::dialog_action(this, wxT("Guardar"), btn_h, true);
    buttons->Add(btn_save_, 0);
    col->Add(buttons, 0, wxEXPAND);

    auto* outer = new wxBoxSizer(wxVERTICAL);
    outer->Add(col, 1, wxEXPAND | wxALL, Theme::px(this, 16));
    SetSizer(outer);

    auto current = service_->get_sale_receiver(folio_);
    if (!current.is_success()) {
        show_error(current.error_message());
        btn_save_->Disable();
        btn_remove_->Hide();
    } else {
        const auto& r = current.value();
        txt_label_->ChangeValue(from_utf8(r.tax_id_label));
        txt_id_->ChangeValue(from_utf8(r.tax_id));
        txt_name_->ChangeValue(from_utf8(r.legal_name));
        txt_postal_->ChangeValue(from_utf8(r.postal_code));
        txt_regime_->ChangeValue(from_utf8(r.tax_regime));
        txt_use_->ChangeValue(from_utf8(r.invoice_use));
        txt_email_->ChangeValue(from_utf8(r.email));
        btn_remove_->Show(!r.empty() && r.can_delete);
    }
    btn_save_->SetDefault();
    outer->SetSizeHints(this);
    Fit();
    CentreOnParent();
    btn_save_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { on_save(); });
    btn_remove_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { on_remove(); });
}

void InvoiceReceiverDialog::show_error(const std::string& message) {
    lbl_error_->SetLabelText(from_utf8(message));
    lbl_error_->Wrap(Theme::px(this, kContentWidth));
    Layout();
}

void InvoiceReceiverDialog::on_save() {
    contracts::InvoiceReceiverDto r;
    r.tax_id_label = to_utf8(txt_label_->GetValue());
    r.tax_id = to_utf8(txt_id_->GetValue());
    r.legal_name = to_utf8(txt_name_->GetValue());
    r.postal_code = to_utf8(txt_postal_->GetValue());
    r.tax_regime = to_utf8(txt_regime_->GetValue());
    r.invoice_use = to_utf8(txt_use_->GetValue());
    r.email = to_utf8(txt_email_->GetValue());
    auto res = service_->set_sale_receiver(folio_, r);
    if (!res.is_success()) {
        show_error(res.error_message());
        return;
    }
    outcome_ = wxString::FromUTF8("Datos del cliente guardados.");
    EndModal(wxID_OK);
}

void InvoiceReceiverDialog::on_remove() {
    ConfirmActionDialog ask(
        this,
        wxT("Quitar datos del cliente"),
        wxT("Quitar datos del cliente"),
        wxString::FromUTF8("¿Quitar los datos del cliente de la venta ") + from_utf8(folio_) +
            wxString::FromUTF8("?\nLos respaldos y archivos ya guardados los conservan."),
        wxT("Cancelar"),
        wxT("Quitar"),
        false,
        wxEmptyString,
        wxEmptyString,
        wxEmptyString,
        false
    );
    if (ask.ShowModal() != wxID_OK) return;
    auto res = service_->delete_sale_receiver(folio_);
    if (!res.is_success()) {
        show_error(res.error_message());
        return;
    }
    outcome_ = wxString::FromUTF8("Datos del cliente quitados.");
    EndModal(wxID_OK);
}

} // namespace app::frontend
