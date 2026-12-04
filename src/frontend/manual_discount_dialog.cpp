#include "src/frontend/manual_discount_dialog.hpp"
#include "src/frontend/numeric_keypad.hpp"
#include "src/frontend/theme.hpp"
#include "src/frontend/ui_helpers.hpp"
#include "app/domain/manual_discount.hpp"
#include <algorithm>

namespace app::frontend {

namespace {

wxString from_utf8(const std::string& s) { return wxString::FromUTF8(s.c_str()); }

wxButton* dialog_button(wxWindow* parent, int id, const wxString& label, int height, bool primary) {
    auto* b = new wxButton(parent, id, label);
    if (primary) Theme::style_button_primary(b, height);
    else Theme::style_button_secondary(b, height);
    const int w = b->GetTextExtent(label).GetWidth() + Theme::px(b, 36);
    b->InvalidateBestSize();
    b->SetMinSize(wxSize(std::max(w, b->GetBestSize().GetWidth()), std::max(Theme::px(b, height), b->GetBestSize().GetHeight())));
    return b;
}

wxStaticText* caption(wxWindow* parent, const wxString& text) {
    auto* l = new wxStaticText(parent, wxID_ANY, text);
    l->SetFont(Theme::get_font_body(wxFONTWEIGHT_BOLD));
    l->SetForegroundColour(Theme::ColorText);
    return l;
}

} // namespace

ManualDiscountDialog::ManualDiscountDialog(wxWindow* parent, std::shared_ptr<contracts::ICartService> cart_service)
    : wxDialog(parent, wxID_ANY, wxString::FromUTF8("Descuento a la cuenta")), cart_service_(std::move(cart_service)) {
    Theme::apply_app_icon(this);
    SetBackgroundColour(Theme::ColorSurface);
    const bool touch = Theme::is_touch();
    const int ctrl_h = touch ? 48 : 34;
    wrap_px_ = Theme::px(this, touch ? 400 : 360);

    auto cart = cart_service_->get_cart();
    const bool has_discount = cart.is_success() && cart.value().has_manual_discount;

    auto* outer = new wxBoxSizer(wxHORIZONTAL);
    auto* col = new wxBoxSizer(wxVERTICAL);

    if (cart.is_success()) {
        const std::int64_t net = cart.value().subtotal.cents() - cart.value().discount.cents();
        auto* lbl_total = new wxStaticText(this, wxID_ANY, wxString::FromUTF8("Total del pedido sin este descuento: ")
                                           + from_utf8(contracts::Money::from_cents(net).to_string()));
        lbl_total->SetFont(Theme::get_font_body());
        lbl_total->SetForegroundColour(Theme::ColorTextSecondary);
        col->Add(lbl_total, 0, wxBOTTOM, Theme::px(this, 8));
    }

    auto* kinds = new wxBoxSizer(wxHORIZONTAL);
    btn_amount_ = dialog_button(this, wxID_ANY, wxString::FromUTF8("Monto ($)"), ctrl_h, true);
    btn_percent_ = dialog_button(this, wxID_ANY, wxString::FromUTF8("Porcentaje (%)"), ctrl_h, false);
    kinds->Add(btn_amount_, 1, wxRIGHT, Theme::px(this, 8));
    kinds->Add(btn_percent_, 1);
    col->Add(kinds, 0, wxEXPAND | wxBOTTOM, Theme::px(this, 8));

    lbl_value_ = caption(this, wxString::FromUTF8("Monto del descuento"));
    col->Add(lbl_value_, 0, wxBOTTOM, Theme::px(this, 4));
    col->Add(ui::make_text_field(this, txt_value_, ctrl_h, -1, Theme::get_font_subtitle()), 0, wxEXPAND | wxBOTTOM, Theme::px(this, 8));
    col->Add(caption(this, wxString::FromUTF8("Motivo (obligatorio)")), 0, wxBOTTOM, Theme::px(this, 4));
    col->Add(ui::make_text_field(this, txt_reason_, ctrl_h, -1, Theme::get_font_body()), 0, wxEXPAND | wxBOTTOM, Theme::px(this, 8));
    txt_reason_->SetMaxLength(200);

    lbl_message_ = new wxStaticText(this, wxID_ANY, wxEmptyString);
    lbl_message_->SetFont(Theme::get_font_body(wxFONTWEIGHT_BOLD));
    // Dos renglones reservados: el diálogo no cambia de tamaño al escribir.
    lbl_message_->SetMinSize(wxSize(wrap_px_, 2 * lbl_message_->GetTextExtent(wxT("Ag")).GetHeight() + Theme::px(this, 4)));
    col->Add(lbl_message_, 0, wxEXPAND | wxBOTTOM, Theme::px(this, 12));

    auto* buttons = new wxBoxSizer(wxHORIZONTAL);
    if (has_discount) {
        auto* btn_remove = dialog_button(this, wxID_ANY, wxString::FromUTF8("Quitar descuento"), ctrl_h, false);
        btn_remove->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { on_remove(); });
        buttons->Add(btn_remove, 0, wxRIGHT, Theme::px(this, 8));
    }
    buttons->AddStretchSpacer(1);
    auto* btn_cancel = dialog_button(this, wxID_CANCEL, wxString::FromUTF8("Cancelar"), ctrl_h, false);
    auto* btn_apply = dialog_button(this, wxID_ANY, wxString::FromUTF8("Aplicar"), ctrl_h, true);
    buttons->Add(btn_cancel, 0, wxRIGHT, Theme::px(this, 8));
    buttons->Add(btn_apply, 0);
    col->Add(buttons, 0, wxEXPAND);

    outer->Add(col, 1, wxEXPAND | wxALL, Theme::px(this, 16));
    if (touch) {
        keypad_ = new ui::NumericKeypad(this, true, false);
        keypad_->set_target_field(txt_value_, false);
        outer->Add(keypad_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT | wxTOP | wxBOTTOM, Theme::px(this, 16));
    }
    SetSizerAndFit(outer);
    CentreOnParent();

    btn_amount_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { set_kind(contracts::ManualDiscountKind::Amount); });
    btn_percent_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { set_kind(contracts::ManualDiscountKind::Percent); });
    txt_value_->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { update_preview(); });
    btn_apply->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { on_apply(); });

    if (has_discount) {
        txt_reason_->ChangeValue(from_utf8(cart.value().manual_discount_reason));
        set_kind(cart.value().manual_discount_kind);
        const std::int64_t v = cart.value().manual_discount_value;
        txt_value_->SetValue(wxString::Format(wxT("%lld.%02lld"), static_cast<long long>(v / 100), static_cast<long long>(v % 100)));
    }
    txt_value_->SetFocus();
}

void ManualDiscountDialog::set_kind(contracts::ManualDiscountKind kind) {
    kind_ = kind;
    const int ctrl_h = Theme::is_touch() ? 48 : 34;
    const bool amount = kind == contracts::ManualDiscountKind::Amount;
    if (amount) {
        Theme::style_button_primary(btn_amount_, ctrl_h);
        Theme::style_button_secondary(btn_percent_, ctrl_h);
    } else {
        Theme::style_button_secondary(btn_amount_, ctrl_h);
        Theme::style_button_primary(btn_percent_, ctrl_h);
    }
    btn_amount_->Refresh();
    btn_percent_->Refresh();
    lbl_value_->SetLabel(amount ? wxString::FromUTF8("Monto del descuento") : wxString::FromUTF8("Porcentaje del descuento"));
    update_preview();
}

bool ManualDiscountDialog::read_value(std::int64_t& out) const {
    const std::string text(txt_value_->GetValue().ToUTF8().data());
    if (kind_ == contracts::ManualDiscountKind::Percent) return domain::parse_percent_hundredths(text, out);
    auto money = contracts::Money::try_parse(text);
    if (!money.is_success()) return false;
    out = money.value().cents();
    return true;
}

void ManualDiscountDialog::show_message(const wxString& text, bool is_error) {
    lbl_message_->SetForegroundColour(is_error ? Theme::ColorError : Theme::ColorSuccess);
    lbl_message_->SetLabel(text);
    if (!text.empty()) lbl_message_->Wrap(wrap_px_);
    lbl_message_->Refresh();
    Layout();
}

void ManualDiscountDialog::update_preview() {
    if (txt_value_->GetValue().empty()) {
        show_message(wxEmptyString, false);
        return;
    }
    std::int64_t value = 0;
    if (!read_value(value)) {
        show_message(kind_ == contracts::ManualDiscountKind::Percent
                         ? wxString::FromUTF8("Escriba un porcentaje entre 0.01 y 100.")
                         : wxString::FromUTF8("Escriba un monto válido, por ejemplo 10.50."), true);
        return;
    }
    auto preview = cart_service_->preview_manual_discount(kind_, value);
    if (!preview.is_success()) {
        show_message(from_utf8(preview.error_message()), true);
        return;
    }
    show_message(wxString::FromUTF8("Descuento: ") + from_utf8(preview.value().amount.to_string()) +
                     wxString::FromUTF8("   ·   Total: ") + from_utf8(preview.value().total_after.to_string()) +
                     (preview.value().added_tax_after.cents() > 0 ? wxString::FromUTF8(" (con impuesto)") : wxString()), false);
}

void ManualDiscountDialog::on_apply() {
    contracts::ManualDiscountRequestDto request;
    request.kind = kind_;
    if (!read_value(request.value)) {
        show_message(kind_ == contracts::ManualDiscountKind::Percent
                         ? wxString::FromUTF8("Escriba un porcentaje entre 0.01 y 100.")
                         : wxString::FromUTF8("Escriba un monto válido, por ejemplo 10.50."), true);
        return;
    }
    request.reason = std::string(txt_reason_->GetValue().ToUTF8().data());
    // El servicio revisa primero el valor y el motivo; si la sesión no puede autorizar, responde Forbidden.
    auto result = cart_service_->set_manual_discount(request);
    if (result.is_success()) {
        EndModal(wxID_OK);
        return;
    }
    if (result.error_code() == contracts::ErrorCode::Forbidden) {
        DiscountAuthorizationDialog auth(this, cart_service_, request);
        if (auth.ShowModal() == wxID_OK) EndModal(wxID_OK);
        return;
    }
    show_message(from_utf8(result.error_message()), true);
}

void ManualDiscountDialog::on_remove() {
    auto result = cart_service_->clear_manual_discount();
    if (!result.is_success()) {
        show_message(from_utf8(result.error_message()), true);
        return;
    }
    EndModal(wxID_OK);
}

DiscountAuthorizationDialog::DiscountAuthorizationDialog(wxWindow* parent, std::shared_ptr<contracts::ICartService> cart_service,
                                                         contracts::ManualDiscountRequestDto request)
    : wxDialog(parent, wxID_ANY, wxString::FromUTF8("Autorizar descuento")), cart_service_(std::move(cart_service)),
      request_(std::move(request)) {
    Theme::apply_app_icon(this);
    SetBackgroundColour(Theme::ColorSurface);
    const bool touch = Theme::is_touch();
    const int ctrl_h = touch ? 48 : 34;
    wrap_px_ = Theme::px(this, touch ? 400 : 340);

    auto* col = new wxBoxSizer(wxVERTICAL);
    auto* intro = new wxStaticText(this, wxID_ANY, wxString::FromUTF8(
        "Pida a una cuenta con permiso para hacer descuentos que escriba su usuario y contraseña. Su sesión no cambia."));
    intro->SetFont(Theme::get_font_body());
    intro->SetForegroundColour(Theme::ColorTextSecondary);
    intro->Wrap(wrap_px_);
    col->Add(intro, 0, wxBOTTOM, Theme::px(this, 12));
    col->Add(caption(this, wxString::FromUTF8("Usuario")), 0, wxBOTTOM, Theme::px(this, 4));
    col->Add(ui::make_text_field(this, txt_user_, ctrl_h, -1, Theme::get_font_body()), 0, wxEXPAND | wxBOTTOM, Theme::px(this, 8));
    col->Add(caption(this, wxString::FromUTF8("Contraseña")), 0, wxBOTTOM, Theme::px(this, 4));
    col->Add(ui::make_text_field(this, txt_password_, ctrl_h, -1, Theme::get_font_body(), wxTE_PASSWORD | wxTE_PROCESS_ENTER),
             0, wxEXPAND | wxBOTTOM, Theme::px(this, 8));
    lbl_error_ = new wxStaticText(this, wxID_ANY, wxEmptyString);
    lbl_error_->SetFont(Theme::get_font_body(wxFONTWEIGHT_BOLD));
    lbl_error_->SetForegroundColour(Theme::ColorError);
    lbl_error_->SetMinSize(wxSize(wrap_px_, 2 * lbl_error_->GetTextExtent(wxT("Ag")).GetHeight() + Theme::px(this, 4)));
    col->Add(lbl_error_, 0, wxEXPAND | wxBOTTOM, Theme::px(this, 12));
    auto* buttons = new wxBoxSizer(wxHORIZONTAL);
    buttons->AddStretchSpacer(1);
    auto* btn_cancel = dialog_button(this, wxID_CANCEL, wxString::FromUTF8("Cancelar"), ctrl_h, false);
    auto* btn_ok = dialog_button(this, wxID_ANY, wxString::FromUTF8("Autorizar"), ctrl_h, true);
    buttons->Add(btn_cancel, 0, wxRIGHT, Theme::px(this, 8));
    buttons->Add(btn_ok, 0);
    col->Add(buttons, 0, wxEXPAND);

    auto* outer = new wxBoxSizer(wxVERTICAL);
    outer->Add(col, 1, wxEXPAND | wxALL, Theme::px(this, 16));
    SetSizerAndFit(outer);
    CentreOnParent();

    btn_ok->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { on_authorize(); });
    txt_password_->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent&) { on_authorize(); });
    txt_user_->SetFocus();
}

void DiscountAuthorizationDialog::on_authorize() {
    contracts::ManualDiscountRequestDto request = request_;
    request.authorizer_username = std::string(txt_user_->GetValue().Trim().Trim(false).ToUTF8().data());
    request.authorizer_password = std::string(txt_password_->GetValue().ToUTF8().data());
    txt_password_->ChangeValue(wxEmptyString);
    if (request.authorizer_username.empty() || request.authorizer_password.empty()) {
        lbl_error_->SetLabel(wxString::FromUTF8("Escriba el usuario y la contraseña."));
        lbl_error_->Wrap(wrap_px_);
        return;
    }
    auto result = cart_service_->set_manual_discount(request);
    std::fill(request.authorizer_password.begin(), request.authorizer_password.end(), '\0');
    if (result.is_success()) {
        EndModal(wxID_OK);
        return;
    }
    lbl_error_->SetLabel(from_utf8(result.error_message()));
    lbl_error_->Wrap(wrap_px_);
    Layout();
    txt_password_->SetFocus();
}

} // namespace app::frontend
