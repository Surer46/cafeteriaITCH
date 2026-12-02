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
    const wxString& warning_box_text = wxEmptyString,
    bool default_confirm = false

    );

    // Aviso de un solo botón ("Aceptar") con el estilo de la aplicación.
    static void show_notice(
        wxWindow* parent,
        const wxString& title,
        const wxString& body,
        bool destructive = false
    );

    // Pregunta Sí/No con el estilo de la aplicación. Escape y el botón de cerrar devuelven false.
    static bool ask_yes_no(
        wxWindow* parent,
        const wxString& title,
        const wxString& body,
        bool destructive = false,
        bool default_yes = true
    );
};

} // namespace app::frontend

#endif // APP_FRONTEND_CONFIRM_ACTION_DIALOG_HPP
