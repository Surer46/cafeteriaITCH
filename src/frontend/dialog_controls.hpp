#ifndef APP_FRONTEND_DIALOG_CONTROLS_HPP
#define APP_FRONTEND_DIALOG_CONTROLS_HPP

#include <wx/wx.h>
#include <algorithm>
#include <vector>
#include "src/frontend/theme.hpp"
#include "src/frontend/ui_helpers.hpp"

// B22: controles pequeños compartidos por los diálogos de impuestos y datos para facturar.
namespace app::frontend::ui {

inline wxStaticText* dialog_caption(wxWindow* parent, const wxString& text) {
    auto* label = new wxStaticText(parent, wxID_ANY, text);
    label->SetFont(Theme::get_font_body(wxFONTWEIGHT_BOLD));
    label->SetForegroundColour(Theme::ColorText);
    return label;
}

inline wxButton* dialog_action(wxWindow* parent, const wxString& text, int height, bool primary, int id = wxID_ANY) {
    auto* b = new wxButton(parent, id, text);
    if (primary) Theme::style_button_primary(b, height);
    else Theme::style_button_secondary(b, height);
    const int w = b->GetTextExtent(text).GetWidth() + Theme::px(b, 36);
    b->InvalidateBestSize();
    b->SetMinSize(wxSize(std::max(w, b->GetBestSize().GetWidth()), std::max(Theme::px(b, height), b->GetBestSize().GetHeight())));
    return b;
}

// Lista de solo lectura: wxChoice en Estándar y combo de filas altas en Táctil.
struct ChoiceField {
    wxWindow* window{nullptr};
    wxItemContainer* items{nullptr};

    void set(const wxArrayString& choices, int selected) {
        items->Clear();
        if (!choices.empty()) items->Append(choices);
        if (selected >= 0 && selected < static_cast<int>(choices.size())) items->SetSelection(selected);
    }
    int selected() const { return items->GetSelection(); }
};

inline ChoiceField make_choice_field(wxWindow* parent, int height_logical, int width_logical) {
    ChoiceField out;
    const wxSize size = Theme::px(parent, wxSize(width_logical, height_logical));
    if (Theme::is_touch()) {
        auto* combo = new TouchComboBox(parent, wxID_ANY, size, wxArrayString());
        out.window = combo;
        out.items = combo;
    } else {
        auto* choice = new wxChoice(parent, wxID_ANY, wxDefaultPosition, size);
        out.window = choice;
        out.items = choice;
    }
    out.window->SetFont(Theme::get_font_body());
    out.window->SetMinSize(size);
    return out;
}

} // namespace app::frontend::ui

#endif // APP_FRONTEND_DIALOG_CONTROLS_HPP
