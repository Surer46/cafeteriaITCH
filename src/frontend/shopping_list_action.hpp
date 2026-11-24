#ifndef APP_FRONTEND_SHOPPING_LIST_ACTION_HPP
#define APP_FRONTEND_SHOPPING_LIST_ACTION_HPP

#include <wx/wx.h>
#include <memory>
#include <vector>
#include "app/contracts/inventory_service.hpp"
#include "app/contracts/print_config_service.hpp"

namespace app::frontend {

// B19: acción compartida por Inventario > Existencias e Inventario > Ingredientes.

// Botón «Imprimir lista de compras» (secundario, alto táctil o estándar, ancho medido con su texto).
wxButton* create_shopping_list_button(wxWindow* parent, int btn_h_logical);

// Pide la lista al servicio. Si falla, muestra su mensaje y no abre nada; si no hay ingredientes en poco ni agotados,
// avisa y no imprime; si hay, abre el diálogo de impresión existente con la configuración de impresión del equipo.
void print_shopping_list(
    wxWindow* parent,
    const std::shared_ptr<contracts::IInventoryService>& inventory_service,
    const std::shared_ptr<contracts::IPrintConfigService>& print_config_service);

// Acomoda una fila de encabezado: los controles de `left` a la izquierda y los de `right` a la derecha en la misma
// fila; si no caben en `available_px`, los de `right` bajan a su propia fila (alineados a la derecha). Nada se corta.
// `row_a` y `row_b` son las dos filas (sizers horizontales) dentro de `box`; los controles ya existen.
void layout_header_row(
    wxBoxSizer* box,
    wxBoxSizer* row_a,
    wxBoxSizer* row_b,
    const std::vector<wxWindow*>& left,
    const std::vector<wxWindow*>& right,
    int available_px,
    int left_gap_px,
    int right_gap_px);

} // namespace app::frontend

#endif // APP_FRONTEND_SHOPPING_LIST_ACTION_HPP
