#include <wx/settings.h>
#include "src/frontend/subnav_bar.hpp"
#include "src/frontend/theme.hpp"
#include "src/frontend/ui_helpers.hpp"
#include <algorithm>

namespace app::frontend {

namespace {

struct SubnavSpec {
    std::string name;
    wxString touch_label;
    std::string icon_name;
};

wxButton* create_scroll_arrow_button(wxWindow* parent, const wxString& label, int w_px, int h_px) {
    auto* btn = new wxButton(
        parent, wxID_ANY, label, wxDefaultPosition, wxSize(w_px, h_px), wxBU_EXACTFIT
    );
    btn->SetBackgroundColour(Theme::ColorBorderSubtle);
    btn->SetForegroundColour(Theme::ColorText);
    btn->SetFont(Theme::get_font_body(wxFONTWEIGHT_BOLD));
    btn->SetMinSize(wxSize(w_px, h_px));
    btn->Hide();
    return btn;
}

} // namespace

SubnavBar::SubnavBar(wxWindow* parent, OnSubsectionChangedCallback callback)
    : wxPanel(parent, wxID_ANY), callback_(std::move(callback)) {
    SetBackgroundColour(Theme::ColorBackground);

    const bool touch = Theme::is_touch();
    const int btn_h = Theme::px(this, touch ? 72 : 36);
    const int arrow_w = Theme::px(this, touch ? 48 : 36);
    const int bar_h = btn_h + Theme::px(this, 8);
    SetMinSize(wxSize(-1, bar_h));

    auto* root_sizer = new wxBoxSizer(wxHORIZONTAL);
    root_sizer->AddSpacer(Theme::get_spacing_sm(this));

    btn_prev_ = create_scroll_arrow_button(this, wxT("<"), arrow_w, btn_h);
    btn_prev_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { scroll_by_step(-1); });
    root_sizer->Add(btn_prev_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT | wxTOP | wxBOTTOM, Theme::px(this, 4));

    scroll_ = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxHSCROLL);
    scroll_->SetBackgroundColour(Theme::ColorBackground);
    scroll_->ShowScrollbars(wxSHOW_SB_NEVER, wxSHOW_SB_NEVER);
    scroll_->SetScrollRate(1, 0);
    scroll_->SetMinSize(wxSize(-1, bar_h));

    track_ = new wxPanel(scroll_, wxID_ANY, wxPoint(0, 0), wxSize(100, bar_h));
    track_->SetBackgroundColour(Theme::ColorBackground);
    buttons_sizer_ = new wxBoxSizer(wxHORIZONTAL);
    track_->SetSizer(buttons_sizer_);

    root_sizer->Add(scroll_, 1, wxEXPAND);

    btn_next_ = create_scroll_arrow_button(this, wxT(">"), arrow_w, btn_h);
    btn_next_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { scroll_by_step(+1); });
    root_sizer->Add(btn_next_, 0, wxALIGN_CENTER_VERTICAL | wxLEFT | wxTOP | wxBOTTOM, Theme::px(this, 4));

    root_sizer->AddSpacer(Theme::get_spacing_sm(this));
    SetSizer(root_sizer);

    Bind(wxEVT_SIZE, [this](wxSizeEvent& ev) {
        ev.Skip();
        if (!IsBeingDeleted()) {
            update_scroll_controls();
        }
    });

    set_section(SectionId::PointOfSale);
}

void SubnavBar::set_section(SectionId section, bool can_view_dev_server, bool can_use_visual_catalog, bool can_import_data) {
    current_section_ = section;
    can_view_dev_server_ = can_view_dev_server;
    can_use_visual_catalog_ = can_use_visual_catalog;
    can_import_data_ = can_import_data;
    rebuild_buttons();
}

void SubnavBar::rebuild_buttons() {
    buttons_sizer_->Clear(true);
    items_.clear();
    content_width_px_ = 0;

    std::vector<SubnavSpec> specs;
    switch (current_section_) {
        case SectionId::PointOfSale:
            specs.push_back({"Venta", wxT("Venta"), "shopping_cart"});
            if (can_use_visual_catalog_) {
                specs.push_back({"Catálogo visual", wxT("Catálogo\nvisual"), "touch_app"});
            }
            break;
        case SectionId::Inventory:
            specs = {
                {"Existencias", wxT("Existencias"), "inventory_2"},
                {"Reabastecimiento", wxT("Reabastecimiento"), "add"},
                {"Productos y recetas", wxT("Productos y\nrecetas"), "receipt_long"},
                {"Ingredientes", wxT("Ingredientes"), "edit"},
                {"Promociones y combos", wxT("Promociones\ny combos"), "check_circle"},
                {"Barra", wxT("Barra"), "point_of_sale"}
            };
            break;
        case SectionId::CashAndReports:
            specs = {
                {"Caja y turnos", wxT("Caja y\nturnos"), "account_balance_wallet"},
                {"Bitácora", wxT("Bitácora"), "sticky_note_2"},
                {"Reportes", wxT("Reportes"), "receipt_long"}
            };
            break;
        case SectionId::BackOffice:
            specs = {
                {"Usuarios y cuentas", wxT("Usuarios y\ncuentas"), "person"},
                {"Roles y permisos", wxT("Roles y\npermisos"), "manage_accounts"},
                {"Configuración", wxT("Configuración"), "edit"},
                {"Respaldos", wxT("Respaldos"), "lock"},
                {"Actualizaciones", wxT("Actualizaciones"), "check_circle"}
            };
            // B20: solo con inventory.manage_products (el servicio también lo comprueba).
            if (can_import_data_) {
                specs.push_back({"Importar datos", wxT("Importar\ndatos"), "add"});
            }
            if (can_view_dev_server_) {
                specs.push_back({"Servidor de respaldos", wxT("Servidor de\nrespaldos"), "lock_open"});
            }
            break;
    }

    bool keep_current = false;
    for (const auto& sp : specs) {
        if (sp.name == current_subsection_) {
            keep_current = true;
            break;
        }
    }
    if (!keep_current) {
        current_subsection_ = !specs.empty() ? specs.front().name : "";
    }

    const bool touch = Theme::is_touch();
    const int btn_h_log = touch ? 72 : 36;
    const int btn_h = Theme::px(this, btn_h_log);
    const int arrow_w = Theme::px(this, touch ? 48 : 36);
    const int bar_h = btn_h + Theme::px(this, 8);
    const int btn_pad_x = Theme::px(this, 12);
    const int gap_x = Theme::px(this, touch ? 6 : 4);
    const wxFont bold_font = Theme::get_font_body(wxFONTWEIGHT_BOLD);

    SetMinSize(wxSize(-1, bar_h));
    if (scroll_) {
        scroll_->SetMinSize(wxSize(-1, bar_h));
    }
    for (wxButton* arrow : {btn_prev_, btn_next_}) {
        if (arrow) {
            arrow->SetFont(bold_font);
            arrow->SetMinSize(wxSize(arrow_w, btn_h));
            arrow->SetSize(wxSize(arrow_w, btn_h));
        }
    }

    for (std::size_t i = 0; i < specs.size(); ++i) {
        const auto& sp = specs[i];
        const wxString label_wx = touch ? sp.touch_label : wxString::FromUTF8(sp.name.c_str());
        auto* btn = new wxButton(track_, wxID_ANY, label_wx,
                                 wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);

        int btn_w = 0;
        if (touch) {
            // Mide con la fuente en negrita (el estado activo es el más ancho) para que el tamaño no brinque al activar.
            ui::style_tile_button(
                btn,
                sp.touch_label,
                sp.icon_name,
                sp.name == current_subsection_ ? ui::TileTone::Active : ui::TileTone::SubnavInactive,
                btn_h_log,
                btn_h_log,
                18,
                16,
                Theme::get_font_small(wxFONTWEIGHT_BOLD)
            );
            const wxSize ms = btn->GetMinSize();
            btn_w = std::max(btn_h, ms.GetWidth());
            const int final_h = std::max(btn_h, ms.GetHeight());
            btn->SetMinSize(wxSize(btn_w, final_h));
        } else {
            btn->SetFont(bold_font);
            const int text_w = btn->GetTextExtent(label_wx).GetWidth();
            // El texto debe caber en el área cliente: al relleno se suma el borde real que dibuja el sistema
            // (métrica de borde con DPI de esta ventana, a cada lado), que no escala como FromDIP.
            const int border_x = 2 * wxSystemSettings::GetMetric(wxSYS_EDGE_X, btn);
            btn_w = std::max(Theme::px(this, 52), text_w + btn_pad_x + border_x);
            btn->SetMinSize(wxSize(btn_w, btn_h));
        }

        const std::string name = sp.name;
        btn->Bind(wxEVT_BUTTON, [this, name](wxCommandEvent&) {
            on_button_clicked(name);
        });

        const bool is_last = (i + 1 == specs.size());
        const int flags = wxALIGN_CENTER_VERTICAL | (is_last ? 0 : wxRIGHT);
        buttons_sizer_->Add(btn, 0, flags, is_last ? 0 : gap_x);
        items_.push_back({btn, sp.name, sp.touch_label, sp.icon_name});

        content_width_px_ += btn_w + (is_last ? 0 : gap_x);
    }

    // Igualar altura de todos los cuadros en Táctil al mayor medido (siempre >= 72 lógicos)
    int final_bar_h = bar_h;
    if (touch) {
        int max_tile_h = btn_h;
        for (const auto& it : items_) {
            if (it.button) max_tile_h = std::max(max_tile_h, it.button->GetMinHeight());
        }
        final_bar_h = max_tile_h + Theme::px(this, 8);
        SetMinSize(wxSize(-1, final_bar_h));
        if (scroll_) scroll_->SetMinSize(wxSize(-1, final_bar_h));
        content_width_px_ = 0;
        for (std::size_t i = 0; i < items_.size(); ++i) {
            auto& it = items_[i];
            if (it.button) {
                const int w = std::max(max_tile_h, it.button->GetMinWidth());
                it.button->SetMinSize(wxSize(w, max_tile_h));
                content_width_px_ += w + (i + 1 == items_.size() ? 0 : gap_x);
            }
        }
        for (wxButton* arrow : {btn_prev_, btn_next_}) {
            if (arrow) {
                arrow->SetMinSize(wxSize(arrow_w, max_tile_h));
                arrow->SetSize(wxSize(arrow_w, max_tile_h));
            }
        }
    }

    update_button_styles();
    if (track_) {
        track_->SetSize(0, 0, std::max(1, content_width_px_), final_bar_h);
        track_->Layout();
    }
    if (scroll_) {
        scroll_->SetVirtualSize(content_width_px_, final_bar_h);
        scroll_->Scroll(0, 0);
    }
    update_scroll_controls();
    ensure_active_visible();
}

void SubnavBar::update_button_styles() {
    const bool touch = Theme::is_touch();
    for (const auto& item : items_) {
        if (!item.button) continue;
        bool is_active = (item.name == current_subsection_);
        if (touch) {
            const wxSize fixed_sz = item.button->GetMinSize();
            ui::style_tile_button(
                item.button,
                item.touch_label,
                item.icon_name,
                is_active ? ui::TileTone::Active : ui::TileTone::SubnavInactive,
                72,
                72,
                18,
                16,
                Theme::get_font_small(is_active ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_MEDIUM)
            );
            item.button->SetMinSize(fixed_sz);
        } else {
            if (is_active) {
                item.button->SetBackgroundColour(Theme::ColorSurface);
                item.button->SetForegroundColour(Theme::ColorBrand);
                item.button->SetFont(Theme::get_font_body(wxFONTWEIGHT_BOLD));
            } else {
                item.button->SetBackgroundColour(Theme::ColorBorderSubtle);
                item.button->SetForegroundColour(Theme::ColorTextSecondary);
                item.button->SetFont(Theme::get_font_body(wxFONTWEIGHT_MEDIUM));
            }
            item.button->InvalidateBestSize();
            item.button->Refresh();
        }
    }
}

void SubnavBar::update_scroll_controls() {
    if (updating_scroll_ || IsBeingDeleted() || !scroll_ || !track_ || !btn_prev_ || !btn_next_) {
        return;
    }
    updating_scroll_ = true;

    const int total_w = GetSize().GetWidth();
    const int side_margins = 2 * Theme::get_spacing_sm(this);
    const int avail_no_arrows = std::max(0, total_w - side_margins);
    const bool need_arrows = (total_w > 0) && (content_width_px_ > avail_no_arrows);

    if (btn_prev_->IsShown() != need_arrows || btn_next_->IsShown() != need_arrows) {
        btn_prev_->Show(need_arrows);
        btn_next_->Show(need_arrows);
    }
    Layout();

    const int bar_h = std::max(GetMinHeight(), Theme::px(this, Theme::is_touch() ? 72 : 36) + Theme::px(this, 8));
    const int view_w = std::max(0, scroll_->GetClientSize().GetWidth());
    const int max_scroll = std::max(0, content_width_px_ - view_w);
    int cur_x = scroll_->GetViewStart().x;
    if (!need_arrows) {
        if (cur_x != 0) {
            scroll_->Scroll(0, 0);
            cur_x = 0;
        }
    } else if (cur_x > max_scroll) {
        scroll_->Scroll(max_scroll, 0);
        cur_x = max_scroll;
    }

    scroll_->SetVirtualSize(content_width_px_, bar_h);
    track_->SetSize(-cur_x, 0, std::max(content_width_px_, view_w), bar_h);
    track_->Layout();

    if (need_arrows) {
        btn_prev_->Enable(cur_x > 0);
        btn_next_->Enable(cur_x < max_scroll);
        btn_prev_->Refresh();
        btn_next_->Refresh();
    }

    updating_scroll_ = false;
}

void SubnavBar::scroll_by_step(int direction) {
    if (!scroll_ || !track_ || items_.empty()) {
        return;
    }
    const int view_w = std::max(1, scroll_->GetClientSize().GetWidth());
    const int max_scroll = std::max(0, content_width_px_ - view_w);
    if (max_scroll <= 0) {
        return;
    }

    const int cur_x = scroll_->GetViewStart().x;
    const int gap_x = Theme::px(this, 4);
    int target_x = cur_x;

    if (direction > 0) {
        int x_acc = 0;
        bool found = false;
        for (std::size_t i = 0; i < items_.size(); ++i) {
            wxButton* b = items_[i].button;
            if (!b) continue;
            const int bw = b->GetMinWidth() > 0 ? b->GetMinWidth() : b->GetSize().GetWidth();
            const int b_right = x_acc + bw;
            if (b_right > cur_x + view_w) {
                target_x = std::min(max_scroll, b_right - view_w + gap_x);
                found = true;
                break;
            }
            x_acc = b_right + gap_x;
        }
        if (!found || target_x <= cur_x) {
            target_x = std::min(max_scroll, cur_x + std::max(Theme::px(this, 120), view_w / 2));
        }
    } else {
        std::vector<std::pair<int, int>> spans;
        spans.reserve(items_.size());
        int x_acc = 0;
        for (std::size_t i = 0; i < items_.size(); ++i) {
            wxButton* b = items_[i].button;
            if (!b) continue;
            const int bw = b->GetMinWidth() > 0 ? b->GetMinWidth() : b->GetSize().GetWidth();
            spans.emplace_back(x_acc, x_acc + bw);
            x_acc += bw + gap_x;
        }
        bool found = false;
        for (auto it = spans.rbegin(); it != spans.rend(); ++it) {
            if (it->first < cur_x) {
                target_x = std::max(0, it->first - gap_x);
                found = true;
                break;
            }
        }
        if (!found || target_x >= cur_x) {
            target_x = std::max(0, cur_x - std::max(Theme::px(this, 120), view_w / 2));
        }
    }

    scroll_->Scroll(target_x, 0);
    if (btn_prev_ && btn_next_) {
        btn_prev_->Enable(target_x > 0);
        btn_next_->Enable(target_x < max_scroll);
    }
}

void SubnavBar::ensure_active_visible() {
    if (!scroll_ || !track_ || items_.empty()) {
        return;
    }
    const int view_w = scroll_->GetClientSize().GetWidth();
    if (view_w <= 0) {
        return;
    }
    const int max_scroll = std::max(0, content_width_px_ - view_w);
    if (max_scroll <= 0) {
        return;
    }

    const int cur_x = scroll_->GetViewStart().x;
    const int gap_x = Theme::px(this, 4);
    int x_acc = 0;
    for (const auto& item : items_) {
        if (!item.button) continue;
        const int bw = item.button->GetMinWidth() > 0 ? item.button->GetMinWidth() : item.button->GetSize().GetWidth();
        const int b_right = x_acc + bw;
        if (item.name == current_subsection_) {
            int next_x = cur_x;
            if (x_acc < cur_x) {
                next_x = std::max(0, x_acc);
            } else if (b_right > cur_x + view_w) {
                next_x = std::min(max_scroll, b_right - view_w);
            }
            if (next_x != cur_x) {
                scroll_->Scroll(next_x, 0);
                if (btn_prev_ && btn_next_) {
                    btn_prev_->Enable(next_x > 0);
                    btn_next_->Enable(next_x < max_scroll);
                }
            }
            break;
        }
        x_acc = b_right + gap_x;
    }
}

void SubnavBar::on_button_clicked(const std::string& name) {
    current_subsection_ = name;
    update_button_styles();
    ensure_active_visible();

    if (callback_) {
        callback_(name);
    }
}

} // namespace app::frontend
