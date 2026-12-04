#ifndef APP_FRONTEND_POS_PANEL_HPP
#define APP_FRONTEND_POS_PANEL_HPP

#include <wx/wx.h>
#include <wx/listctrl.h>
#include <wx/odcombo.h>
#include <wx/timer.h>
#include <optional>
#include <vector>
#include <string>
#include "app/contracts/sale_service.hpp"
#include "app/services/mock_services.hpp"
#include "src/frontend/numeric_keypad.hpp"

namespace app::frontend {

class CartSummaryCard;

class PosPanel : public wxPanel {
public:
    PosPanel(
        wxWindow* parent,
        services::ServiceRegistry services
    );
    ~PosPanel() override;

    void refresh_cart();
    void update_shift_display();

private:
    void setup_ui();
    void load_catalog_products(const std::string& query = "");
    void on_search(wxCommandEvent& evt);
    void on_search_enter(wxCommandEvent& evt);
    void show_scan_status(const wxString& message, bool is_error);
    void hide_scan_status();
    void focus_search();
    void on_add_item(wxCommandEvent& evt);
    void on_remove_selected_item(wxCommandEvent& evt);
    void on_edit_quantity(wxCommandEvent& evt);
    void on_edit_notes(wxCommandEvent& evt);
    void on_open_ticket_history(wxCommandEvent& evt);
    void update_contextual_actions();
    void update_list_column_widths();
    void update_line_detail_wrap();
    void apply_touch_height_budget();
    void on_size(wxSizeEvent& evt);
    void on_more_actions(wxCommandEvent& evt);
    void on_manual_discount();
    void on_item_activated(wxListEvent& evt);
    void on_cancel_order(wxCommandEvent& evt);
    void on_checkout(wxCommandEvent& evt);
    void run_checkout_with_method(std::optional<contracts::PaymentMethod> initial_method);
    void on_step_selected_quantity(int delta);

    services::ServiceRegistry services_;
    std::vector<contracts::ProductDto> loaded_products_;
    std::vector<contracts::CartItemDto> current_cart_items_;
    std::string active_idempotency_key_;
    bool destroying_{false};
    bool sizing_columns_{false};
    bool processing_scan_{false};
    bool compact_touch_height_{false};
    int last_qty_tile_log_{0};
    // B30: relleno interior de la tarjeta de búsqueda; en Táctil compacto baja de 16 a 12 lógicos.
    wxSizerItem* search_card_pad_item_{nullptr};
    std::string last_line_detail_;
    wxTimer scan_status_timer_;

    wxTextCtrl* txt_search_{nullptr};
    wxButton* btn_search_{nullptr};
    wxOwnerDrawnComboBox* choice_products_{nullptr};
    wxButton* btn_qty_minus_{nullptr};
    wxTextCtrl* txt_qty_{nullptr};
    wxButton* btn_qty_plus_{nullptr};
    wxTextCtrl* txt_notes_{nullptr};
    wxButton* btn_add_{nullptr};

    wxListCtrl* list_items_{nullptr};
    wxStaticText* lbl_cart_line_detail_{nullptr};
    wxBoxSizer* left_box_{nullptr};
    wxButton* btn_cart_minus_{nullptr};
    wxButton* btn_cart_plus_{nullptr};
    wxButton* btn_remove_item_{nullptr};
    wxButton* btn_edit_qty_{nullptr};
    wxButton* btn_edit_notes_{nullptr};
    wxButton* btn_more_actions_{nullptr};

    CartSummaryCard* summary_card_{nullptr};
    wxPanel* pnl_scan_status_{nullptr};
    wxStaticText* lbl_scan_status_{nullptr};
    wxStaticText* lbl_total_val_{nullptr};
    wxButton* btn_checkout_{nullptr};
    wxButton* btn_cancel_order_{nullptr};
    wxStaticText* lbl_shift_status_{nullptr};
    ui::NumericKeypad* keypad_{nullptr};
};

} // namespace app::frontend

#endif // APP_FRONTEND_POS_PANEL_HPP
