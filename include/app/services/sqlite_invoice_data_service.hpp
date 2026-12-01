#ifndef APP_SERVICES_SQLITE_INVOICE_DATA_SERVICE_HPP
#define APP_SERVICES_SQLITE_INVOICE_DATA_SERVICE_HPP

#include <memory>
#include <string>
#include <vector>
#include "app/contracts/account_service.hpp"
#include "app/contracts/invoice_data_service.hpp"
#include "app/storage/sqlite_database.hpp"

namespace app::services {

// Datos para facturar (B22), leídos de las ventas guardadas. No envía nada a ningún servicio.
class SqliteInvoiceDataService : public contracts::IInvoiceDataService {
public:
    SqliteInvoiceDataService(storage::SqliteDatabase& db, std::shared_ptr<contracts::IAccountService> account_service);

    contracts::Result<contracts::InvoiceDataDto> get_sale_invoice_data(const std::string& folio) override;
    contracts::Result<contracts::InvoiceDataDto> get_range_invoice_data(const std::string& from_date, const std::string& to_date) override;
    contracts::Result<contracts::InvoiceExportResultDto> export_sale_invoice_data(
        const std::string& folio, contracts::InvoiceFormat format, const std::string& file_path, bool overwrite = false) override;
    contracts::Result<contracts::InvoiceExportResultDto> export_range_invoice_data(
        const std::string& from_date, const std::string& to_date, contracts::InvoiceFormat format, const std::string& file_path,
        bool overwrite = false) override;
    contracts::Result<contracts::TicketDto> get_sale_invoice_document(const std::string& folio) override;
    contracts::Result<contracts::InvoiceReceiverDto> get_sale_receiver(const std::string& folio) override;
    contracts::OperationResult set_sale_receiver(const std::string& folio, const contracts::InvoiceReceiverDto& receiver) override;
    contracts::OperationResult delete_sale_receiver(const std::string& folio) override;

private:
    // Cambia o borra el receptor de la venta dentro de una transacción con su bitácora (nullptr = borrar).
    contracts::OperationResult write_receiver(const std::string& folio, const contracts::InvoiceReceiverDto* receiver);
    // Ventas que cumplen la condición (folio o rango de fechas), con conceptos, emisor, receptor y totales.
    std::string load_sales(const std::string& where, const std::vector<std::string>& params, std::vector<contracts::InvoiceSaleDto>& out);
    contracts::Result<contracts::InvoiceExportResultDto> write(const contracts::InvoiceDataDto& data, contracts::InvoiceFormat format,
                                                              const std::string& file_path, bool overwrite);
    storage::SqliteDatabase& db_;
    std::shared_ptr<contracts::IAccountService> account_service_;
};

} // namespace app::services

#endif // APP_SERVICES_SQLITE_INVOICE_DATA_SERVICE_HPP
