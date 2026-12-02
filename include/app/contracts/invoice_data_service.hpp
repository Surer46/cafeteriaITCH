#ifndef APP_CONTRACTS_INVOICE_DATA_SERVICE_HPP
#define APP_CONTRACTS_INVOICE_DATA_SERVICE_HPP

#include <cstdint>
#include <string>
#include <vector>
#include "app/contracts/result.hpp"
#include "app/contracts/money.hpp"
#include "app/contracts/sale_service.hpp"
#include "app/contracts/tax_service.hpp"

namespace app::contracts {

// ---------------------------------------------------------------------------------------------------------------
// B22: «Datos para facturar» de una venta o de un rango de fechas (factura global). No se envía nada a ningún
// servicio: se exporta a CSV o JSON (docs/formato-datos-factura.md) o se imprime en la térmica. Los importes salen
// de lo guardado en cada venta. Los reembolsos van aparte, sin restarlos del importe, la base ni el impuesto.
// ---------------------------------------------------------------------------------------------------------------

enum class InvoiceFormat { Csv, Json };

// De dónde sale el emisor: guardado en la venta; la configuración de hoy (la venta no guardó); ninguno; o varios
// distintos dentro de un rango.
enum class IssuerOrigin { Sale, CurrentConfig, None, Mixed };

// Si los conceptos de la venta tienen desglose de impuesto: todos, algunos o ninguno.
enum class BreakdownStatus { Complete, Partial, None };

struct InvoiceTaxDto {
    std::string name;
    std::int64_t rate_bp{0};
    Money base{Money::zero()};
    Money tax{Money::zero()};
};

struct InvoiceConceptDto {
    bool is_card_surcharge{false};
    std::string description;
    std::string product_key;
    std::string unit_key;
    std::int64_t quantity{1};
    Money unit_price{Money::zero()};
    Money gross{Money::zero()};      // cantidad × precio
    Money discount{Money::zero()};   // promociones y descuento autorizado
    Money amount{Money::zero()};     // lo pagado por el concepto (impuesto incluido)
    bool has_tax{false};
    InvoiceTaxDto tax;               // válido solo si has_tax; base + tax = amount
    std::int64_t refunded_quantity{0};
    Money refunded_amount{Money::zero()};
    Money refunded_base{Money::zero()};
    Money refunded_tax{Money::zero()};
};

struct InvoiceTotalsDto {
    Money amount{Money::zero()};
    Money base{Money::zero()};
    Money tax{Money::zero()};
    Money untaxed{Money::zero()};              // importe de los conceptos sin desglose
    Money refunded{Money::zero()};
    Money net_after_refunds{Money::zero()};    // amount - refunded
};

// B24: datos del cliente que pide la factura (receptor). Son opcionales y por venta; si se capturan, el nombre del
// identificador, el identificador y el nombre o razón social son obligatorios. Sin reglas de ningún país. Son datos
// personales: no van a la bitácora.
struct InvoiceReceiverDto {
    std::string tax_id_label;   // 2 a 20
    std::string tax_id;         // 3 a 30: letras, números y marcas de cualquier escritura, espacio, - . / &
    std::string legal_name;     // nombre o razón social, 1 a 150
    std::string postal_code;    // opcional, hasta 12
    std::string tax_regime;     // opcional, hasta 100
    std::string invoice_use;    // uso o motivo de la factura, opcional, hasta 100
    std::string email;          // opcional, hasta 254
    bool can_delete{false};     // solo al leer: si la cuenta actual puede borrarlos

    bool empty() const {
        return tax_id_label.empty() && tax_id.empty() && legal_name.empty() && postal_code.empty() && tax_regime.empty() &&
               invoice_use.empty() && email.empty();
    }
};

struct InvoiceSaleDto {
    std::string folio;
    std::string created_at;
    std::string payment_method;   // EFECTIVO, TARJETA o TRANSFERENCIA
    BreakdownStatus breakdown{BreakdownStatus::None};
    // B25: la venta se hizo con precios sin impuesto. Entonces bruto y descuento de cada concepto son a precio de lista
    // (antes de impuesto) y importe = bruto − descuento + impuesto agregado; en el modo incluido, importe = bruto − descuento.
    bool taxes_added{false};
    IssuerOrigin issuer_origin{IssuerOrigin::None};
    FiscalDataDto issuer;
    bool has_receiver{false};       // B24
    InvoiceReceiverDto receiver;    // válido solo si has_receiver
    std::vector<InvoiceConceptDto> concepts;
    InvoiceTotalsDto totals;
};

struct InvoiceDataDto {
    bool is_range{false};
    std::string folio;       // venta
    std::string from_date;   // rango
    std::string to_date;
    std::string generated_at;
    IssuerOrigin issuer_origin{IssuerOrigin::None};
    FiscalDataDto issuer;    // vacío si origen es None o Mixed
    std::vector<InvoiceSaleDto> sales;
    InvoiceTotalsDto totals;
    std::vector<InvoiceTaxDto> taxes;   // por (nombre, tasa), de la tasa mayor a la menor
};

struct InvoiceExportResultDto {
    std::string file_name;          // solo el nombre, sin carpeta
    std::int64_t sales_written{0};
    std::int64_t concepts_written{0};
};

class IInvoiceDataService {
public:
    virtual ~IInvoiceDataService() = default;

    // Una venta: pos.reprint o reports.view. Rango (AAAA-MM-DD, máximo 366 días): reports.view.
    virtual Result<InvoiceDataDto> get_sale_invoice_data(const std::string& folio) = 0;
    virtual Result<InvoiceDataDto> get_range_invoice_data(const std::string& from_date, const std::string& to_date) = 0;

    // Escriben a un temporal y renombran. Si el archivo existe y overwrite = false devuelven Conflict. Un rango sin
    // ventas produce un archivo válido en ceros. Bitácora INVOICE_DATA_EXPORTED (venta o rango y nombre del archivo).
    virtual Result<InvoiceExportResultDto> export_sale_invoice_data(const std::string& folio, InvoiceFormat format,
                                                                    const std::string& file_path, bool overwrite = false) = 0;
    virtual Result<InvoiceExportResultDto> export_range_invoice_data(const std::string& from_date, const std::string& to_date,
                                                                     InvoiceFormat format, const std::string& file_path,
                                                                     bool overwrite = false) = 0;

    // Comprobante «Datos para facturar» de una venta, para la vista previa y la impresora térmica.
    virtual Result<TicketDto> get_sale_invoice_document(const std::string& folio) = 0;

    // B24: receptor de una venta. Ver, capturar y corregir: pos.reprint o reports.view. Sin datos, get devuelve un
    // DTO vacío. Corregir reemplaza lo anterior (sin historial). Bitácora INVOICE_RECEIVER_SET, sin los datos.
    virtual Result<InvoiceReceiverDto> get_sale_receiver(const std::string& folio) = 0;
    virtual OperationResult set_sale_receiver(const std::string& folio, const InvoiceReceiverDto& receiver) = 0;
    // Borrar: reports.view. Bitácora INVOICE_RECEIVER_DELETED. Los respaldos y archivos ya hechos conservan el dato.
    virtual OperationResult delete_sale_receiver(const std::string& folio) = 0;
};

} // namespace app::contracts

#endif // APP_CONTRACTS_INVOICE_DATA_SERVICE_HPP
