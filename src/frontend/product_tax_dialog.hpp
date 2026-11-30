#ifndef APP_FRONTEND_PRODUCT_TAX_DIALOG_HPP
#define APP_FRONTEND_PRODUCT_TAX_DIALOG_HPP

#include <wx/wx.h>
#include <memory>
#include <string>
#include <vector>
#include "app/contracts/tax_service.hpp"
#include "src/frontend/dialog_controls.hpp"

namespace app::frontend {

// B22: impuesto y claves fiscales de un producto o combo ya guardado (inventory.manage_products).
class ProductTaxDialog : public wxDialog {
public:
    ProductTaxDialog(wxWindow* parent, std::shared_ptr<contracts::ITaxService> tax_service, const std::string& product_id,
                     const std::string& product_name);

private:
    void on_save();
    void show_error(const std::string& message);

    std::shared_ptr<contracts::ITaxService> tax_service_;
    std::string product_id_;
    std::vector<std::string> tax_ids_;   // en el orden del desplegable, sin la opción «Según su categoría»
    ui::ChoiceField choice_;
    wxTextCtrl* txt_product_key_{nullptr};
    wxTextCtrl* txt_unit_key_{nullptr};
    wxStaticText* lbl_error_{nullptr};
    wxButton* btn_save_{nullptr};
};

} // namespace app::frontend

#endif // APP_FRONTEND_PRODUCT_TAX_DIALOG_HPP
