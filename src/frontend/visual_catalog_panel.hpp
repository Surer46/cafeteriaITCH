#ifndef APP_FRONTEND_VISUAL_CATALOG_PANEL_HPP
#define APP_FRONTEND_VISUAL_CATALOG_PANEL_HPP

#include <wx/wx.h>
#include <wx/timer.h>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include "app/contracts/dto.hpp"
#include "app/contracts/sale_service.hpp"
#include "app/services/mock_services.hpp"
#include "src/frontend/theme.hpp"

namespace app::frontend {

class CartSummaryCard;
class ThumbnailCache;

// T18: Punto de Venta > Catálogo visual. Categorías, búsqueda incremental y tarjetas con nombre, precio,
// disponibilidad e imagen opcional. Comparte el carrito (ICartService), el resumen de la cuenta y el flujo de
// cobro con la pantalla Venta. No calcula importes ni existencias: todo viene de los servicios.
//
// Las tarjetas son controles reales (CardPanel, wxStaticText, wxButton). Se crean solo las que caben en el área
// medida (columnas × filas) y se reutilizan al cambiar de página o de tamaño. Las páginas se piden al servicio con
// page_size + 1 para saber si hay página siguiente. Las miniaturas se decodifican solo para las tarjetas visibles.
class VisualCatalogPanel : public wxPanel {
public:
    VisualCatalogPanel(wxWindow* parent, services::ServiceRegistry services);
    ~VisualCatalogPanel() override;

private:
    struct CardSlot {
        CardPanel* panel{nullptr};
        wxStaticBitmap* thumb{nullptr};
        wxStaticText* name{nullptr};
        wxStaticText* price{nullptr};
        wxStaticText* status{nullptr};
        wxStaticText* tax{nullptr};            // B26: "+ imp." junto al precio (modo agregado)
        wxSizerItem* tax_gap{nullptr};         // B26: separación previa a la etiqueta; se oculta con ella
        wxBoxSizer* price_row{nullptr};
        wxButton* add{nullptr};
        std::string shown_product_id;   // producto cuya miniatura se pintó (o se está esperando)
    };

    void setup_ui();
    void load_categories();
    void rebuild_chips();
    void layout_chips();
    void select_category(int chip_index);
    void style_chips();

    void on_grid_size();
    void compute_metrics();
    void ensure_slots(std::size_t count);
    void layout_cards();
    void fill_cards();
    void fill_slot(std::size_t slot);
    void reload_page();
    void update_nav();
    void on_card_add(std::size_t slot);

    void schedule_thumbnails();
    void process_next_thumbnail();
    wxBitmap placeholder_bitmap();

    void refresh_cart();
    void on_checkout(std::optional<contracts::PaymentMethod> initial_method = std::nullopt);
    void on_cancel_order();
    void on_manual_discount();
    void on_line_minus(const contracts::CartItemDto& item);
    void on_line_plus(const contracts::CartItemDto& item);
    void on_line_remove(const contracts::CartItemDto& item);

    void on_search_text();
    void on_search_enter();
    void on_search_timer(wxTimerEvent&);
    void show_scan_status(const wxString& message, bool is_error);
    void hide_scan_status();
    void focus_search();
    void on_panel_size(wxSizeEvent& evt);

    services::ServiceRegistry services_;
    bool destroying_{false};
    bool processing_scan_{false};
    std::string idempotency_key_;

    // Filtro
    std::vector<std::string> categories_;           // categories_[i] corresponde al chip i + 1 (chip 0 = Todas)
    int selected_chip_{0};
    int chip_first_{0};
    int chip_last_{0};
    std::string query_;
    std::size_t offset_{0};
    bool has_next_{false};
    std::vector<contracts::ProductDto> products_;   // la página visible

    // Medidas (píxeles físicos, calculadas con el tamaño real y las fuentes del tema)
    int cols_{1};
    int rows_{1};
    std::size_t page_size_{0};
    int card_min_h_{0};
    int thumb_px_{56};
    int add_w_{0};
    int add_h_{0};
    int text_w_{100};
    // B26: ancho de la etiqueta "+ imp." y si alguna página mostró productos con ella. Solo entonces el ancho mínimo
    // de la tarjeta la incluye, de modo que con el impuesto incluido (por omisión) la cuadrícula no cambia.
    int tax_label_w_{0};
    bool plus_tax_seen_{false};

    // Controles
    wxTextCtrl* txt_search_{nullptr};
    wxPanel* pnl_scan_status_{nullptr};
    wxStaticText* lbl_scan_status_{nullptr};
    wxPanel* chips_host_{nullptr};
    wxButton* chip_prev_{nullptr};
    wxButton* chip_next_{nullptr};
    std::vector<wxButton*> chips_;
    wxPanel* grid_host_{nullptr};
    wxStaticText* lbl_empty_{nullptr};
    std::vector<CardSlot> slots_;
    wxButton* btn_prev_{nullptr};
    wxButton* btn_next_{nullptr};
    wxButton* btn_discount_{nullptr};
    wxBoxSizer* nav_row_{nullptr};
    wxStaticText* lbl_page_{nullptr};
    CartSummaryCard* summary_{nullptr};

    wxTimer search_timer_;
    wxTimer scan_status_timer_;
    std::vector<std::size_t> pending_thumbs_;
    bool thumb_pump_active_{false};
    std::unique_ptr<ThumbnailCache> thumbs_;
    wxBitmap placeholder_;
};

} // namespace app::frontend

#endif // APP_FRONTEND_VISUAL_CATALOG_PANEL_HPP
