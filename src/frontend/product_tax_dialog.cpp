#include "src/frontend/product_tax_dialog.hpp"

namespace app::frontend {

namespace {
wxString from_utf8(const std::string& s) { return wxString::FromUTF8(s.c_str()); }
std::string to_utf8(const wxString& s) { return std::string(s.ToUTF8().data()); }
constexpr int kContentWidth = 420;
} // namespace

ProductTaxDialog::ProductTaxDialog(wxWindow* parent, std::shared_ptr<contracts::ITaxService> tax_service,
                                   const std::string& product_id, const std::string& product_name)
    : wxDialog(parent, wxID_ANY, wxString::FromUTF8("Impuesto y claves")), tax_service_(std::move(tax_service)), product_id_(product_id) {
    Theme::apply_app_icon(this);
    SetBackgroundColour(Theme::ColorSurface);
    const bool touch = Theme::is_touch();
    const int field_h = touch ? 48 : 34;
    auto* col = new wxBoxSizer(wxVERTICAL);

    auto* name = new wxStaticText(this, wxID_ANY, from_utf8(product_name));
    name->SetFont(Theme::get_font_subtitle(wxFONTWEIGHT_BOLD));
    name->SetForegroundColour(Theme::ColorBrandDeep);
    name->Wrap(Theme::px(this, kContentWidth));
    col->Add(name, 0, wxBOTTOM, Theme::px(this, 12));

    col->Add(ui::dialog_caption(this, wxT("Impuesto")), 0, wxBOTTOM, Theme::px(this, 4));
    choice_ = ui::make_choice_field(this, field_h, kContentWidth);
    col->Add(choice_.window, 0, wxEXPAND | wxBOTTOM, Theme::px(this, 10));
    col->Add(ui::dialog_caption(this, wxString::FromUTF8("Clave de producto (opcional)")), 0, wxBOTTOM, Theme::px(this, 4));
    col->Add(ui::make_text_field(this, txt_product_key_, field_h, -1, Theme::get_font_body()), 0, wxEXPAND | wxBOTTOM, Theme::px(this, 10));
    col->Add(ui::dialog_caption(this, wxString::FromUTF8("Clave de unidad (opcional)")), 0, wxBOTTOM, Theme::px(this, 4));
    col->Add(ui::make_text_field(this, txt_unit_key_, field_h, -1, Theme::get_font_body()), 0, wxEXPAND | wxBOTTOM, Theme::px(this, 10));
    // El límite es de 20 caracteres (lo aplica el servicio); el campo cuenta unidades UTF-16, hasta dos por carácter.
    txt_product_key_->SetMaxLength(40);
    txt_unit_key_->SetMaxLength(40);

    lbl_error_ = new wxStaticText(this, wxID_ANY, wxEmptyString);
    lbl_error_->SetFont(Theme::get_font_body(wxFONTWEIGHT_BOLD));
    lbl_error_->SetForegroundColour(Theme::ColorError);
    lbl_error_->SetMinSize(wxSize(Theme::px(this, kContentWidth), 2 * lbl_error_->GetTextExtent(wxT("Ag")).GetHeight() + Theme::px(this, 4)));
    col->Add(lbl_error_, 0, wxEXPAND | wxBOTTOM, Theme::px(this, 10));

    auto* buttons = new wxBoxSizer(wxHORIZONTAL);
    buttons->AddStretchSpacer(1);
    buttons->Add(ui::dialog_action(this, wxT("Cancelar"), touch ? 48 : 36, false, wxID_CANCEL), 0, wxRIGHT, Theme::px(this, 8));
    btn_save_ = ui::dialog_action(this, wxT("Guardar"), touch ? 48 : 36, true);
    buttons->Add(btn_save_, 0);
    col->Add(buttons, 0, wxEXPAND);

    auto* outer = new wxBoxSizer(wxVERTICAL);
    outer->Add(col, 1, wxEXPAND | wxALL, Theme::px(this, 16));
    SetSizer(outer);

    auto current = tax_service_->get_product_tax(product_id_);
    auto taxes = tax_service_->list_taxes(false);
    if (!current.is_success() || !taxes.is_success()) {
        show_error(current.is_success() ? taxes.error_message() : current.error_message());
        btn_save_->Disable();
    } else {
        const auto& c = current.value();
        wxArrayString choices;
        choices.Add(wxString::FromUTF8("Según su categoría (") +
                    (c.category_tax_label.empty() ? wxString::FromUTF8("sin impuesto") : from_utf8(c.category_tax_label)) + wxT(")"));
        int selected = 0;
        for (const auto& t : taxes.value()) {
            tax_ids_.push_back(t.id);
            choices.Add(from_utf8(contracts::tax_label(t.name, t.rate_bp)));
            if (t.id == c.tax_id) selected = static_cast<int>(tax_ids_.size());
        }
        choice_.set(choices, selected);
        txt_product_key_->ChangeValue(from_utf8(c.product_key));
        txt_unit_key_->ChangeValue(from_utf8(c.unit_key));
    }
    outer->SetSizeHints(this);
    Fit();
    CentreOnParent();
    btn_save_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { on_save(); });
}

void ProductTaxDialog::show_error(const std::string& message) {
    lbl_error_->SetLabel(from_utf8(message));
    lbl_error_->Wrap(Theme::px(this, kContentWidth));
    Layout();
}

void ProductTaxDialog::on_save() {
    const int sel = choice_.selected();
    const std::string tax_id = sel > 0 && sel <= static_cast<int>(tax_ids_.size()) ? tax_ids_[static_cast<std::size_t>(sel - 1)] : "";
    auto res = tax_service_->set_product_tax(product_id_, tax_id, to_utf8(txt_product_key_->GetValue()), to_utf8(txt_unit_key_->GetValue()));
    if (!res.is_success()) {
        show_error(res.error_message());
        return;
    }
    EndModal(wxID_OK);
}

} // namespace app::frontend
