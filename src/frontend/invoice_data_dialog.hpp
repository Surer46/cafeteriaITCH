#ifndef APP_FRONTEND_INVOICE_DATA_DIALOG_HPP
#define APP_FRONTEND_INVOICE_DATA_DIALOG_HPP

#include <wx/wx.h>
#include <memory>
#include <string>
#include "app/contracts/invoice_data_service.hpp"
#include "app/contracts/print_config_service.hpp"

namespace app::frontend {

// B22: «Datos para facturar» de una venta (vista previa, CSV, JSON, impresión) o de un rango (resumen, CSV, JSON).
// B24: en una venta, además, una línea con el cliente y el botón «Datos del cliente...».
// Los importes y textos son del servicio.
class InvoiceDataDialog : public wxDialog {
public:
    // Una venta.
    InvoiceDataDialog(wxWindow* parent, std::shared_ptr<contracts::IInvoiceDataService> service,
                      std::shared_ptr<contracts::IPrintConfigService> print_config, const std::string& folio);
    // Un rango de fechas.
    InvoiceDataDialog(wxWindow* parent, std::shared_ptr<contracts::IInvoiceDataService> service, const std::string& from_date,
                      const std::string& to_date);

private:
    void build(const wxString& heading);
    void on_save(contracts::InvoiceFormat format);
    void on_print();
    void show_message(const wxString& text, bool is_error);
    // Vuelve a pedir la vista previa y el cliente de la venta.
    bool refresh_sale();
    void on_receiver();

    std::shared_ptr<contracts::IInvoiceDataService> service_;
    std::shared_ptr<contracts::IPrintConfigService> print_config_;
    std::string folio_, from_, to_;
    wxTextCtrl* txt_preview_{nullptr};
    wxStaticText* lbl_message_{nullptr};
    wxButton* btn_csv_{nullptr};
    wxButton* btn_json_{nullptr};
    wxButton* btn_print_{nullptr};
    wxStaticText* lbl_client_{nullptr};
    wxButton* btn_client_{nullptr};
};

} // namespace app::frontend

#endif // APP_FRONTEND_INVOICE_DATA_DIALOG_HPP
