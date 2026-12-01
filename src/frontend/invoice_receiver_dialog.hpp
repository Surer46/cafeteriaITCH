#ifndef APP_FRONTEND_INVOICE_RECEIVER_DIALOG_HPP
#define APP_FRONTEND_INVOICE_RECEIVER_DIALOG_HPP

#include <wx/wx.h>
#include <memory>
#include <string>
#include "app/contracts/invoice_data_service.hpp"

namespace app::frontend {

// B24: datos del cliente que pide la factura de una venta. La interfaz no valida ni decide permisos: todo lo hace el
// servicio. EndModal(wxID_OK) si se guardaron o se quitaron.
class InvoiceReceiverDialog : public wxDialog {
public:
    InvoiceReceiverDialog(wxWindow* parent, std::shared_ptr<contracts::IInvoiceDataService> service, const std::string& folio);

    // Texto para avisar de lo que se hizo.
    const wxString& outcome() const { return outcome_; }

private:
    void on_save();
    void on_remove();
    void show_error(const std::string& message);

    std::shared_ptr<contracts::IInvoiceDataService> service_;
    std::string folio_;
    wxString outcome_;
    wxTextCtrl* txt_label_{nullptr};
    wxTextCtrl* txt_id_{nullptr};
    wxTextCtrl* txt_name_{nullptr};
    wxTextCtrl* txt_postal_{nullptr};
    wxTextCtrl* txt_regime_{nullptr};
    wxTextCtrl* txt_use_{nullptr};
    wxTextCtrl* txt_email_{nullptr};
    wxStaticText* lbl_error_{nullptr};
    wxButton* btn_save_{nullptr};
    wxButton* btn_remove_{nullptr};
};

} // namespace app::frontend

#endif // APP_FRONTEND_INVOICE_RECEIVER_DIALOG_HPP
