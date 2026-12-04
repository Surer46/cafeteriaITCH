#include "src/frontend/fiscal_settings_dialog.hpp"
#include "src/frontend/confirm_action_dialog.hpp"
#include "src/frontend/numeric_keypad.hpp"

namespace app::frontend {

namespace {

wxString from_utf8(const std::string& s) { return wxString::FromUTF8(s.c_str()); }
std::string to_utf8(const wxString& s) { return std::string(s.ToUTF8().data()); }
std::string value_of(const wxTextCtrl* t) { return to_utf8(t->GetValue()); }

constexpr int kDialogWidth = 760;

int field_height() { return Theme::is_touch() ? 48 : 34; }

// Etiqueta sobre un campo de texto.
wxSizer* labeled(wxWindow* page, const wxString& label, wxTextCtrl*& out, int max_length) {
    auto* box = new wxBoxSizer(wxVERTICAL);
    box->Add(ui::dialog_caption(page, label), 0, wxBOTTOM, Theme::px(page, 4));
    box->Add(ui::make_text_field(page, out, field_height(), -1, Theme::get_font_body()), 0, wxEXPAND);
    // El campo cuenta en unidades UTF-16 y un carácter puede ocupar dos: el límite en caracteres lo aplica el servicio.
    out->SetMaxLength(static_cast<unsigned long>(2 * max_length));
    return box;
}

wxListCtrl* make_list(wxWindow* page, const std::vector<std::pair<wxString, int>>& columns, int height_logical) {
    auto* list = new wxListCtrl(page, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxLC_REPORT | wxLC_SINGLE_SEL);
    list->SetFont(Theme::get_font_body());
    if (Theme::is_touch()) ui::apply_touch_row_height(list);
    for (std::size_t i = 0; i < columns.size(); ++i) {
        list->InsertColumn(static_cast<long>(i), columns[i].first, wxLIST_FORMAT_LEFT, Theme::px(page, columns[i].second));
    }
    list->SetMinSize(Theme::px(page, wxSize(-1, height_logical)));
    return list;
}

} // namespace

FiscalSettingsDialog::FiscalSettingsDialog(wxWindow* parent, std::shared_ptr<contracts::ITaxService> tax_service)
    : wxDialog(parent, wxID_ANY, wxString::FromUTF8("Datos fiscales e impuestos")), tax_service_(std::move(tax_service)) {
    Theme::apply_app_icon(this);
    SetBackgroundColour(Theme::ColorSurface);
    const bool touch = Theme::is_touch();
    const int btn_h = touch ? 48 : 34;

    auto* root = new wxBoxSizer(wxVERTICAL);
    auto* tab_row = new wxBoxSizer(wxHORIZONTAL);
    const wxString names[4] = {wxT("Negocio"), wxT("Impuestos"), wxString::FromUTF8("Por categoría"), wxT("Precios")};
    for (int i = 0; i < 4; ++i) {
        tabs_[i] = ui::dialog_action(this, names[i], btn_h, i == 0);
        tabs_[i]->Bind(wxEVT_BUTTON, [this, i](wxCommandEvent&) { show_page(i); });
        tab_row->Add(tabs_[i], 0, wxRIGHT, Theme::px(this, 8));
    }
    tab_row->AddStretchSpacer(1);
    tab_row->Add(ui::dialog_action(this, wxT("Cerrar"), btn_h, false, wxID_CANCEL), 0);
    root->Add(tab_row, 0, wxEXPAND | wxALL, Theme::px(this, 12));

    pages_[0] = build_business_page(this);
    pages_[1] = build_taxes_page(this);
    pages_[2] = build_categories_page(this);
    pages_[3] = build_prices_page(this);
    for (auto* page : pages_) root->Add(page, 1, wxEXPAND | wxLEFT | wxRIGHT, Theme::px(this, 12));

    lbl_message_ = new wxStaticText(this, wxID_ANY, wxEmptyString);
    lbl_message_->SetFont(Theme::get_font_body(wxFONTWEIGHT_BOLD));
    lbl_message_->SetMinSize(wxSize(Theme::px(this, kDialogWidth - 24), 2 * lbl_message_->GetTextExtent(wxT("Ag")).GetHeight() + Theme::px(this, 4)));
    root->Add(lbl_message_, 0, wxEXPAND | wxALL, Theme::px(this, 12));
    SetSizer(root);
    SetClientSize(Theme::px(this, wxSize(kDialogWidth, touch ? 548 : 500)));

    load_business();
    reload_taxes("");
    reload_categories("");
    load_prices();
    show_page(0);
    CentreOnParent();
}

wxPanel* FiscalSettingsDialog::build_business_page(wxWindow* parent) {
    auto* page = new wxPanel(parent, wxID_ANY);
    page->SetBackgroundColour(Theme::ColorSurface);
    auto* s = new wxBoxSizer(wxVERTICAL);
    const int gap = Theme::px(page, Theme::is_touch() ? 8 : 10);
    auto* first = new wxBoxSizer(wxHORIZONTAL);
    first->Add(labeled(page, wxT("Nombre del identificador (RFC, NIF...)"), txt_label_, 20), 1, wxRIGHT, Theme::px(page, 12));
    first->Add(labeled(page, wxT("Identificador"), txt_id_, 30), 1);
    s->Add(first, 0, wxEXPAND | wxBOTTOM, gap);
    s->Add(labeled(page, wxString::FromUTF8("Razón social"), txt_legal_, 150), 0, wxEXPAND | wxBOTTOM, gap);
    s->Add(labeled(page, wxString::FromUTF8("Régimen o categoría fiscal (opcional)"), txt_regime_, 100), 0, wxEXPAND | wxBOTTOM, gap);
    auto* last = new wxBoxSizer(wxHORIZONTAL);
    last->Add(labeled(page, wxString::FromUTF8("Dirección (opcional)"), txt_address_, 200), 3, wxRIGHT, Theme::px(page, 12));
    last->Add(labeled(page, wxString::FromUTF8("Código postal"), txt_postal_, 12), 1);
    s->Add(last, 0, wxEXPAND | wxBOTTOM, gap);
    auto* save = ui::dialog_action(page, wxT("Guardar datos fiscales"), Theme::is_touch() ? 48 : 36, true);
    save->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { save_business(); });
    s->Add(save, 0);
    page->SetSizer(s);
    return page;
}

wxPanel* FiscalSettingsDialog::build_taxes_page(wxWindow* parent) {
    const bool touch = Theme::is_touch();
    const int btn_h = touch ? 48 : 34;
    auto* page = new wxPanel(parent, wxID_ANY);
    page->SetBackgroundColour(Theme::ColorSurface);
    auto* s = new wxBoxSizer(wxVERTICAL);
    list_taxes_ = make_list(page, {{wxT("Impuesto"), 360}, {wxT("Tasa"), 140}, {wxT("Estado"), 150}}, touch ? 118 : 130);
    s->Add(list_taxes_, 1, wxEXPAND | wxBOTTOM, Theme::px(page, 8));
    auto* form = new wxBoxSizer(wxHORIZONTAL);
    form->Add(labeled(page, wxT("Nombre"), txt_tax_name_, 30), 3, wxRIGHT, Theme::px(page, 12));
    form->Add(labeled(page, wxT("Tasa (%)"), txt_tax_rate_, 7), 1, wxRIGHT, Theme::px(page, 12));
    auto* actions = new wxBoxSizer(wxHORIZONTAL);
    auto* fresh = ui::dialog_action(page, wxT("Nuevo"), btn_h, false);
    btn_tax_save_ = ui::dialog_action(page, wxT("Agregar"), btn_h, true);
    btn_tax_toggle_ = ui::dialog_action(page, wxT("Desactivar"), btn_h, false);
    actions->Add(fresh, 0, wxRIGHT, Theme::px(page, 6));
    actions->Add(btn_tax_save_, 0, wxRIGHT, Theme::px(page, 6));
    actions->Add(btn_tax_toggle_, 0);
    form->Add(actions, 0, wxALIGN_BOTTOM);
    s->Add(form, 0, wxEXPAND | wxBOTTOM, Theme::px(page, 10));

    s->Add(ui::dialog_caption(page, wxT("Cargo por pago con tarjeta")), 0, wxBOTTOM, Theme::px(page, 4));
    auto* sur = new wxBoxSizer(wxHORIZONTAL);
    auto* choice_box = new wxBoxSizer(wxVERTICAL);
    choice_box->Add(ui::dialog_caption(page, wxT("Su impuesto")), 0, wxBOTTOM, Theme::px(page, 4));
    surcharge_choice_ = ui::make_choice_field(page, field_height(), 210);
    choice_box->Add(surcharge_choice_.window, 0, wxEXPAND);
    sur->Add(choice_box, 2, wxRIGHT, Theme::px(page, 12));
    sur->Add(labeled(page, wxT("Clave de producto"), txt_surcharge_product_, 20), 1, wxRIGHT, Theme::px(page, 12));
    sur->Add(labeled(page, wxT("Clave de unidad"), txt_surcharge_unit_, 20), 1, wxRIGHT, Theme::px(page, 12));
    auto* save_sur = ui::dialog_action(page, wxT("Guardar cargo"), btn_h, false);
    sur->Add(save_sur, 0, wxALIGN_BOTTOM);
    s->Add(sur, 0, wxEXPAND);
    page->SetSizer(s);

    if (touch) {
        keypad_ = new ui::NumericKeypad(page);
        // El teclado no tapa el rótulo ni la fila del campo y sus botones.
        wxWindow* box = txt_tax_rate_->GetParent();
        keypad_->bind_field(txt_tax_rate_, box, true, box, [this, page, box]() {
            const int caption = Theme::px(page, 30);
            const wxPoint at = page->ScreenToClient(box->GetScreenPosition());
            return std::vector<wxRect>{wxRect(0, at.y - caption, page->GetClientSize().GetWidth(), box->GetSize().GetHeight() + caption)};
        });
    }
    list_taxes_->Bind(wxEVT_LIST_ITEM_SELECTED, [this](wxListEvent& e) { select_tax(e.GetIndex()); });
    fresh->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        reload_taxes("");
        show_message(wxEmptyString, false);
        txt_tax_name_->SetFocus();
    });
    btn_tax_save_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { save_tax(); });
    btn_tax_toggle_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { toggle_tax(); });
    save_sur->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { save_surcharge(); });
    return page;
}

wxPanel* FiscalSettingsDialog::build_categories_page(wxWindow* parent) {
    const bool touch = Theme::is_touch();
    auto* page = new wxPanel(parent, wxID_ANY);
    page->SetBackgroundColour(Theme::ColorSurface);
    auto* s = new wxBoxSizer(wxVERTICAL);
    auto* hint = new wxStaticText(page, wxID_ANY, wxString::FromUTF8("Los productos sin impuesto propio usan el de su categoría."));
    hint->SetFont(Theme::get_font_body());
    hint->SetForegroundColour(Theme::ColorTextSecondary);
    s->Add(hint, 0, wxBOTTOM, Theme::px(page, 8));
    list_categories_ = make_list(page, {{wxString::FromUTF8("Categoría"), 400}, {wxT("Impuesto por omisión"), 260}}, 200);
    s->Add(list_categories_, 1, wxEXPAND | wxBOTTOM, Theme::px(page, 10));
    auto* row = new wxBoxSizer(wxHORIZONTAL);
    auto* choice_box = new wxBoxSizer(wxVERTICAL);
    choice_box->Add(ui::dialog_caption(page, wxString::FromUTF8("Impuesto de la categoría elegida")), 0, wxBOTTOM, Theme::px(page, 4));
    category_choice_ = ui::make_choice_field(page, field_height(), 300);
    choice_box->Add(category_choice_.window, 0, wxEXPAND);
    row->Add(choice_box, 1, wxRIGHT, Theme::px(page, 12));
    auto* assign = ui::dialog_action(page, wxString::FromUTF8("Asignar a la categoría"), touch ? 48 : 34, true);
    row->Add(assign, 0, wxALIGN_BOTTOM);
    s->Add(row, 0, wxEXPAND);
    page->SetSizer(s);
    list_categories_->Bind(wxEVT_LIST_ITEM_SELECTED, [this](wxListEvent& e) {
        const long i = e.GetIndex();
        if (i >= 0 && i < static_cast<long>(categories_.size())) {
            fill_tax_choice(category_choice_, wxT("Sin impuesto"), categories_[static_cast<std::size_t>(i)].tax_id);
        }
    });
    assign->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { save_category(); });
    return page;
}

// B25: modo de precios de todo el negocio. El servicio calcula el ejemplo y decide si se puede cambiar (turno cerrado).
wxPanel* FiscalSettingsDialog::build_prices_page(wxWindow* parent) {
    const bool touch = Theme::is_touch();
    auto* page = new wxPanel(parent, wxID_ANY);
    page->SetBackgroundColour(Theme::ColorSurface);
    auto* s = new wxBoxSizer(wxVERTICAL);
    auto* hint = new wxStaticText(page, wxID_ANY, wxString::FromUTF8(
        "Elige cómo están escritos los precios del catálogo. Aplica a todo el negocio y solo se puede cambiar sin turno abierto."));
    hint->SetFont(Theme::get_font_body());
    hint->SetForegroundColour(Theme::ColorTextSecondary);
    hint->Wrap(Theme::px(page, kDialogWidth - 48));
    s->Add(hint, 0, wxBOTTOM, Theme::px(page, 10));
    lbl_price_current_ = new wxStaticText(page, wxID_ANY, wxEmptyString);
    lbl_price_current_->SetFont(Theme::get_font_body(wxFONTWEIGHT_BOLD));
    lbl_price_current_->SetForegroundColour(Theme::ColorText);
    s->Add(lbl_price_current_, 0, wxBOTTOM, Theme::px(page, 10));
    s->Add(ui::dialog_caption(page, wxString::FromUTF8("Modo de precios")), 0, wxBOTTOM, Theme::px(page, 4));
    price_mode_choice_ = ui::make_choice_field(page, field_height(), 460);
    price_mode_choice_.set(wxArrayString(), -1);
    wxArrayString modes;
    modes.Add(wxString::FromUTF8("Precios con el impuesto incluido (como siempre)"));
    modes.Add(wxString::FromUTF8("Precios sin impuesto: el impuesto se suma al cobrar"));
    price_mode_choice_.set(modes, 0);
    s->Add(price_mode_choice_.window, 0, wxBOTTOM, Theme::px(page, 10));
    lbl_price_example_ = new wxStaticText(page, wxID_ANY, wxEmptyString);
    lbl_price_example_->SetFont(Theme::get_font_body(wxFONTWEIGHT_BOLD));
    lbl_price_example_->SetForegroundColour(Theme::ColorText);
    s->Add(lbl_price_example_, 0, wxBOTTOM, Theme::px(page, 10));
    auto* save = ui::dialog_action(page, wxString::FromUTF8("Guardar modo de precios"), touch ? 48 : 36, true);
    s->Add(save, 0);
    page->SetSizer(s);
    // Estándar usa wxChoice y Táctil el combo de filas altas: cada uno avisa con su propio evento.
    price_mode_choice_.window->Bind(wxEVT_CHOICE, [this](wxCommandEvent&) { update_price_example(); });
    price_mode_choice_.window->Bind(wxEVT_COMBOBOX, [this](wxCommandEvent&) { update_price_example(); });
    save->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { save_prices(); });
    return page;
}

void FiscalSettingsDialog::load_prices() {
    auto res = tax_service_->get_price_tax_mode();
    if (!res.is_success()) {
        lbl_price_current_->SetLabel(from_utf8(res.error_message()));
        return;
    }
    saved_price_mode_ = res.value();
    lbl_price_current_->SetLabel(wxString::FromUTF8("Modo actual: ") + from_utf8(contracts::price_tax_mode_label(saved_price_mode_)));
    price_mode_choice_.items->SetSelection(saved_price_mode_ == contracts::PriceTaxMode::Added ? 1 : 0);
    update_price_example();
}

void FiscalSettingsDialog::update_price_example() {
    const auto target = price_mode_choice_.selected() == 1 ? contracts::PriceTaxMode::Added : contracts::PriceTaxMode::Included;
    auto res = tax_service_->preview_price_tax_mode(target);
    if (!res.is_success()) {
        lbl_price_example_->SetLabel(from_utf8(res.error_message()));
    } else if (!res.value().available) {
        lbl_price_example_->SetLabel(target == saved_price_mode_ ? wxString()
                                                                 : wxString::FromUTF8("Aún no hay un producto con impuesto para mostrar un ejemplo."));
    } else {
        const auto& ex = res.value();
        lbl_price_example_->SetLabel(wxString::FromUTF8("Ejemplo: ") + from_utf8(ex.product_name) + wxString::FromUTF8(" (") +
                                     from_utf8(ex.tax_label) + wxString::FromUTF8("): hoy se cobra ") + from_utf8(ex.before.to_string()) +
                                     wxString::FromUTF8("; después se cobraría ") + from_utf8(ex.after.to_string()) + wxT("."));
    }
    lbl_price_example_->Wrap(Theme::px(this, kDialogWidth - 48));
    lbl_price_example_->GetParent()->Layout();
    Layout();
}

void FiscalSettingsDialog::save_prices() {
    const auto target = price_mode_choice_.selected() == 1 ? contracts::PriceTaxMode::Added : contracts::PriceTaxMode::Included;
    if (target == saved_price_mode_) {
        show_message(wxString::FromUTF8("El modo de precios ya es ese. No hay nada que cambiar."), false);
        return;
    }
    wxString text = wxString::FromUTF8("Vas a cambiar a: ") + from_utf8(contracts::price_tax_mode_label(target)) + wxT(".\n\n");
    auto ex = tax_service_->preview_price_tax_mode(target);
    if (ex.is_success() && ex.value().available) {
        text += wxString::FromUTF8("Ejemplo: ") + from_utf8(ex.value().product_name) + wxString::FromUTF8(" pasaría de ") +
                from_utf8(ex.value().before.to_string()) + wxString::FromUTF8(" a ") + from_utf8(ex.value().after.to_string()) +
                wxString::FromUTF8(" al cobrar.\n\n");
    }
    text += wxString::FromUTF8("Las ventas ya hechas no cambian.");
    {
        ConfirmActionDialog confirm(this, wxString::FromUTF8("Modo de precios"), wxString::FromUTF8("¿Cambiar el modo de precios?"), text,
                                    wxString::FromUTF8("Cancelar"), wxString::FromUTF8("Cambiar"), false);
        if (confirm.ShowModal() != wxID_OK) return;
    }
    auto res = tax_service_->set_price_tax_mode(target);
    if (!res.is_success()) {
        show_message(from_utf8(res.error_message()), true);
        return;
    }
    load_prices();
    show_message(wxString::FromUTF8("Modo de precios guardado. Se usa desde la siguiente venta."), false);
}

void FiscalSettingsDialog::show_page(int index) {
    if (keypad_) keypad_->hide_keypad(false);
    const int btn_h = Theme::is_touch() ? 48 : 34;
    for (int i = 0; i < 4; ++i) {
        pages_[i]->Show(i == index);
        if (i == index) Theme::style_button_primary(tabs_[i], btn_h);
        else Theme::style_button_secondary(tabs_[i], btn_h);
        tabs_[i]->Refresh();
    }
    show_message(wxEmptyString, false);
    Layout();
}

void FiscalSettingsDialog::show_message(const wxString& text, bool is_error) {
    lbl_message_->SetForegroundColour(is_error ? Theme::ColorError : Theme::ColorSuccess);
    lbl_message_->SetLabel(text);
    if (!text.empty()) lbl_message_->Wrap(Theme::px(this, kDialogWidth - 32));
    lbl_message_->Refresh();
    Layout();
}

void FiscalSettingsDialog::load_business() {
    auto res = tax_service_->get_fiscal_data();
    if (!res.is_success()) {
        show_message(from_utf8(res.error_message()), true);
        return;
    }
    const auto& d = res.value();
    txt_label_->ChangeValue(from_utf8(d.tax_id_label));
    txt_id_->ChangeValue(from_utf8(d.tax_id));
    txt_legal_->ChangeValue(from_utf8(d.legal_name));
    txt_regime_->ChangeValue(from_utf8(d.tax_regime));
    txt_address_->ChangeValue(from_utf8(d.address));
    txt_postal_->ChangeValue(from_utf8(d.postal_code));
}

void FiscalSettingsDialog::save_business() {
    contracts::FiscalDataDto d;
    d.tax_id_label = value_of(txt_label_);
    d.tax_id = value_of(txt_id_);
    d.legal_name = value_of(txt_legal_);
    d.tax_regime = value_of(txt_regime_);
    d.address = value_of(txt_address_);
    d.postal_code = value_of(txt_postal_);
    auto res = tax_service_->set_fiscal_data(d);
    if (!res.is_success()) {
        show_message(from_utf8(res.error_message()), true);
        return;
    }
    load_business();
    auto saved = tax_service_->get_fiscal_data();
    const bool cleared = saved.is_success() && saved.value().empty();
    show_message(cleared ? wxString::FromUTF8("Datos fiscales quitados. Las ventas nuevas saldrán sin emisor.")
                         : wxString::FromUTF8("Datos fiscales guardados. Se usarán en las ventas nuevas."), false);
}

void FiscalSettingsDialog::reload_taxes(const std::string& keep_id) {
    auto res = tax_service_->list_taxes(true);
    if (!res.is_success()) {
        show_message(from_utf8(res.error_message()), true);
        return;
    }
    taxes_ = res.value();
    list_taxes_->DeleteAllItems();
    long keep = -1;
    for (std::size_t i = 0; i < taxes_.size(); ++i) {
        const long row = list_taxes_->InsertItem(static_cast<long>(i), from_utf8(taxes_[i].name));
        list_taxes_->SetItem(row, 1, from_utf8(contracts::format_tax_rate(taxes_[i].rate_bp)));
        list_taxes_->SetItem(row, 2, taxes_[i].is_active ? wxT("Activo") : wxT("Desactivado"));
        if (taxes_[i].id == keep_id) keep = row;
    }
    editing_tax_id_.clear();
    txt_tax_name_->ChangeValue(wxEmptyString);
    txt_tax_rate_->ChangeValue(wxEmptyString);
    btn_tax_save_->SetLabel(wxT("Agregar"));
    btn_tax_toggle_->SetLabel(wxT("Desactivar"));
    btn_tax_toggle_->Disable();
    if (keep >= 0) {
        list_taxes_->SetItemState(keep, wxLIST_STATE_SELECTED, wxLIST_STATE_SELECTED);
        select_tax(keep);
    }
    auto surcharge = tax_service_->get_surcharge_tax();
    if (surcharge.is_success()) {
        fill_tax_choice(surcharge_choice_, wxT("Sin impuesto"), surcharge.value().tax_id);
        txt_surcharge_product_->ChangeValue(from_utf8(surcharge.value().product_key));
        txt_surcharge_unit_->ChangeValue(from_utf8(surcharge.value().unit_key));
    }
}

void FiscalSettingsDialog::select_tax(long row) {
    if (row < 0 || row >= static_cast<long>(taxes_.size())) return;
    const auto& tax = taxes_[static_cast<std::size_t>(row)];
    editing_tax_id_ = tax.id;
    txt_tax_name_->ChangeValue(from_utf8(tax.name));
    std::string rate = contracts::format_tax_rate(tax.rate_bp);
    rate.resize(rate.size() - 2);   // sin « %»
    txt_tax_rate_->ChangeValue(from_utf8(rate));
    btn_tax_save_->SetLabel(wxT("Guardar"));
    btn_tax_toggle_->SetLabel(tax.is_active ? wxT("Desactivar") : wxT("Activar"));
    btn_tax_toggle_->Enable();
}

void FiscalSettingsDialog::save_tax() {
    if (keypad_) keypad_->hide_keypad(false);
    std::int64_t rate = 0;
    if (!contracts::parse_tax_rate(value_of(txt_tax_rate_), rate)) {
        show_message(wxString::FromUTF8("Escriba la tasa entre 0 y 100, con hasta dos decimales (por ejemplo 16 u 8.25)."), true);
        return;
    }
    const std::string name = value_of(txt_tax_name_);
    if (editing_tax_id_.empty()) {
        auto res = tax_service_->create_tax(name, rate);
        if (!res.is_success()) {
            show_message(from_utf8(res.error_message()), true);
            return;
        }
        reload_taxes("");
        reload_categories("");
        show_message(wxString::FromUTF8("Impuesto agregado."), false);
        return;
    }
    // Cambiar la tasa de un impuesto en uso se permite, pero se advierte antes de guardar.
    std::int64_t old_rate = rate;
    for (const auto& t : taxes_) {
        if (t.id == editing_tax_id_) old_rate = t.rate_bp;
    }
    if (old_rate != rate) {
        auto usage = tax_service_->get_tax_usage(editing_tax_id_);
        if (usage.is_success() && usage.value().in_use()) {
            const auto& u = usage.value();
            wxString where = wxString::Format(wxString::FromUTF8("Productos: %lld · Categorías: %lld · Combos: %lld"),
                                              static_cast<long long>(u.products), static_cast<long long>(u.categories),
                                              static_cast<long long>(u.combos));
            if (u.card_surcharge) where += wxString::FromUTF8(" · Cargo por tarjeta");
            ConfirmActionDialog ask(
                this,
                wxString::FromUTF8("Cambiar la tasa"),
                wxString::FromUTF8("Cambiar la tasa"),
                wxString::FromUTF8("Este impuesto está en uso.\n") + where +
                    wxString::FromUTF8("\n\nLa tasa nueva solo se aplicará a las ventas futuras; las ya hechas no cambian.\n¿Guardar?"),
                wxT("Cancelar"),
                wxT("Guardar"),
                true,
                wxEmptyString,
                wxEmptyString,
                wxEmptyString,
                false
            );
            if (ask.ShowModal() != wxID_OK) return;
        }
    }
    const std::string id = editing_tax_id_;
    auto res = tax_service_->update_tax(id, name, rate);
    if (!res.is_success()) {
        show_message(from_utf8(res.error_message()), true);
        return;
    }
    reload_taxes(id);
    reload_categories("");
    show_message(wxString::FromUTF8("Impuesto guardado. Solo afecta a las ventas nuevas."), false);
}

void FiscalSettingsDialog::toggle_tax() {
    if (editing_tax_id_.empty()) return;
    const std::string id = editing_tax_id_;
    bool active = true;
    for (const auto& t : taxes_) {
        if (t.id == id) active = t.is_active;
    }
    auto res = tax_service_->set_tax_active(id, !active);
    if (!res.is_success()) {
        show_message(from_utf8(res.error_message()), true);
        return;
    }
    reload_taxes(id);
    reload_categories("");
    show_message(active ? wxString::FromUTF8("Impuesto desactivado.") : wxString::FromUTF8("Impuesto activado."), false);
}

void FiscalSettingsDialog::fill_tax_choice(ui::ChoiceField& field, const wxString& none_label, const std::string& selected_id) {
    wxArrayString choices;
    choices.Add(none_label);
    active_tax_ids_.clear();
    int selected = 0;
    for (const auto& t : taxes_) {
        if (!t.is_active) continue;
        active_tax_ids_.push_back(t.id);
        choices.Add(from_utf8(contracts::tax_label(t.name, t.rate_bp)));
        if (t.id == selected_id) selected = static_cast<int>(active_tax_ids_.size());
    }
    field.set(choices, selected);
}

std::string FiscalSettingsDialog::chosen_tax_id(const ui::ChoiceField& field) const {
    const int sel = field.selected();
    if (sel <= 0 || sel > static_cast<int>(active_tax_ids_.size())) return "";
    return active_tax_ids_[static_cast<std::size_t>(sel - 1)];
}

void FiscalSettingsDialog::save_surcharge() {
    contracts::SurchargeTaxDto d;
    d.tax_id = chosen_tax_id(surcharge_choice_);
    d.product_key = value_of(txt_surcharge_product_);
    d.unit_key = value_of(txt_surcharge_unit_);
    auto res = tax_service_->set_surcharge_tax(d);
    if (!res.is_success()) {
        show_message(from_utf8(res.error_message()), true);
        return;
    }
    show_message(wxString::FromUTF8("Impuesto y claves del cargo por tarjeta guardados."), false);
}

void FiscalSettingsDialog::reload_categories(const std::string& keep_category) {
    auto res = tax_service_->list_category_taxes();
    if (!res.is_success()) {
        show_message(from_utf8(res.error_message()), true);
        return;
    }
    categories_ = res.value();
    list_categories_->DeleteAllItems();
    long keep = -1;
    std::string keep_tax;
    for (std::size_t i = 0; i < categories_.size(); ++i) {
        wxString label = wxT("Sin impuesto");
        for (const auto& t : taxes_) {
            if (t.id == categories_[i].tax_id) label = from_utf8(contracts::tax_label(t.name, t.rate_bp));
        }
        const long row = list_categories_->InsertItem(static_cast<long>(i), from_utf8(categories_[i].category));
        list_categories_->SetItem(row, 1, label);
        if (categories_[i].category == keep_category) {
            keep = row;
            keep_tax = categories_[i].tax_id;
        }
    }
    fill_tax_choice(category_choice_, wxT("Sin impuesto"), keep_tax);
    if (keep >= 0) list_categories_->SetItemState(keep, wxLIST_STATE_SELECTED, wxLIST_STATE_SELECTED);
}

void FiscalSettingsDialog::save_category() {
    const long sel = list_categories_->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
    if (sel < 0 || sel >= static_cast<long>(categories_.size())) {
        show_message(wxString::FromUTF8("Elija una categoría de la lista."), true);
        return;
    }
    const std::string category = categories_[static_cast<std::size_t>(sel)].category;
    auto res = tax_service_->set_category_tax(category, chosen_tax_id(category_choice_));
    if (!res.is_success()) {
        show_message(from_utf8(res.error_message()), true);
        return;
    }
    reload_categories(category);
    show_message(wxString::FromUTF8("Categoría actualizada."), false);
}

} // namespace app::frontend
