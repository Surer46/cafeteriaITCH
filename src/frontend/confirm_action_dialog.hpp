#ifndef APP_FRONTEND_CONFIRM_ACTION_DIALOG_HPP
#define APP_FRONTEND_CONFIRM_ACTION_DIALOG_HPP

#include <wx/wx.h>
#include "src/frontend/theme.hpp"

namespace app::frontend {

// Diálogo de confirmación o aviso con el estilo de la aplicación (encabezado, recuadros opcionales de información y de
// advertencia, texto y botones Cancelar/Confirmar de 38 px en Estándar y 48 px en Táctil). Sin `cancel_label` es un aviso
// de un solo botón. Lo usan Respaldos y, desde B25, el cambio del modo de precios (su texto, a diferencia del de un
// wxMessageBox nativo, se puede leer en las pruebas y lleva el icono de la aplicación).
class ConfirmActionDialog final : public wxDialog {
public:
    ConfirmActionDialog(

    wxWindow* parent,
    const wxString& title,
    const wxString& heading,
    const wxString& body,
    const wxString& cancel_label,
    const wxString& confirm_label,
    bool destructive,
    const wxString& info_box_title = wxEmptyString,
    const wxString& info_box_body = wxEmptyString,
    const wxString& warning_box_text = wxEmptyString

    );
};

} // namespace app::frontend

#endif // APP_FRONTEND_CONFIRM_ACTION_DIALOG_HPP
