#include "src/frontend/backoffice_print_config_panel.hpp"
#include "src/frontend/confirm_action_dialog.hpp"
#include "src/frontend/theme.hpp"
#include "src/frontend/ui_helpers.hpp"
#include "app/contracts/sale_service.hpp"

#ifdef _WIN32
#include <windows.h>
#include <winspool.h>
#endif

#include <vector>
#include <string>
#include <algorithm>

namespace app::frontend {

namespace {

/// Obtiene la lista de impresoras instaladas (UTF-8). Vacía si no hay ninguna.
std::vector<std::string> enumerate_installed_printers() {
    std::vector<std::string> printers;
#ifdef _WIN32
    DWORD needed = 0, count = 0;
    EnumPrintersW(PRINTER_ENUM_LOCAL | PRINTER_ENUM_CONNECTIONS, nullptr, 2,
                  nullptr, 0, &needed, &count);
    if (needed == 0) return printers;

    std::vector<BYTE> buf(needed);
    if (!EnumPrintersW(PRINTER_ENUM_LOCAL | PRINTER_ENUM_CONNECTIONS, nullptr, 2,
                       buf.data(), needed, &needed, &count)) {
        return printers;
    }

    auto* info = reinterpret_cast<PRINTER_INFO_2W*>(buf.data());
    for (DWORD i = 0; i < count; ++i) {
        if (info[i].pPrinterName) {
            int len = WideCharToMultiByte(CP_UTF8, 0, info[i].pPrinterName, -1,
                                          nullptr, 0, nullptr, nullptr);
            if (len > 1) {
                std::string name(len - 1, 0);
                WideCharToMultiByte(CP_UTF8, 0, info[i].pPrinterName, -1,
                                    name.data(), len, nullptr, nullptr);
                printers.push_back(std::move(name));
            }
        }
    }
#endif
    return printers;
}

} // namespace

BackofficePrintConfigPanel::BackofficePrintConfigPanel(
    wxWindow* parent,
    services::ServiceRegistry services
) : wxPanel(parent, wxID_ANY), services_(std::move(services)) {
    SetBackgroundColour(Theme::ColorBackground);
    setup_ui();
    load_current_config();
}

void BackofficePrintConfigPanel::setup_ui() {
    auto* main_sizer = new wxBoxSizer(wxVERTICAL);

    auto* card = new CardPanel(this);
    card->set_card_background(Theme::ColorSurface);
    auto* card_sizer = new wxBoxSizer(wxVERTICAL);

    // Título de sección
    auto* lbl_title = new wxStaticText(card, wxID_ANY, wxT("Configuración de Impresora Térmica"));
    lbl_title->SetFont(Theme::get_font_title(wxFONTWEIGHT_BOLD));
    lbl_title->SetForegroundColour(Theme::ColorBrandDeep);
    card_sizer->Add(lbl_title, 0, wxLEFT | wxRIGHT | wxTOP, Theme::px(this, 14));

    lbl_subtitle_ = new wxStaticText(card, wxID_ANY,
        wxT("Seleccione la impresora instalada y el ancho nominal del papel para esta estación.\n")
        wxT("El sistema adaptará el formateo y la paginación al perfil elegido.\n")
        wxT("Verifique que el tamaño de papel (55 mm o 80 mm) esté configurado en el controlador de la impresora.")
    );
    lbl_subtitle_->SetFont(Theme::get_font_small());
    lbl_subtitle_->SetForegroundColour(Theme::ColorTextSecondary);
    card_sizer->Add(lbl_subtitle_, 0, wxLEFT | wxRIGHT | wxTOP | wxBOTTOM, Theme::px(this, 10));

    // Contenido dividido en 2 columnas: Opciones a la izquierda, Vista Previa a la derecha
    cols_sizer_ = new wxBoxSizer(wxHORIZONTAL);
    auto* cols_sizer = cols_sizer_;

    // Columna izquierda: Opciones de configuración
    opt_sizer_ = new wxBoxSizer(wxVERTICAL);
    auto* opt_sizer = opt_sizer_;

    // --- Selector de impresora instalada ---
    auto* lbl_printer_sel = new wxStaticText(card, wxID_ANY, wxT("Impresora instalada:"));
    lbl_printer_sel->SetFont(Theme::get_font_body(wxFONTWEIGHT_BOLD));
    lbl_printer_sel->SetForegroundColour(Theme::ColorText);
    opt_sizer->Add(lbl_printer_sel, 0, wxBOTTOM, Theme::px(this, 6));

    // Enumerar impresoras instaladas
    installed_printers_ = enumerate_installed_printers();
    wxArrayString printer_choices;
    printer_choices.Add(wxT("(Predeterminada del sistema)"));
    for (const auto& p : installed_printers_) {
        printer_choices.Add(wxString::FromUTF8(p.c_str()));
    }
    if (installed_printers_.empty()) {
        printer_choices.Add(wxT("(No se detectaron impresoras instaladas)"));
    }
    const int combo_w = Theme::px(this, 260);
    const int combo_h = Theme::px(this, Theme::is_touch() ? 48 : 36);
    choice_printer_ = new ui::TouchComboBox(card, wxID_ANY, wxSize(combo_w, combo_h), printer_choices);
    choice_printer_->SetFont(Theme::get_font_body());
    choice_printer_->SetMinSize(wxSize(combo_w, combo_h));
    choice_printer_->SetSelection(0);
    opt_sizer->Add(choice_printer_, 0, wxEXPAND | wxBOTTOM, Theme::px(this, 8));

    lbl_printer_hint_ = new wxStaticText(card, wxID_ANY,
        wxT("Seleccione la impresora térmica de este puesto. Si no aparece en la lista,\n")
        wxT("instale su controlador desde la configuración de Windows."));
    lbl_printer_hint_->SetFont(Theme::get_font_small());
    lbl_printer_hint_->SetForegroundColour(Theme::ColorTextSecondary);
    opt_sizer->Add(lbl_printer_hint_, 0, wxBOTTOM, Theme::px(this, 10));

    // --- Perfil de papel ---
    auto* lbl_profile = new wxStaticText(card, wxID_ANY, wxT("Perfil de Papel Térmico:"));
    lbl_profile->SetFont(Theme::get_font_body(wxFONTWEIGHT_BOLD));
    lbl_profile->SetForegroundColour(Theme::ColorText);
    opt_sizer->Add(lbl_profile, 0, wxBOTTOM, Theme::px(this, 6));

    wxArrayString profiles;
    profiles.Add(wxT("Perfil 80 mm (Estándar de mostrador — ~42 columnas nominales)"));
    profiles.Add(wxT("Perfil 55 mm (Térmica compacta — ~28 columnas nominales)"));
    choice_profile_ = new ui::TouchComboBox(card, wxID_ANY, wxSize(combo_w, combo_h), profiles);
    choice_profile_->SetFont(Theme::get_font_body());
    choice_profile_->SetMinSize(wxSize(combo_w, combo_h));
    choice_profile_->SetSelection(0);
    opt_sizer->Add(choice_profile_, 0, wxEXPAND | wxBOTTOM, Theme::px(this, 6));

    // Nota: sin etiqueta "Columnas efectivas" ya que es estimación nominal,
    // no una medición real del DC del controlador.
    lbl_paper_hint_ = new wxStaticText(card, wxID_ANY,
        wxT("Las columnas nominales son una estimación. La geometría real depende\n")
        wxT("del controlador y el DPI de la impresora seleccionada."));
    lbl_paper_hint_->SetFont(Theme::get_font_small());
    lbl_paper_hint_->SetForegroundColour(Theme::ColorTextSecondary);
    opt_sizer->Add(lbl_paper_hint_, 0, wxBOTTOM, Theme::px(this, 10));

    // --- Cajón de dinero opcional (T20, apagado por omisión) ---
    chk_open_drawer_ = new wxCheckBox(card, wxID_ANY, wxT("Abrir cajón al cobrar en efectivo"));
    chk_open_drawer_->SetFont(Theme::get_font_body(wxFONTWEIGHT_MEDIUM));
    chk_open_drawer_->SetMinSize(wxSize(-1, Theme::px(this, Theme::is_touch() ? 48 : 28)));
    opt_sizer->Add(chk_open_drawer_, 0, wxEXPAND | wxBOTTOM, Theme::px(this, 6));

    auto* pulse_row = new wxBoxSizer(wxHORIZONTAL);
    auto* lbl_pulse = new wxStaticText(card, wxID_ANY, wxT("Pulso ESC/POS:"));
    lbl_pulse->SetFont(Theme::get_font_small(wxFONTWEIGHT_BOLD));
    lbl_pulse->SetForegroundColour(Theme::ColorTextSecondary);
    pulse_row->Add(lbl_pulse, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, Theme::px(this, 8));

    auto* pulse_field = ui::make_text_field(
        card, txt_drawer_pulse_, Theme::is_touch() ? 48 : 34, 170, Theme::get_font_body()
    );
    txt_drawer_pulse_->SetHint(wxT("27 112 0 25 250"));
    txt_drawer_pulse_->SetValue(wxString::FromUTF8(contracts::kDefaultCashDrawerPulseCommand));
    txt_drawer_pulse_->Enable(false);
    pulse_row->Add(pulse_field, 1, wxALIGN_CENTER_VERTICAL);
    opt_sizer->Add(pulse_row, 0, wxEXPAND | wxBOTTOM, Theme::px(this, 10));

    // Botón Guardar
    const int btn_h_logical = Theme::is_touch() ? 48 : 38;
    btn_save_ = new wxButton(card, wxID_ANY, wxT("Guardar Configuración"));
    Theme::style_button_primary(btn_save_, btn_h_logical);
    Theme::setup_button_icon(btn_save_, "check_circle", wxSize(18, 18), Theme::ColorSurface);
    Theme::ensure_button_min_size(btn_save_, 220, btn_h_logical);
    opt_sizer->Add(btn_save_, 0, wxBOTTOM, Theme::px(this, 8));

    lbl_status_ = new wxStaticText(card, wxID_ANY, wxEmptyString);
    lbl_status_->SetFont(Theme::get_font_small(wxFONTWEIGHT_MEDIUM));
    lbl_status_->SetForegroundColour(Theme::ColorTextMuted);
    opt_sizer->Add(lbl_status_, 0, wxEXPAND);

    cols_sizer->Add(opt_sizer, 0, wxRIGHT, Theme::px(this, 20));

    // Columna derecha: Vista previa interactiva en vivo
    prev_box_ = new wxBoxSizer(wxVERTICAL);
    auto* prev_box = prev_box_;
    auto* lbl_prev_title = new wxStaticText(card, wxID_ANY,
        wxT("Vista Previa Estimada del Formato de Impresión:"));
    lbl_prev_title->SetFont(Theme::get_font_body(wxFONTWEIGHT_BOLD));
    lbl_prev_title->SetForegroundColour(Theme::ColorText);
    prev_box->Add(lbl_prev_title, 0, wxBOTTOM, Theme::px(this, 2));

    auto* lbl_prev_note = new wxStaticText(card, wxID_ANY,
        wxT("Estimación basada en columnas nominales del perfil."));
    lbl_prev_note->SetFont(Theme::get_font_small());
    lbl_prev_note->SetForegroundColour(Theme::ColorTextSecondary);
    prev_box->Add(lbl_prev_note, 0, wxBOTTOM, Theme::px(this, 6));

    txt_preview_ = new wxTextCtrl(card, wxID_ANY, wxEmptyString, wxDefaultPosition, Theme::px(this, wxSize(280, 240)), wxTE_MULTILINE | wxTE_READONLY);
    wxFont f_mono(9, wxFONTFAMILY_TELETYPE, wxFONTSTYLE_NORMAL, wxFONTWEIGHT_NORMAL);
    txt_preview_->SetFont(f_mono);
    txt_preview_->SetBackgroundColour(Theme::ColorSurface);
    prev_box->Add(txt_preview_, 1, wxEXPAND);

    cols_sizer->Add(prev_box, 1, wxEXPAND);

    card_sizer->Add(cols_sizer, 1, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, Theme::px(this, 14));
    card->SetSizer(card_sizer);

    main_sizer->Add(card, 1, wxEXPAND | wxALL, Theme::px(this, 10));
    SetSizer(main_sizer);

    choice_profile_->Bind(wxEVT_COMBOBOX, &BackofficePrintConfigPanel::on_profile_selected, this);
    chk_open_drawer_->Bind(wxEVT_CHECKBOX, &BackofficePrintConfigPanel::on_drawer_toggled, this);
    btn_save_->Bind(wxEVT_BUTTON, &BackofficePrintConfigPanel::on_save_clicked, this);
}

void BackofficePrintConfigPanel::set_stacked_layout(bool stacked, int wrap_width_px) {
    if (!cols_sizer_ || !opt_sizer_ || !prev_box_) {
        return;
    }
    const int eff_wrap = (wrap_width_px > Theme::px(this, 180)) ? wrap_width_px : Theme::px(this, 560);
    if (stacked == stacked_ && std::abs(eff_wrap - last_wrap_px_) <= Theme::px(this, 8)) {
        return;
    }
    const bool orient_changed = (stacked != stacked_);
    stacked_ = stacked;
    last_wrap_px_ = eff_wrap;

    auto wrap_and_size = [this](wxStaticText* lbl, const wxString& text, int max_w, bool do_wrap) {
        if (!lbl) return;
        lbl->SetMinSize(wxDefaultSize);
        lbl->SetLabel(text);
        if (do_wrap) {
            lbl->Wrap(max_w);
        }
        lbl->InvalidateBestSize();
        wxClientDC dc(lbl);
        dc.SetFont(lbl->GetFont());
        const wxSize ext = dc.GetMultiLineTextExtent(lbl->GetLabel());
        lbl->SetMinSize(wxSize(-1, ext.GetHeight() + Theme::px(this, 2)));
    };

    if (stacked_) {
        wrap_and_size(
            lbl_subtitle_,
            wxT("Seleccione la impresora instalada y el ancho nominal del papel para esta estación. ")
            wxT("El sistema adaptará el formateo y la paginación al perfil elegido. ")
            wxT("Verifique que el tamaño de papel (55 mm o 80 mm) esté configurado en el controlador de la impresora."),
            eff_wrap,
            true
        );
        wrap_and_size(
            lbl_printer_hint_,
            wxT("Seleccione la impresora térmica de este puesto. Si no aparece en la lista, ")
            wxT("instale su controlador desde la configuración de Windows."),
            eff_wrap,
            true
        );
        wrap_and_size(
            lbl_paper_hint_,
            wxT("Las columnas nominales son una estimación. La geometría real depende ")
            wxT("del controlador y el DPI de la impresora seleccionada."),
            eff_wrap,
            true
        );
    } else {
        wrap_and_size(
            lbl_subtitle_,
            wxT("Seleccione la impresora instalada y el ancho nominal del papel para esta estación.\n")
            wxT("El sistema adaptará el formateo y la paginación al perfil elegido.\n")
            wxT("Verifique que el tamaño de papel (55 mm o 80 mm) esté configurado en el controlador de la impresora."),
            eff_wrap,
            true
        );
        wrap_and_size(
            lbl_printer_hint_,
            wxT("Seleccione la impresora térmica de este puesto. Si no aparece en la lista,\n")
            wxT("instale su controlador desde la configuración de Windows."),
            eff_wrap,
            false
        );
        wrap_and_size(
            lbl_paper_hint_,
            wxT("Las columnas nominales son una estimación. La geometría real depende\n")
            wxT("del controlador y el DPI de la impresora seleccionada."),
            eff_wrap,
            false
        );
    }

    if (txt_preview_) {
        const int stacked_prev_h = Theme::is_touch() ? 92 : 108;
        txt_preview_->SetMinSize(stacked_ ? Theme::px(this, wxSize(240, stacked_prev_h)) : Theme::px(this, wxSize(280, 240)));
    }

    if (orient_changed) {
        cols_sizer_->Detach(opt_sizer_);
        cols_sizer_->Detach(prev_box_);
        cols_sizer_->SetOrientation(stacked_ ? wxVERTICAL : wxHORIZONTAL);
        if (stacked_) {
            cols_sizer_->Add(opt_sizer_, 0, wxEXPAND | wxBOTTOM, Theme::px(this, 8));
            cols_sizer_->Add(prev_box_, 1, wxEXPAND);
        } else {
            cols_sizer_->Add(opt_sizer_, 0, wxRIGHT, Theme::px(this, 20));
            cols_sizer_->Add(prev_box_, 1, wxEXPAND);
        }
    }
    if (lbl_subtitle_) {
        if (auto* card = lbl_subtitle_->GetParent()) {
            card->InvalidateBestSize();
            card->Layout();
        }
    }
    InvalidateBestSize();
    Layout();
}

void BackofficePrintConfigPanel::load_current_config() {
    if (services_.print_config_service) {
        auto res = services_.print_config_service->get_station_config();
        if (res.is_success()) {
            current_config_ = res.value();
            if (current_config_.profile == contracts::ThermalPaperProfile::Profile55mm) {
                choice_profile_->SetSelection(1);
            } else {
                choice_profile_->SetSelection(0);
            }

            // Seleccionar la impresora configurada en el choice
            if (!current_config_.printer_name.empty()) {
                wxString target = wxString::FromUTF8(current_config_.printer_name.c_str());
                int found = choice_printer_->FindString(target);
                if (found != wxNOT_FOUND) {
                    choice_printer_->SetSelection(found);
                } else {
                    // La impresora guardada no está instalada: mostrar en status
                    lbl_status_->SetLabel(wxString::Format(
                        wxT("Aviso: La impresora «%s» no está instalada en este sistema."),
                        target));
                    lbl_status_->SetForegroundColour(Theme::ColorError);
                    lbl_status_->GetParent()->Layout();
                }
            }

            if (chk_open_drawer_) {
                chk_open_drawer_->SetValue(current_config_.open_cash_drawer_on_cash);
            }
            if (txt_drawer_pulse_) {
                const std::string pulse = current_config_.cash_drawer_pulse_command.empty()
                    ? std::string(contracts::kDefaultCashDrawerPulseCommand)
                    : current_config_.cash_drawer_pulse_command;
                txt_drawer_pulse_->SetValue(wxString::FromUTF8(pulse.c_str()));
            }
        }
    }

    // Verificar permiso config.manage
    bool can_manage = services_.account_service && services_.account_service->has_permission("config.manage");
    if (!can_manage) {
        btn_save_->Enable(false);
        if (chk_open_drawer_) chk_open_drawer_->Enable(false);
        if (txt_drawer_pulse_) txt_drawer_pulse_->Enable(false);
        lbl_status_->SetLabel(wxT("Aviso: Se requiere el permiso 'config.manage' para modificar la configuración de impresión."));
        lbl_status_->SetForegroundColour(Theme::ColorError);
    } else {
        if (txt_drawer_pulse_ && chk_open_drawer_) {
            txt_drawer_pulse_->Enable(chk_open_drawer_->GetValue());
        }
        if (lbl_status_->GetLabel().IsEmpty()) {
            lbl_status_->SetLabel(wxT("Configuración lista para editar."));
            lbl_status_->SetForegroundColour(Theme::ColorTextMuted);
        }
    }

    update_preview();
}

void BackofficePrintConfigPanel::update_preview() {
    int sel = choice_profile_->GetSelection();
    int cols = (sel == 1) ? 28 : 42;
    int mm = (sel == 1) ? 55 : 80;
    (void)mm; // usado solo para referencia visual

    // Generar ticket de demostración con notas y nombres representativos
    contracts::TicketDto demo;
    demo.business_name = "Cafetería ITCH II";
    demo.folio = "V-DEMO-001";
    demo.created_at = "2026-10-14 10:30:00";
    demo.cashier_name = "Cajero Operativo";

    contracts::TicketLineItemDto item1;
    item1.product_name = "Torta Especial Gourmet de Pierna";
    item1.quantity = 2;
    item1.unit_price = contracts::Money::from_major_minor(45, 0);
    item1.subtotal = contracts::Money::from_major_minor(90, 0);
    item1.notes = "sin cebolla, con extra chipotle";
    demo.items.push_back(item1);

    contracts::TicketLineItemDto item2;
    item2.product_name = "Café de Olla Tradicional";
    item2.quantity = 1;
    item2.unit_price = contracts::Money::from_major_minor(20, 0);
    item2.subtotal = contracts::Money::from_major_minor(20, 0);
    item2.notes = "poco dulce";
    demo.items.push_back(item2);

    demo.subtotal = contracts::Money::from_major_minor(110, 0);
    demo.discount = contracts::Money::zero();
    demo.total = contracts::Money::from_major_minor(110, 0);
    demo.payment_method = contracts::PaymentMethod::Efectivo;
    demo.cash_received = contracts::Money::from_major_minor(200, 0);
    demo.change = contracts::Money::from_major_minor(90, 0);

    std::string preview_text = demo.to_formatted_text(cols);
    txt_preview_->SetValue(wxString::FromUTF8(preview_text.c_str()));
}

void BackofficePrintConfigPanel::on_profile_selected(wxCommandEvent&) {
    update_preview();
}

void BackofficePrintConfigPanel::on_drawer_toggled(wxCommandEvent&) {
    if (txt_drawer_pulse_ && chk_open_drawer_) {
        bool can_manage = services_.account_service && services_.account_service->has_permission("config.manage");
        txt_drawer_pulse_->Enable(can_manage && chk_open_drawer_->GetValue());
    }
}

void BackofficePrintConfigPanel::on_save_clicked(wxCommandEvent&) {
    if (!services_.print_config_service) {
        ConfirmActionDialog::show_notice(this, wxT("Error"), wxT("Servicio de configuración de impresión no disponible."), true);
        return;
    }

    contracts::PrinterStationConfig new_cfg;
    int sel = choice_profile_->GetSelection();
    if (sel == 1) {
        new_cfg.profile = contracts::ThermalPaperProfile::Profile55mm;
        new_cfg.nominal_width_mm = 55;
        new_cfg.characters_per_line = 28;
    } else {
        new_cfg.profile = contracts::ThermalPaperProfile::Profile80mm;
        new_cfg.nominal_width_mm = 80;
        new_cfg.characters_per_line = 42;
    }

    // Obtener nombre de impresora seleccionada
    int printer_sel = choice_printer_->GetSelection();
    if (printer_sel <= 0 || printer_sel > static_cast<int>(installed_printers_.size())) {
        // Selección predeterminada o fuera de rango: dejar vacío para usar predeterminada
        new_cfg.printer_name = "";
    } else {
        new_cfg.printer_name = installed_printers_[printer_sel - 1];
    }

    new_cfg.open_cash_drawer_on_cash = chk_open_drawer_ && chk_open_drawer_->GetValue();
    if (txt_drawer_pulse_) {
        wxString raw_pulse = txt_drawer_pulse_->GetValue();
        raw_pulse.Trim(true).Trim(false);
        new_cfg.cash_drawer_pulse_command = raw_pulse.IsEmpty()
            ? std::string(contracts::kDefaultCashDrawerPulseCommand)
            : std::string(raw_pulse.ToUTF8().data());
    } else {
        new_cfg.cash_drawer_pulse_command = contracts::kDefaultCashDrawerPulseCommand;
    }

    auto res = services_.print_config_service->set_station_config(new_cfg);
    if (res.is_success()) {
        current_config_ = new_cfg;
        wxString printer_label = new_cfg.printer_name.empty()
            ? wxT("predeterminada del sistema")
            : wxString::FromUTF8(new_cfg.printer_name.c_str());
        lbl_status_->SetLabel(wxT("¡Configuración guardada exitosamente en esta estación!"));
        lbl_status_->SetForegroundColour(Theme::ColorSuccess);
        lbl_status_->GetParent()->Layout();
        ConfirmActionDialog::show_notice(
            this,
            wxT("Configuración Guardada"),
            wxString::Format(wxT("Configuración de impresión actualizada:\n")
                             wxT("• Perfil: %d mm (%d columnas nominales)\n")
                             wxT("• Impresora: %s\n\n")
                             wxT("Los nuevos tickets y reimpresiones se adaptarán a este formato.\n")
                             wxT("Verifique que el papel configurado en el controlador coincida con el perfil elegido."),
                             new_cfg.nominal_width_mm, new_cfg.characters_per_line,
                             printer_label),
            false
        );
    } else {
        lbl_status_->SetLabel(wxString::FromUTF8(res.error_message().c_str()));
        lbl_status_->SetForegroundColour(Theme::ColorError);
        lbl_status_->GetParent()->Layout();
        ConfirmActionDialog::show_notice(
            this,
            wxT("Error al Guardar"),
            wxString::FromUTF8(res.error_message().c_str()),
            true
        );
    }
}

} // namespace app::frontend
