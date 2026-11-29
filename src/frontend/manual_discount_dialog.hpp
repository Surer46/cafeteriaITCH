#ifndef APP_FRONTEND_MANUAL_DISCOUNT_DIALOG_HPP
#define APP_FRONTEND_MANUAL_DISCOUNT_DIALOG_HPP

#include <wx/wx.h>
#include <memory>
#include <string>
#include "app/contracts/cart_service.hpp"

namespace app::frontend {

namespace ui { class NumericKeypad; }

// B21: «Descuento a la cuenta»: monto o porcentaje, motivo, vista previa y quitar. Si la sesión no puede hacer
// descuentos, el servicio lo dice y se pide la autorización en un segundo diálogo. La interfaz no calcula importes ni
// guarda contraseñas.
class ManualDiscountDialog : public wxDialog {
public:
    ManualDiscountDialog(wxWindow* parent, std::shared_ptr<contracts::ICartService> cart_service);

private:
    void set_kind(contracts::ManualDiscountKind kind);
    bool read_value(std::int64_t& out) const;
    void update_preview();
    void on_apply();
    void on_remove();
    void show_message(const wxString& text, bool is_error);

    std::shared_ptr<contracts::ICartService> cart_service_;
    contracts::ManualDiscountKind kind_{contracts::ManualDiscountKind::Amount};
    int wrap_px_{360};

    wxButton* btn_amount_{nullptr};
    wxButton* btn_percent_{nullptr};
    wxStaticText* lbl_value_{nullptr};
    wxTextCtrl* txt_value_{nullptr};
    wxTextCtrl* txt_reason_{nullptr};
    wxStaticText* lbl_message_{nullptr};
    ui::NumericKeypad* keypad_{nullptr};
};

// Credenciales de quien autoriza. Reintenta mientras el servicio rechace; al aceptar, el descuento ya quedó aplicado.
class DiscountAuthorizationDialog : public wxDialog {
public:
    DiscountAuthorizationDialog(wxWindow* parent, std::shared_ptr<contracts::ICartService> cart_service,
                                contracts::ManualDiscountRequestDto request);

private:
    void on_authorize();

    std::shared_ptr<contracts::ICartService> cart_service_;
    contracts::ManualDiscountRequestDto request_;
    int wrap_px_{320};
    wxTextCtrl* txt_user_{nullptr};
    wxTextCtrl* txt_password_{nullptr};
    wxStaticText* lbl_error_{nullptr};
};

} // namespace app::frontend

#endif // APP_FRONTEND_MANUAL_DISCOUNT_DIALOG_HPP
