#ifndef APP_FRONTEND_CHECKOUT_FLOW_HPP
#define APP_FRONTEND_CHECKOUT_FLOW_HPP

#include <wx/wx.h>
#include <functional>
#include <optional>
#include <string>
#include "app/contracts/sale_service.hpp"
#include "app/services/mock_services.hpp"

namespace app::frontend {

// T18: flujo de cobro y de cancelación de pedido compartido por Venta y Catálogo visual.
// No hay copia del cobro en ninguna pantalla: ambas llaman a estas funciones.

enum class CheckoutOutcome {
    Cancelled,   // el cajero cerró el diálogo de cobro (o no había nada que cobrar)
    NoShift,     // no hay turno abierto (ya se avisó)
    Sold,        // venta confirmada (ya se mostró el ticket)
    Conflict,    // el servicio actualizó promociones: el carrito cambió
    Failed       // el servicio rechazó la venta (ya se mostró su mensaje)
};

// Abre el diálogo de cobro y confirma la venta. `idempotency_key` se crea al abrir el cobro y se reutiliza en cada
// reintento; se descarta tras una venta confirmada o un error definitivo (Conflict). `set_busy` (opcional) bloquea
// el botón Cobrar mientras se confirma.
CheckoutOutcome run_checkout(
    wxWindow* parent,
    const services::ServiceRegistry& services,
    std::string& idempotency_key,
    const std::function<void(bool)>& set_busy = {},
    std::optional<contracts::PaymentMethod> initial_method = std::nullopt
);

// Pide confirmación y vacía el carrito. Devuelve true si se vació.
bool run_cancel_order(wxWindow* parent, const services::ServiceRegistry& services, std::string& idempotency_key);

} // namespace app::frontend

#endif // APP_FRONTEND_CHECKOUT_FLOW_HPP
