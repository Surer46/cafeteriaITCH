#ifndef APP_FRONTEND_CART_SUMMARY_CARD_HPP
#define APP_FRONTEND_CART_SUMMARY_CARD_HPP

#include <wx/wx.h>
#include <wx/scrolwin.h>
#include <wx/statline.h>
#include <functional>
#include <string>
#include <vector>
#include "app/contracts/dto.hpp"
#include "app/contracts/sale_service.hpp"
#include "app/services/mock_services.hpp"
#include "src/frontend/theme.hpp"

namespace app::frontend {

// T18/T19: tarjeta «CUENTA ACTUAL» compartida por Venta y Catálogo visual: turno, conteo, subtotal, descuento, total,
// Cobrar, botones de pago directo en Táctil (Efectivo, Tarjeta, Transferencia) y Cancelar pedido. Los importes son los
// del servicio (no calcula nada). Con `with_lines` muestra, entre el conteo y los totales, una lista compacta de las
// líneas del carrito con restar/sumar pieza o quitar la línea.
class CartSummaryCard : public CardPanel {
public:
    using LineHandler = std::function<void(const contracts::CartItemDto& item)>;
    using DirectPayHandler = std::function<void(contracts::PaymentMethod method)>;

    CartSummaryCard(wxWindow* parent, bool with_lines, bool show_cancel_button = true);
    ~CartSummaryCard() override;

    wxButton* checkout_button() const { return btn_checkout_; }
    wxButton* cancel_button() const { return btn_cancel_; }
    wxButton* pay_cash_button() const { return btn_pay_cash_; }
    wxButton* pay_card_button() const { return btn_pay_card_; }
    wxButton* pay_transfer_button() const { return btn_pay_transfer_; }
    wxStaticText* total_label() const { return lbl_total_; }
    wxStaticText* shift_label() const { return lbl_shift_; }

    void set_checkout_busy(bool busy);
    void set_direct_pay_handler(DirectPayHandler on_direct_pay);

    // Muestra el carrito que devolvió el servicio.
    void update(const contracts::CartSummaryDto& cart);
    // Turno actual según el servicio de caja.
    void update_shift(const services::ServiceRegistry& services);

    // Solo con líneas: qué hacer al tocar «−», «+» (Táctil) y «×».
    void set_line_handlers(LineHandler on_minus, LineHandler on_remove, LineHandler on_plus = {});
    // `compact` (poca altura): oculta el título, el renglón del turno y el subtotal para dar espacio a las líneas; con
    // cualquier descuento o aviso oculta además el conteo. Con promoción y descuento autorizado quedan en un solo
    // renglón; con aviso, solo el aviso y el total.
    // `low` (altura reducida, aunque no compacta): con promoción y aviso a la vez oculta el conteo y el subtotal.
    void set_compact(bool compact, bool low);

private:
    struct LineRow {
        wxPanel* panel{nullptr};
        wxStaticText* name{nullptr};
        wxStaticText* detail{nullptr};
        wxButton* minus{nullptr};
        wxButton* plus{nullptr};
        wxButton* remove{nullptr};
        wxStaticLine* rule{nullptr};
    };

    void ensure_row(std::size_t index);
    void update_lines(const std::vector<contracts::CartItemDto>& items);
    void apply_compact();

    bool with_lines_{false};
    bool show_cancel_button_{true};
    bool compact_{false};
    bool low_{false};
    bool destroying_{false};
    int pad_lr_{16};
    wxBoxSizer* card_sizer_{nullptr};
    wxSizerItem* title_spacer_{nullptr};
    wxStaticText* lbl_title_{nullptr};
    wxStaticText* lbl_shift_{nullptr};
    wxStaticText* lbl_count_{nullptr};
    wxStaticLine* top_rule_{nullptr};
    wxStaticText* lbl_subtotal_caption_{nullptr};
    wxStaticText* lbl_subtotal_{nullptr};
    bool has_discount_{false};                     // promociones
    bool has_manual_{false};                       // B21
    bool has_notice_{false};
    bool has_tax_{false};                          // B25: impuesto sumado (precios sin impuesto)
    wxSizer* tax_row_{nullptr};                    // el renglón entero (con su margen) se oculta para no ocupar alto
    wxStaticText* lbl_tax_caption_{nullptr};
    wxStaticText* lbl_tax_{nullptr};
    wxString discount_text_;
    wxString manual_text_;
    wxStaticText* lbl_discount_caption_{nullptr};
    wxStaticText* lbl_discount_{nullptr};
    wxStaticText* lbl_manual_caption_{nullptr};   // B21: descuento autorizado
    wxStaticText* lbl_manual_{nullptr};
    wxStaticText* lbl_notice_{nullptr};           // B21: aviso (se quitó o ya no cabe)
    wxStaticText* lbl_total_{nullptr};
    wxButton* btn_checkout_{nullptr};
    wxButton* btn_pay_cash_{nullptr};
    wxButton* btn_pay_card_{nullptr};
    wxButton* btn_pay_transfer_{nullptr};
    wxButton* btn_cancel_{nullptr};

    wxScrolledWindow* lines_scroll_{nullptr};
    wxBoxSizer* lines_sizer_{nullptr};
    wxStaticText* lbl_empty_{nullptr};
    std::vector<LineRow> rows_;
    std::vector<contracts::CartItemDto> items_;
    LineHandler on_minus_;
    LineHandler on_plus_;
    LineHandler on_remove_;
    DirectPayHandler on_direct_pay_;
};

} // namespace app::frontend

#endif // APP_FRONTEND_CART_SUMMARY_CARD_HPP
