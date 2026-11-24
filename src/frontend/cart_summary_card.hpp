#ifndef APP_FRONTEND_CART_SUMMARY_CARD_HPP
#define APP_FRONTEND_CART_SUMMARY_CARD_HPP

#include <wx/wx.h>
#include <wx/scrolwin.h>
#include <wx/statline.h>
#include <functional>
#include <string>
#include <vector>
#include "app/contracts/dto.hpp"
#include "app/services/mock_services.hpp"
#include "src/frontend/theme.hpp"

namespace app::frontend {

// T18: tarjeta «CUENTA ACTUAL» compartida por Venta y Catálogo visual: turno, conteo, subtotal, descuento, total,
// Cobrar y Cancelar pedido. Los importes son los del servicio (no calcula nada). Con `with_lines` muestra, entre el
// conteo y los totales, una lista compacta de las líneas del carrito con quitar una pieza o quitar la línea.
class CartSummaryCard : public CardPanel {
public:
    using LineHandler = std::function<void(const contracts::CartItemDto& item)>;

    CartSummaryCard(wxWindow* parent, bool with_lines);
    ~CartSummaryCard() override;

    wxButton* checkout_button() const { return btn_checkout_; }
    wxButton* cancel_button() const { return btn_cancel_; }
    wxStaticText* total_label() const { return lbl_total_; }
    wxStaticText* shift_label() const { return lbl_shift_; }

    // Muestra el carrito que devolvió el servicio.
    void update(const contracts::CartSummaryDto& cart);
    // Turno actual según el servicio de caja.
    void update_shift(const services::ServiceRegistry& services);

    // Solo con líneas: qué hacer al tocar «−» (una pieza menos) y «×» (quitar la línea).
    void set_line_handlers(LineHandler on_minus, LineHandler on_remove);
    // Altura escasa: oculta el título, el renglón del turno y el subtotal (si no hay descuento) para dar espacio a las líneas.
    void set_compact(bool compact);

private:
    struct LineRow {
        wxPanel* panel{nullptr};
        wxStaticText* name{nullptr};
        wxStaticText* detail{nullptr};
        wxButton* minus{nullptr};
        wxButton* remove{nullptr};
        wxStaticLine* rule{nullptr};
    };

    void ensure_row(std::size_t index);
    void update_lines(const std::vector<contracts::CartItemDto>& items);
    void apply_compact();

    bool with_lines_{false};
    bool compact_{false};
    bool destroying_{false};
    int pad_lr_{16};
    wxBoxSizer* card_sizer_{nullptr};
    wxStaticText* lbl_title_{nullptr};
    wxStaticText* lbl_shift_{nullptr};
    wxStaticText* lbl_count_{nullptr};
    wxStaticLine* top_rule_{nullptr};
    wxStaticText* lbl_subtotal_caption_{nullptr};
    wxStaticText* lbl_subtotal_{nullptr};
    bool has_discount_{false};
    wxStaticText* lbl_discount_caption_{nullptr};
    wxStaticText* lbl_discount_{nullptr};
    wxStaticText* lbl_total_{nullptr};
    wxButton* btn_checkout_{nullptr};
    wxButton* btn_cancel_{nullptr};

    wxScrolledWindow* lines_scroll_{nullptr};
    wxBoxSizer* lines_sizer_{nullptr};
    wxStaticText* lbl_empty_{nullptr};
    std::vector<LineRow> rows_;
    std::vector<contracts::CartItemDto> items_;
    LineHandler on_minus_;
    LineHandler on_remove_;
};

} // namespace app::frontend

#endif // APP_FRONTEND_CART_SUMMARY_CARD_HPP
