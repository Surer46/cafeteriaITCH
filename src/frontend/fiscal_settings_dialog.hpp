#ifndef APP_FRONTEND_FISCAL_SETTINGS_DIALOG_HPP
#define APP_FRONTEND_FISCAL_SETTINGS_DIALOG_HPP

#include <wx/wx.h>
#include <wx/listctrl.h>
#include <memory>
#include <string>
#include <vector>
#include "app/contracts/tax_service.hpp"
#include "src/frontend/dialog_controls.hpp"

namespace app::frontend {

namespace ui { class NumericKeypad; }

// B22: «Datos fiscales e impuestos» (Configuración, config.manage). Cuatro páginas: Negocio, Impuestos (incluye el del
// cargo por tarjeta), Por categoría y (B25) Precios: si los precios del catálogo ya traen el impuesto o se le suma al cobrar. Las reglas son del servicio; aquí solo se capturan y se muestran sus mensajes.
class FiscalSettingsDialog : public wxDialog {
public:
    FiscalSettingsDialog(wxWindow* parent, std::shared_ptr<contracts::ITaxService> tax_service);

private:
    wxPanel* build_business_page(wxWindow* parent);
    wxPanel* build_taxes_page(wxWindow* parent);
    wxPanel* build_categories_page(wxWindow* parent);
    wxPanel* build_prices_page(wxWindow* parent);
    void show_page(int index);
    void load_business();
    void reload_taxes(const std::string& keep_id);
    void reload_categories(const std::string& keep_category);
    void select_tax(long row);
    void save_business();
    void save_tax();
    void toggle_tax();
    void save_surcharge();
    void save_category();
    void load_prices();
    void update_price_example();
    void save_prices();
    void show_message(const wxString& text, bool is_error);
    // Impuestos activos para elegir; la primera opción es «ninguno».
    void fill_tax_choice(ui::ChoiceField& field, const wxString& none_label, const std::string& selected_id);
    std::string chosen_tax_id(const ui::ChoiceField& field) const;

    std::shared_ptr<contracts::ITaxService> tax_service_;
    std::vector<contracts::TaxDto> taxes_;
    std::vector<std::string> active_tax_ids_;
    std::vector<contracts::CategoryTaxDto> categories_;
    std::string editing_tax_id_;

    wxButton* tabs_[4]{nullptr, nullptr, nullptr, nullptr};
    wxPanel* pages_[4]{nullptr, nullptr, nullptr, nullptr};
    wxStaticText* lbl_message_{nullptr};
    wxTextCtrl* txt_label_{nullptr};
    wxTextCtrl* txt_id_{nullptr};
    wxTextCtrl* txt_legal_{nullptr};
    wxTextCtrl* txt_regime_{nullptr};
    wxTextCtrl* txt_address_{nullptr};
    wxTextCtrl* txt_postal_{nullptr};
    wxListCtrl* list_taxes_{nullptr};
    wxTextCtrl* txt_tax_name_{nullptr};
    wxTextCtrl* txt_tax_rate_{nullptr};
    wxButton* btn_tax_save_{nullptr};
    wxButton* btn_tax_toggle_{nullptr};
    ui::ChoiceField surcharge_choice_;
    wxTextCtrl* txt_surcharge_product_{nullptr};
    wxTextCtrl* txt_surcharge_unit_{nullptr};
    wxListCtrl* list_categories_{nullptr};
    ui::ChoiceField category_choice_;
    ui::NumericKeypad* keypad_{nullptr};
    ui::ChoiceField price_mode_choice_;
    wxStaticText* lbl_price_current_{nullptr};
    wxStaticText* lbl_price_example_{nullptr};
    contracts::PriceTaxMode saved_price_mode_{contracts::PriceTaxMode::Included};
};

} // namespace app::frontend

#endif // APP_FRONTEND_FISCAL_SETTINGS_DIALOG_HPP
