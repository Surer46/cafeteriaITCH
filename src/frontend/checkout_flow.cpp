#include "src/frontend/checkout_flow.hpp"
#include "src/frontend/checkout_dialog.hpp"
#include "src/frontend/ticket_print_dialog.hpp"
#include <chrono>

namespace app::frontend {

CheckoutOutcome run_checkout(
    wxWindow* parent,
    const services::ServiceRegistry& services,
    std::string& idempotency_key,
    const std::function<void(bool)>& set_busy,
    std::optional<contracts::PaymentMethod> initial_method
) {
    if (!services.cart_service || !services.sale_service) return CheckoutOutcome::Cancelled;

    // El carrito vive en el servicio: es la fuente de verdad en cualquiera de las dos pantallas.
    auto cart_res = services.cart_service->get_cart();
    if (!cart_res.is_success()) return CheckoutOutcome::Cancelled;
    if (cart_res.value().items.empty()) {
        wxMessageBox(wxT("No hay artículos en el carrito para cobrar."), wxT("Carrito Vacío"), wxOK | wxICON_WARNING, parent);
        return CheckoutOutcome::Cancelled;
    }

    // 1. Revalidar turno activo antes de abrir el diálogo de cobro
    if (services.shift_service) {
        auto shift_res = services.shift_service->get_current_shift();
        if (!shift_res.is_success()) {
            wxMessageBox(
                wxT("No hay un turno de caja abierto para registrar ventas.\n"
                    "Debe abrir un turno primero desde 'Caja y Reportes > Caja y turnos'."),
                wxT("Turno Cerrado"),
                wxOK | wxICON_WARNING,
                parent
            );
            return CheckoutOutcome::NoShift;
        }
    }

    contracts::Money total = cart_res.value().total;
    contracts::Money discount = cart_res.value().discount;

    {
        CheckoutDialog dlg(parent, total, discount, services.sale_service, initial_method);
        if (dlg.ShowModal() != wxID_OK) {
            return CheckoutOutcome::Cancelled;
        }

        // 2. Clave de idempotencia estable para este cobro (se conserva entre reintentos)
        if (idempotency_key.empty()) {
            auto now_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count();
            idempotency_key = "pos-sale-" + std::to_string(now_ms);
        }

        // 3. Bloquear el botón Cobrar para impedir dobles clics
        if (set_busy) set_busy(true);
        auto sale_res = services.sale_service->confirm_sale(
            dlg.get_payment_method(),
            dlg.get_cash_received(),
            idempotency_key
        );
        if (set_busy) set_busy(false);

        if (!sale_res.is_success()) {
            if (sale_res.error_code() == contracts::ErrorCode::Conflict) {
                idempotency_key.clear();
                wxMessageBox(
                    wxString::FromUTF8(sale_res.error_message().c_str()),
                    wxT("Promociones Actualizadas"),
                    wxOK | wxICON_WARNING,
                    parent
                );
                return CheckoutOutcome::Conflict;
            }
            wxMessageBox(
                wxString::Format(wxT("Error al confirmar venta: %s"), wxString::FromUTF8(sale_res.error_message().c_str())),
                wxT("Fallo al Cobrar"),
                wxOK | wxICON_ERROR,
                parent
            );
            return CheckoutOutcome::Failed;
        }

        // Cobro exitoso: reiniciar la clave de idempotencia
        idempotency_key.clear();
        const auto conf = sale_res.value();

        // T20: abrir cajón de dinero si el pago fue en efectivo y está habilitado en configuración.
        // Una falla nunca revierte ni bloquea la venta: se informa en aviso no modal y queda en bitácora.
        std::string drawer_warning;
        if (dlg.get_payment_method() == contracts::PaymentMethod::Efectivo && services.print_config_service) {
            auto drawer_res = services.print_config_service->open_cash_drawer(
                contracts::CashDrawerTrigger::Sale,
                conf.folio
            );
            if (!drawer_res.is_success()) {
                drawer_warning = "Aviso de cajón de dinero: " + drawer_res.error_message() +
                                 " La venta quedó registrada correctamente.";
            }
        }

        // Ticket inmutable de la venta confirmada
        auto ticket_res = services.sale_service->get_ticket(conf.folio);
        if (ticket_res.is_success()) {
            contracts::PrinterStationConfig print_cfg;
            if (services.print_config_service) {
                auto cfg_res = services.print_config_service->get_station_config();
                if (cfg_res.is_success()) {
                    print_cfg = cfg_res.value();
                }
            }
            TicketPrintDialog print_dlg(parent, ticket_res.value(), print_cfg, drawer_warning);
            print_dlg.ShowModal();
        } else {
            wxString msg = wxString::Format(wxT("¡Venta confirmada exitosamente con Folio %s!\nTotal: %s\nCambio: %s"),
                wxString::FromUTF8(conf.folio.c_str()),
                wxString::FromUTF8(conf.total.to_string().c_str()),
                wxString::FromUTF8(conf.change.to_string().c_str()));
            if (!drawer_warning.empty()) {
                msg += wxT("\n\n") + wxString::FromUTF8(drawer_warning.c_str());
            }
            wxMessageBox(
                msg,
                wxT("Venta Registrada"),
                wxOK | wxICON_INFORMATION,
                parent
            );
        }
    }
    return CheckoutOutcome::Sold;
}

bool run_cancel_order(wxWindow* parent, const services::ServiceRegistry& services, std::string& idempotency_key) {
    if (!services.cart_service) return false;
    auto cart_res = services.cart_service->get_cart();
    if (cart_res.is_success() && cart_res.value().items.empty()) {
        wxMessageBox(wxT("El carrito ya está vacío."), wxT("Aviso"), wxOK | wxICON_INFORMATION, parent);
        return false;
    }

    int ans = wxMessageBox(
        wxT("¿Deseas cancelar y vaciar la orden actual sin cobrar?"),
        wxT("Confirmar Cancelación de Pedido"),
        wxYES_NO | wxICON_QUESTION,
        parent
    );
    if (ans != wxYES) return false;

    auto res = services.cart_service->clear_cart();
    if (!res.is_success()) {
        wxMessageBox(
            wxString::Format(wxT("Error al cancelar orden: %s"), wxString::FromUTF8(res.error_message().c_str())),
            wxT("Error"),
            wxOK | wxICON_ERROR,
            parent
        );
        return false;
    }

    idempotency_key.clear();
    return true;
}

} // namespace app::frontend
