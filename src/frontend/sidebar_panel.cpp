#include "src/frontend/sidebar_panel.hpp"
#include "src/frontend/theme.hpp"
#include "src/frontend/ui_helpers.hpp"
#include <algorithm>

namespace app::frontend {

SidebarPanel::SidebarPanel(wxWindow* parent, OnSectionChangedCallback callback)
    : wxPanel(parent, wxID_ANY), callback_(std::move(callback)) {
    SetBackgroundColour(Theme::ColorBrandDeep);

    sizer_ = new wxBoxSizer(wxVERTICAL);
    const bool touch = Theme::is_touch();
    top_spacer_ = touch ? sizer_->AddStretchSpacer(1) : sizer_->AddSpacer(Theme::px(this, 14));
    const int btn_h = Theme::px(this, touch ? 80 : 46);
    const int btn_w = Theme::px(this, touch ? 92 : 190);

    auto make_btn = [this, btn_h, btn_w](const wxString& label) {
        auto* btn = new wxButton(this, wxID_ANY, label, wxDefaultPosition, wxSize(btn_w, btn_h),
                                 Theme::is_touch() ? wxBU_EXACTFIT : 0);
        btn->SetFont(Theme::get_font_body(wxFONTWEIGHT_MEDIUM));
        return btn;
    };

    btn_pos_ = make_btn(touch ? wxT("Punto de\nVenta") : wxT("Punto de Venta"));
    btn_inventory_ = make_btn(wxT("Inventario"));
    btn_cash_ = make_btn(touch ? wxT("Caja y\nReportes") : wxT("Caja y Reportes"));
    btn_backoffice_ = make_btn(wxT("BackOffice"));

    btn_pos_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { on_button_click(SectionId::PointOfSale); });
    btn_inventory_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { on_button_click(SectionId::Inventory); });
    btn_cash_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { on_button_click(SectionId::CashAndReports); });
    btn_backoffice_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { on_button_click(SectionId::BackOffice); });

    const int pad = touch ? Theme::px(this, 6) : Theme::get_spacing_sm(this);
    sizer_->Add(btn_pos_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, pad);
    sizer_->Add(btn_inventory_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, pad);
    sizer_->Add(btn_cash_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, pad);
    sizer_->Add(btn_backoffice_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, pad);

    sizer_->AddStretchSpacer(1);

    SetSizer(sizer_);
    update_button_styles();
}

void SidebarPanel::on_button_click(SectionId section) {
    current_section_ = section;
    update_button_styles();
    if (callback_) {
        callback_(section);
    }
}

void SidebarPanel::set_active_section(SectionId section) {
    current_section_ = section;
    update_button_styles();
}

void SidebarPanel::refresh_profile() {
    update_button_styles();
    Layout();
}

void SidebarPanel::update_button_styles() {
    const bool touch = Theme::is_touch();

    if (top_spacer_) {
        top_spacer_->SetProportion(touch ? 1 : 0);
        top_spacer_->AssignSpacer(touch ? wxSize(0, 0) : wxSize(0, Theme::px(this, 14)));
    }

    if (touch) {
        auto apply_tile = [](wxButton* btn, const wxString& label, const std::string& icon_name, bool active) {
            if (!btn) return;
            ui::style_tile_button(
                btn,
                label,
                icon_name,
                active ? ui::TileTone::SidebarActive : ui::TileTone::SidebarInactive,
                84,
                80,
                24,
                16,
                Theme::get_font_small(active ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_MEDIUM)
            );
        };

        apply_tile(btn_pos_, wxT("Punto de\nVenta"), "point_of_sale", current_section_ == SectionId::PointOfSale);
        apply_tile(btn_inventory_, wxT("Inventario"), "inventory_2", current_section_ == SectionId::Inventory);
        apply_tile(btn_cash_, wxT("Caja y\nReportes"), "account_balance_wallet", current_section_ == SectionId::CashAndReports);
        apply_tile(btn_backoffice_, wxT("BackOffice"), "manage_accounts", current_section_ == SectionId::BackOffice);

        // Ancho uniforme calculado a partir de la medición real de las 4 etiquetas (sin clamp que corte).
        int uniform_w = Theme::px(this, 84);
        int uniform_h = Theme::px(this, 80);
        for (auto* btn : {btn_pos_, btn_inventory_, btn_cash_, btn_backoffice_}) {
            if (btn) {
                const wxSize ms = btn->GetMinSize();
                uniform_w = std::max(uniform_w, ms.GetWidth());
                uniform_h = std::max(uniform_h, ms.GetHeight());
            }
        }
        const int pad = Theme::px(this, 6);
        const wxSize sz(uniform_w, uniform_h);
        for (auto* btn : {btn_pos_, btn_inventory_, btn_cash_, btn_backoffice_}) {
            if (btn) {
                btn->SetMinSize(sz);
                btn->SetSize(sz);
                if (sizer_) {
                    if (auto* item = sizer_->GetItem(btn)) {
                        item->SetBorder(pad);
                    }
                }
            }
        }
        SetMinSize(wxSize(uniform_w + 2 * pad, -1));
        return;
    }

    // Perfil Estándar: sin cambios respecto a la disposición original.
    if (btn_pos_) btn_pos_->SetLabel(wxT("Punto de Venta"));
    if (btn_inventory_) btn_inventory_->SetLabel(wxT("Inventario"));
    if (btn_cash_) btn_cash_->SetLabel(wxT("Caja y Reportes"));
    if (btn_backoffice_) btn_backoffice_->SetLabel(wxT("BackOffice"));

    auto apply_style = [](wxButton* btn, const std::string& icon_name, bool active) {
        if (!btn) return;
        wxSize icon_sz(20, 20);
        btn->SetBitmapPosition(wxLEFT);
        if (active) {
            btn->SetBackgroundColour(Theme::ColorSurface);
            btn->SetForegroundColour(Theme::ColorBrandDeep);
            btn->SetFont(Theme::get_font_body(wxFONTWEIGHT_BOLD));
            Theme::setup_button_icon(btn, icon_name, icon_sz, Theme::ColorBrandDeep);
        } else {
            // Fondo ligeramente más oscuro que el fondo del sidebar
            btn->SetBackgroundColour(wxColour(0x7F, 0x1D, 0x1D));
            btn->SetForegroundColour(wxColour(0xFE, 0xE2, 0xE2));
            btn->SetFont(Theme::get_font_body(wxFONTWEIGHT_NORMAL));
            Theme::setup_button_icon(btn, icon_name, icon_sz, wxColour(0xFE, 0xE2, 0xE2));
        }
        btn->Refresh();
    };

    apply_style(btn_pos_, "point_of_sale", current_section_ == SectionId::PointOfSale);
    apply_style(btn_inventory_, "inventory_2", current_section_ == SectionId::Inventory);
    apply_style(btn_cash_, "account_balance_wallet", current_section_ == SectionId::CashAndReports);
    apply_style(btn_backoffice_, "manage_accounts", current_section_ == SectionId::BackOffice);

    const int min_h = Theme::px(this, 46);
    int uniform_w = Theme::px(this, 190);
    for (auto* btn : {btn_pos_, btn_inventory_, btn_cash_, btn_backoffice_}) {
        if (btn) {
            btn->InvalidateBestSize();
            uniform_w = std::max(uniform_w, btn->GetBestSize().GetWidth());
        }
    }
    const int pad = Theme::get_spacing_sm(this);
    const wxSize sz(uniform_w, min_h);
    for (auto* btn : {btn_pos_, btn_inventory_, btn_cash_, btn_backoffice_}) {
        if (btn) {
            btn->SetMinSize(sz);
            btn->SetSize(sz);
            if (sizer_) {
                if (auto* item = sizer_->GetItem(btn)) {
                    item->SetBorder(pad);
                }
            }
        }
    }
    SetMinSize(wxSize(uniform_w + 2 * pad, -1));
}

} // namespace app::frontend
