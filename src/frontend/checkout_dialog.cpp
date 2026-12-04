#include "src/frontend/checkout_dialog.hpp"
#include "src/frontend/confirm_action_dialog.hpp"
#include "src/frontend/theme.hpp"
#include "src/frontend/ui_helpers.hpp"
#include <wx/statline.h>
#include <cctype>
#include <cstdio>

namespace app::frontend {

namespace {

// 406 -> "4.06" (centésimas de punto porcentual, solo enteros)
wxString percent_text(std::int64_t hundredths) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%lld.%02lld", static_cast<long long>(hundredths / 100), static_cast<long long>(hundredths % 100));
    return wxString::FromUTF8(buf);
}

wxString money_text(const contracts::Money& m) { return wxString::FromUTF8(m.to_string().c_str()); }

// Parte un texto en renglones de hasta max_px píxeles (por palabras), sin depender de wxStaticText::Wrap.
wxString wrap_px(wxWindow* w, const wxFont& font, const wxString& text, int max_px) {
    wxClientDC dc(w);
    dc.SetFont(font);
    wxString out, cur;
    size_t pos = 0;
    while (pos < text.length()) {
        size_t next = text.find(wxT(' '), pos);
        wxString word = (next == wxString::npos) ? text.Mid(pos) : text.Mid(pos, next - pos);
        wxString cand = cur.IsEmpty() ? word : (cur + wxT(" ") + word);
        if (!cur.IsEmpty() && dc.GetTextExtent(cand).GetWidth() > max_px) {
            if (!out.IsEmpty()) out += wxT('\n');
            out += cur;
            cur = word;
        } else {
            cur = cand;
        }
        if (next == wxString::npos) break;
        pos = next + 1;
    }
    if (!cur.IsEmpty()) {
        if (!out.IsEmpty()) out += wxT('\n');
        out += cur;
    }
    return out;
}

} // namespace

CheckoutDialog::CheckoutDialog(
    wxWindow* parent,
    contracts::Money total,
    contracts::Money discount,
    std::shared_ptr<contracts::ISaleService> sale_service,
    std::optional<contracts::PaymentMethod> initial_method
) : wxDialog(parent, wxID_ANY, wxT("Cobro de Venta — Cafetería ITCH II"), wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE),
    total_(total),
    discount_(discount),
    sale_service_(std::move(sale_service)),
    selected_method_(initial_method.value_or(contracts::PaymentMethod::Efectivo)),
    cash_received_(total) {
    Theme::apply_app_icon(this);
    SetBackgroundColour(Theme::ColorBackground);
    const bool touch = Theme::is_touch();

    auto* outer_sizer = new wxBoxSizer(wxHORIZONTAL);
    auto* main_sizer = new wxBoxSizer(wxVERTICAL);

    // Encabezado
    auto* lbl_title = new wxStaticText(this, wxID_ANY, wxT("Confirmación de Cobro"));
    lbl_title->SetFont(Theme::get_font_title(wxFONTWEIGHT_BOLD));
    lbl_title->SetForegroundColour(Theme::ColorBrandDeep);
    main_sizer->Add(lbl_title, 0, wxALL, Theme::px(this, 16));

    // Tarjeta de Total a Cobrar
    auto* total_card = new CardPanel(this);
    total_card->set_card_background(Theme::ColorSurface);
    auto* card_sizer = new wxBoxSizer(wxVERTICAL);

    auto* lbl_total_caption = new wxStaticText(total_card, wxID_ANY, wxT("TOTAL A COBRAR"));
    lbl_total_caption->SetFont(Theme::get_font_small(wxFONTWEIGHT_BOLD));
    lbl_total_caption->SetForegroundColour(Theme::ColorTextSecondary);
    card_sizer->Add(lbl_total_caption, 0, wxLEFT | wxRIGHT | wxTOP, Theme::px(this, 14));

    lbl_total_val_ = new wxStaticText(total_card, wxID_ANY, money_text(total_));
    lbl_total_val_->SetFont(Theme::get_font_hero(wxFONTWEIGHT_BOLD));
    lbl_total_val_->SetForegroundColour(Theme::ColorSuccess);
    card_sizer->Add(lbl_total_val_, 0, wxLEFT | wxRIGHT | wxTOP, Theme::px(this, 16));

    // Desglose: productos, descuento y cargo por tarjeta (los dos últimos solo si son mayores que 0)
    breakdown_sizer_ = new wxFlexGridSizer(2, Theme::px(this, 4), Theme::px(this, 12));
    breakdown_sizer_->AddGrowableCol(0, 1);
    auto add_row = [&](wxStaticText*& caption, wxStaticText*& value, const wxString& text, const wxColour& color) {
        caption = new wxStaticText(total_card, wxID_ANY, text);
        caption->SetFont(Theme::get_font_body());
        caption->SetForegroundColour(color);
        value = new wxStaticText(total_card, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxALIGN_RIGHT);
        value->SetFont(Theme::get_font_body(wxFONTWEIGHT_BOLD));
        value->SetForegroundColour(color);
        breakdown_sizer_->Add(caption, 1, wxEXPAND | wxALIGN_CENTER_VERTICAL);
        breakdown_sizer_->Add(value, 0, wxALIGN_CENTER_VERTICAL | wxALIGN_RIGHT);
    };
    wxStaticText* lbl_products_caption = nullptr;
    add_row(lbl_products_caption, lbl_products_val_, wxT("Productos"), Theme::ColorTextSecondary);
    add_row(lbl_discount_caption_, lbl_discount_val_, wxT("Descuento aplicado"), Theme::ColorSuccess);
    add_row(lbl_tax_caption_, lbl_tax_val_, wxT("Impuesto"), Theme::ColorTextSecondary);
    add_row(lbl_surcharge_caption_, lbl_surcharge_val_, wxT("Cargo por pago con tarjeta"), Theme::ColorTextSecondary);
    card_gap_top_ = card_sizer->AddSpacer(Theme::px(this, 16));
    card_sizer->Add(breakdown_sizer_, 0, wxEXPAND | wxLEFT | wxRIGHT, Theme::px(this, 16));

    lbl_preview_error_ = new wxStaticText(total_card, wxID_ANY, wxEmptyString);
    lbl_preview_error_->SetFont(Theme::get_font_body(wxFONTWEIGHT_BOLD));
    lbl_preview_error_->SetForegroundColour(Theme::ColorError);
    card_sizer->Add(lbl_preview_error_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, Theme::px(this, 16));
    card_gap_bottom_ = card_sizer->AddSpacer(Theme::px(this, 16));

    total_card->SetSizer(card_sizer);
    main_sizer->Add(total_card, 0, wxEXPAND | wxLEFT | wxRIGHT, Theme::px(this, 16));

    main_sizer->AddSpacer(Theme::px(this, 14));

    // Tarjeta de Método y Detalle de Pago
    auto* payment_card = new CardPanel(this);
    payment_card->set_card_background(Theme::ColorSurface);
    auto* pay_card_sizer = new wxBoxSizer(wxVERTICAL);

    auto* lbl_method = new wxStaticText(payment_card, wxID_ANY, wxT("Método de pago:"));
    lbl_method->SetFont(Theme::get_font_body(wxFONTWEIGHT_MEDIUM));
    lbl_method->SetForegroundColour(Theme::ColorTextSecondary);
    pay_card_sizer->Add(lbl_method, 0, wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, Theme::px(this, 16));

    wxArrayString methods;
    methods.Add(wxT("Efectivo"));
    methods.Add(wxT("Tarjeta"));
    methods.Add(wxT("Transferencia"));
    const int combo_h_logical = touch ? 48 : 34;
    choice_method_ = new ui::TouchComboBox(payment_card, wxID_ANY, Theme::px(this, wxSize(-1, combo_h_logical)), methods);
    choice_method_->SetFont(Theme::get_font_body());
    choice_method_->SetMinSize(Theme::px(this, wxSize(-1, combo_h_logical)));
    choice_method_->SetSelection(0);
    pay_card_sizer->Add(choice_method_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, Theme::px(this, 16));

    // Sección de Efectivo (Recibido y Cambio)
    cash_details_sizer_ = new wxBoxSizer(wxVERTICAL);

    auto* lbl_received = new wxStaticText(payment_card, wxID_ANY, wxT("Monto en efectivo recibido:"));
    lbl_received->SetFont(Theme::get_font_body(wxFONTWEIGHT_MEDIUM));
    lbl_received->SetForegroundColour(Theme::ColorTextSecondary);
    cash_details_sizer_->Add(lbl_received, 0, wxBOTTOM, Theme::px(this, 4));

    auto* cash_field = ui::make_text_field(
        payment_card, txt_cash_received_, touch ? 48 : 36, -1, Theme::get_font_body());
    txt_cash_received_->ChangeValue(wxString::FromUTF8(total_.to_string().c_str()));
    cash_details_sizer_->Add(cash_field, 0, wxEXPAND | wxBOTTOM, Theme::px(this, 12));

    auto* change_row = new wxBoxSizer(wxHORIZONTAL);
    auto* lbl_change_caption = new wxStaticText(payment_card, wxID_ANY, wxT("Cambio a devolver:"));
    lbl_change_caption->SetFont(Theme::get_font_body(wxFONTWEIGHT_BOLD));
    lbl_change_caption->SetForegroundColour(Theme::ColorText);

    lbl_change_val_ = new wxStaticText(payment_card, wxID_ANY, wxT("$0.00"));
    lbl_change_val_->SetFont(Theme::get_font_subtitle(wxFONTWEIGHT_BOLD));
    lbl_change_val_->SetForegroundColour(Theme::ColorSuccess);

    change_row->Add(lbl_change_caption, 1, wxALIGN_CENTER_VERTICAL);
    change_row->Add(lbl_change_val_, 0, wxALIGN_CENTER_VERTICAL);
    cash_details_sizer_->Add(change_row, 0, wxEXPAND | wxBOTTOM, Theme::px(this, 8));

    pay_card_sizer->Add(cash_details_sizer_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, Theme::px(this, 16));
    payment_card->SetSizer(pay_card_sizer);

    main_sizer->Add(payment_card, 0, wxEXPAND | wxLEFT | wxRIGHT, Theme::px(this, 16));

    main_sizer->AddStretchSpacer(1);
    main_sizer->AddSpacer(Theme::px(this, 12));   // separación mínima entre la tarjeta de pago y los botones

    // Botones de acción
    auto* btn_sizer = new wxBoxSizer(wxHORIZONTAL);
    const int btn_h_logical = touch ? 48 : 40;
    auto* btn_cancel = new wxButton(this, wxID_CANCEL, wxT("Cancelar"));
    Theme::style_button_secondary(btn_cancel, btn_h_logical);
    Theme::ensure_button_min_size(btn_cancel, 110, btn_h_logical);

    btn_confirm_ = new wxButton(this, wxID_ANY, wxT("Confirmar Venta"));
    Theme::style_button_success(btn_confirm_, btn_h_logical);
    Theme::setup_button_icon(btn_confirm_, "check_circle", wxSize(20, 20), Theme::ColorSurface);
    Theme::ensure_button_min_size(btn_confirm_, 170, btn_h_logical);

    btn_sizer->Add(btn_cancel, 0, wxRIGHT, Theme::px(this, 12));
    btn_sizer->Add(btn_confirm_, 1);
    main_sizer->Add(btn_sizer, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, Theme::px(this, 16));

    if (touch) {
        main_sizer->SetMinSize(Theme::px(this, wxSize(452, 564)));   // mismo tamaño con cualquier método de pago
        outer_sizer->Add(main_sizer, 1, wxEXPAND);

        keypad_ = new ui::NumericKeypad(this, true, false);
        keypad_->set_target_field(txt_cash_received_, false);
        // Columna derecha de tamaño fijo (el del teclado): Efectivo muestra el teclado; Tarjeta y Transferencia, el aviso.
        right_col_ = new wxBoxSizer(wxVERTICAL);
        right_col_->Add(keypad_, 0, wxALIGN_CENTER_VERTICAL | wxALIGN_CENTER_HORIZONTAL);
        pay_info_card_ = new CardPanel(this);
        pay_info_card_->set_card_background(Theme::ColorSurface);
        auto* info_sizer = new wxBoxSizer(wxVERTICAL);
        lbl_pay_info_title_ = new wxStaticText(pay_info_card_, wxID_ANY, wxEmptyString);
        lbl_pay_info_title_->SetFont(Theme::get_font_subtitle(wxFONTWEIGHT_BOLD));
        lbl_pay_info_title_->SetForegroundColour(Theme::ColorBrandDeep);
        info_sizer->AddStretchSpacer(1);
        info_sizer->Add(lbl_pay_info_title_, 0, wxLEFT | wxRIGHT | wxTOP, Theme::px(this, 16));
        lbl_pay_info_text_ = new wxStaticText(pay_info_card_, wxID_ANY, wxEmptyString);
        lbl_pay_info_text_->SetFont(Theme::get_font_body());
        lbl_pay_info_text_->SetForegroundColour(Theme::ColorText);
        info_sizer->Add(lbl_pay_info_text_, 0, wxLEFT | wxRIGHT | wxTOP, Theme::px(this, 12));
        info_sizer->AddStretchSpacer(1);
        info_sizer->AddSpacer(Theme::px(this, 16));   // el aviso queda centrado en la tarjeta
        pay_info_card_->SetSizer(info_sizer);
        right_col_->Add(pay_info_card_, 1, wxEXPAND);
        pay_info_card_->Hide();
        outer_sizer->Add(right_col_, 0, wxEXPAND | wxRIGHT | wxTOP | wxBOTTOM, Theme::px(this, 16));
        SetSizerAndFit(outer_sizer);
        // El tamaño real del teclado se conoce tras el ajuste: la columna conserva ese tamaño con cualquier método
        const wxSize kp = keypad_->GetSize();
        right_col_->SetMinSize(kp);
        pay_info_wrap_px_ = std::max(Theme::px(this, 160), kp.GetWidth() - Theme::px(this, 32));
    } else {
        main_sizer->SetMinSize(Theme::px(this, wxSize(440, 520)));
        outer_sizer->Add(main_sizer, 1, wxEXPAND);
        SetSizerAndFit(outer_sizer);
    }
    Center();

    // Eventos
    choice_method_->Bind(wxEVT_COMBOBOX, &CheckoutDialog::on_payment_method_changed, this);
    txt_cash_received_->Bind(wxEVT_TEXT, &CheckoutDialog::on_cash_received_text_changed, this);
    btn_confirm_->Bind(wxEVT_BUTTON, &CheckoutDialog::on_confirm, this);

    // T19: aplicar el método inicial elegido (pago directo o por omisión Efectivo).
    int initial_sel = 0;
    if (selected_method_ == contracts::PaymentMethod::Tarjeta) {
        initial_sel = 1;
    } else if (selected_method_ == contracts::PaymentMethod::Transferencia) {
        initial_sel = 2;
    }
    choice_method_->SetSelection(initial_sel);
    const bool is_cash = (selected_method_ == contracts::PaymentMethod::Efectivo);
    cash_details_sizer_->ShowItems(is_cash);
    if (keypad_) {
        keypad_->Show(is_cash);
        if (pay_info_card_) pay_info_card_->Show(!is_cash);
    }

    refresh_preview();

    if (is_cash && txt_cash_received_) {
        txt_cash_received_->SetFocus();
        txt_cash_received_->SelectAll();
    }
}

// Total a cobrar con el método elegido: lo calcula el servicio (la interfaz no calcula dinero).
void CheckoutDialog::refresh_preview() {
    preview_ok_ = false;
    std::string error;
    if (!sale_service_) {
        error = "No se puede cobrar: el servicio de ventas no está disponible.";
    } else {
        auto r = sale_service_->preview_checkout(selected_method_);
        if (r.is_success()) {
            preview_ = r.value();
            preview_ok_ = true;
        } else {
            error = r.error_message();
        }
    }
    if (preview_ok_) {
        total_ = preview_.charged_total;
        discount_ = preview_.discount;
        lbl_total_val_->SetLabel(money_text(total_));
        // B25: con precios sin impuesto, «Productos» es el importe antes de impuesto y el impuesto va en su renglón.
        const bool tax_added = preview_.price_mode == contracts::PriceTaxMode::Added && preview_.added_tax.cents() > 0;
        lbl_products_val_->SetLabel(money_text(tax_added ? preview_.products_net : preview_.products_total));
        lbl_tax_val_->SetLabel(money_text(preview_.added_tax));
        // B21: un solo renglón de descuentos (promociones y autorizado) para no cambiar la altura del diálogo.
        const contracts::Money all_discounts = preview_.discount + preview_.manual_discount;
        lbl_discount_val_->SetLabel(wxT("-") + money_text(all_discounts));
        if (preview_.manual_discount.cents() <= 0) {
            lbl_discount_caption_->SetLabel(wxT("Descuento aplicado"));
        } else if (preview_.discount.cents() <= 0) {
            lbl_discount_caption_->SetLabel(wxString::FromUTF8("Descuento autorizado"));
        } else {
            lbl_discount_caption_->SetLabel(wxString::Format(wxString::FromUTF8("Descuentos (autorizado %s)"),
                                                             money_text(preview_.manual_discount)));
        }
        lbl_surcharge_caption_->SetLabel(wxString::Format(wxT("Cargo por pago con tarjeta (%s %% + %s)"),
                                                          percent_text(preview_.percent_hundredths), money_text(preview_.fixed)));
        lbl_surcharge_val_->SetLabel(money_text(preview_.card_surcharge));
        // B21: con un total de $0.00 no se cobra el cargo por tarjeta, y se dice en el desglose.
        if (selected_method_ == contracts::PaymentMethod::Tarjeta && preview_.products_total.cents() == 0 &&
            (preview_.percent_hundredths > 0 || preview_.fixed.cents() > 0)) {
            lbl_surcharge_caption_->SetLabel(wxString::FromUTF8("Sin cargo por tarjeta: el total es $0.00"));
        }
        lbl_preview_error_->SetLabel(wxEmptyString);
    } else {
        lbl_preview_error_->SetLabel(wxString::FromUTF8(error.c_str()));
    }
    const bool show_discount = preview_ok_ && (preview_.discount.cents() > 0 || preview_.manual_discount.cents() > 0);
    const bool free_card = preview_ok_ && selected_method_ == contracts::PaymentMethod::Tarjeta &&
                           preview_.products_total.cents() == 0 && (preview_.percent_hundredths > 0 || preview_.fixed.cents() > 0);
    const bool show_surcharge = preview_ok_ && (preview_.card_surcharge.cents() > 0 || free_card);
    const bool show_tax = preview_ok_ && preview_.price_mode == contracts::PriceTaxMode::Added && preview_.added_tax.cents() > 0;
    // En Táctil la ventana ya ocupa casi todo el alto permitido (600): con el renglón del impuesto se recortan los espacios
    // sobre y bajo el desglose para que no crezca.
    const int gap = Theme::px(this, show_tax && Theme::is_touch() ? 8 : 16);
    card_gap_top_->SetMinSize(wxSize(0, gap));
    card_gap_bottom_->SetMinSize(wxSize(0, gap));
    lbl_tax_caption_->Show(show_tax);
    lbl_tax_val_->Show(show_tax);
    lbl_discount_caption_->Show(show_discount);
    lbl_discount_val_->Show(show_discount);
    lbl_surcharge_caption_->Show(show_surcharge);
    lbl_surcharge_val_->Show(show_surcharge);
    lbl_preview_error_->Show(!preview_ok_);
    // Un texto largo se parte en varias líneas dentro de la tarjeta (nada se corta)
    const int wrap_w = Theme::px(this, touch_wrap_width_);
    lbl_preview_error_->Wrap(wrap_w);
    lbl_surcharge_caption_->Wrap(wrap_w - Theme::px(this, 110));
    update_cash_calculations();
    update_confirm_label();
    update_pay_info();
    relayout();
}

// Aviso de la columna derecha en Táctil con Tarjeta o Transferencia (el cobro real se hace por Mercado Pago).
void CheckoutDialog::update_pay_info() {
    if (!pay_info_card_ || !lbl_pay_info_title_ || !lbl_pay_info_text_) return;
    const bool card = selected_method_ == contracts::PaymentMethod::Tarjeta;
    const wxString total = preview_ok_ ? money_text(total_) : wxString(wxT("el total"));
    lbl_pay_info_title_->SetLabel(card ? wxT("Pago con tarjeta") : wxT("Pago por transferencia"));
    lbl_pay_info_text_->SetLabel(card
        ? wxString::Format(wxT("Cobre %s con la terminal de Mercado Pago. Cuando el cliente haya pagado, confirme la venta. "
                               "El programa solo registra el método de pago."), total)
        : wxString::Format(wxT("Espere la transferencia de %s por Mercado Pago. Cuando llegue, confirme la venta. "
                               "El programa solo registra el método de pago."), total));
    // Parte el texto con medidas reales y fija el ancho del renglón más largo (la columna nunca se ensancha)
    for (wxStaticText* lbl : {lbl_pay_info_title_, lbl_pay_info_text_}) {
        const wxString wrapped = wrap_px(lbl, lbl->GetFont(), lbl->GetLabel(), pay_info_wrap_px_);
        lbl->SetMinSize(wxDefaultSize);
        lbl->SetLabel(wrapped);
        wxClientDC dc(lbl);
        dc.SetFont(lbl->GetFont());
        const wxSize ext = dc.GetMultiLineTextExtent(wrapped);
        lbl->SetMinSize(wxSize(ext.GetWidth() + Theme::px(this, 2), ext.GetHeight() + Theme::px(this, 2)));
        lbl->SetMaxSize(wxSize(pay_info_wrap_px_, -1));
    }
}

void CheckoutDialog::update_confirm_label() {
    if (!btn_confirm_) return;
    if (preview_ok_ && selected_method_ == contracts::PaymentMethod::Tarjeta) {
        btn_confirm_->SetLabel(wxString::Format(wxT("Confirmar Venta — %s"), money_text(total_)));
    } else {
        btn_confirm_->SetLabel(wxT("Confirmar Venta"));
    }
    if (!preview_ok_) btn_confirm_->Enable(false);
}

void CheckoutDialog::relayout() {
    if (!GetSizer()) return;
    Layout();
    GetSizer()->SetSizeHints(this);
    Fit();
    Layout();
}

void CheckoutDialog::on_payment_method_changed(wxCommandEvent&) {
    int sel = choice_method_->GetSelection();
    if (sel == 0) {
        selected_method_ = contracts::PaymentMethod::Efectivo;
        cash_details_sizer_->ShowItems(true);
    } else if (sel == 1) {
        selected_method_ = contracts::PaymentMethod::Tarjeta;
        cash_details_sizer_->ShowItems(false);
    } else {
        selected_method_ = contracts::PaymentMethod::Transferencia;
        cash_details_sizer_->ShowItems(false);
    }
    if (keypad_) {
        keypad_->Show(sel == 0);
        if (pay_info_card_) pay_info_card_->Show(sel != 0);
    }
    if (sel == 0 && preview_ok_) txt_cash_received_->ChangeValue(money_text(preview_.products_total));
    refresh_preview();
}

void CheckoutDialog::on_cash_received_text_changed(wxCommandEvent&) {
    update_cash_calculations();
}

void CheckoutDialog::update_cash_calculations() {
    if (selected_method_ != contracts::PaymentMethod::Efectivo) {
        cash_received_ = total_;
        change_ = contracts::Money::zero();
        cash_is_valid_ = true;
        if (btn_confirm_) {
            btn_confirm_->Enable(preview_ok_);
        }
        return;
    }

    wxString str = txt_cash_received_->GetValue().Trim().Trim(false);
    std::string s = std::string(str.ToUTF8());
    if (s.empty()) {
        cash_received_ = contracts::Money::zero();
        change_ = contracts::Money::zero();
        cash_is_valid_ = false;
        lbl_change_val_->SetLabel(wxT("$0.00"));
        lbl_change_val_->SetForegroundColour(Theme::ColorError);
        if (btn_confirm_) {
            btn_confirm_->Enable(false);
        }
        return;
    }

    auto parse_res = contracts::Money::try_parse(s, false);
    if (!parse_res.is_success()) {
        cash_received_ = contracts::Money::zero();
        change_ = contracts::Money::zero();
        cash_is_valid_ = false;
        lbl_change_val_->SetLabel(wxString::FromUTF8(parse_res.error_message().c_str()));
        lbl_change_val_->SetForegroundColour(Theme::ColorError);
        if (btn_confirm_) {
            btn_confirm_->Enable(false);
        }
        return;
    }

    cash_received_ = parse_res.value();
    if (cash_received_ >= total_) {
        cash_is_valid_ = true;
        change_ = cash_received_ - total_;
        lbl_change_val_->SetLabel(wxString::FromUTF8(change_.to_string().c_str()));
        lbl_change_val_->SetForegroundColour(Theme::ColorSuccess);
        if (btn_confirm_) {
            btn_confirm_->Enable(preview_ok_);
        }
    } else {
        cash_is_valid_ = false;
        change_ = contracts::Money::zero();
        lbl_change_val_->SetLabel(wxT("Importe insuficiente"));
        lbl_change_val_->SetForegroundColour(Theme::ColorError);
        if (btn_confirm_) {
            btn_confirm_->Enable(false);
        }
    }
}

void CheckoutDialog::on_confirm(wxCommandEvent&) {
    if (!preview_ok_) return;   // sin vista previa del servicio no se cobra
    if (selected_method_ == contracts::PaymentMethod::Efectivo) {
        update_cash_calculations();
        if (!cash_is_valid_ || cash_received_ < total_) {
            ConfirmActionDialog::show_notice(
                this,
                wxT("Importe Inválido o Insuficiente"),
                wxT("El monto en efectivo recibido es inválido o menor al total de la cuenta."),
                true
            );
            txt_cash_received_->SetFocus();
            return;
        }
    }
    EndModal(wxID_OK);
}

} // namespace app::frontend
