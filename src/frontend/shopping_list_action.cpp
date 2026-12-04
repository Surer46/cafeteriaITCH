#include "src/frontend/shopping_list_action.hpp"
#include "src/frontend/confirm_action_dialog.hpp"
#include "src/frontend/theme.hpp"
#include "src/frontend/ticket_print_dialog.hpp"
#include <algorithm>

namespace app::frontend {

wxButton* create_shopping_list_button(wxWindow* parent, int btn_h_logical) {
    auto* btn = new wxButton(parent, wxID_ANY, wxString::FromUTF8("Imprimir lista de compras"));
    btn->SetFont(Theme::get_font_body(wxFONTWEIGHT_BOLD));
    Theme::style_button_secondary(btn, btn_h_logical);
    const int text_w = btn->GetTextExtent(btn->GetLabel()).GetWidth();
    btn->InvalidateBestSize();
    const wxSize best = btn->GetBestSize();
    const int w = std::max(text_w + Theme::px(parent, Theme::is_touch() ? 36 : 28), best.GetWidth());
    btn->SetMinSize(wxSize(w, std::max(Theme::px(parent, btn_h_logical), best.GetHeight())));
    btn->SetToolTip(wxString::FromUTF8("Imprime en la impresora de tickets lo que está en poco o agotado"));
    return btn;
}

void print_shopping_list(
    wxWindow* parent,
    const std::shared_ptr<contracts::IInventoryService>& inventory_service,
    const std::shared_ptr<contracts::IPrintConfigService>& print_config_service) {
    if (!inventory_service) return;
    auto res = inventory_service->get_shopping_list();
    if (!res.is_success()) {
        ConfirmActionDialog::show_notice(parent, wxString::FromUTF8("Lista de compras"),
                                         wxString::FromUTF8(res.error_message().c_str()), true);
        return;
    }
    if (res.value().items.empty()) {
        ConfirmActionDialog::show_notice(parent, wxString::FromUTF8("Lista de compras"),
                                         wxString::FromUTF8("No hay ingredientes en poco ni agotados"), false);
        return;
    }
    contracts::PrinterStationConfig cfg;
    if (print_config_service) {
        auto cfg_res = print_config_service->get_station_config();
        if (cfg_res.is_success()) cfg = cfg_res.value();
    }
    TicketPrintDialog dlg(parent, res.value().to_ticket(), cfg);
    dlg.ShowModal();
}

void layout_header_row(
    wxBoxSizer* box,
    wxBoxSizer* row_a,
    wxBoxSizer* row_b,
    const std::vector<wxWindow*>& left,
    const std::vector<wxWindow*>& right,
    int available_px,
    int left_gap_px,
    int right_gap_px) {
    int need = 0;
    for (auto* w : left) need += w->GetBestSize().GetWidth() + left_gap_px;
    for (auto* w : right) need += w->GetBestSize().GetWidth() + right_gap_px;
    const bool stacked = need > available_px;

    row_a->Clear(false);
    row_b->Clear(false);
    for (auto* w : left) row_a->Add(w, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, left_gap_px);
    wxBoxSizer* target = stacked ? row_b : row_a;
    target->AddStretchSpacer(1);
    for (std::size_t i = 0; i < right.size(); ++i) {
        target->Add(right[i], 0, wxALIGN_CENTER_VERTICAL | (i + 1 < right.size() ? wxRIGHT : 0), right_gap_px);
    }
    box->Show(row_b, stacked, true);
    box->Layout();
}

} // namespace app::frontend
