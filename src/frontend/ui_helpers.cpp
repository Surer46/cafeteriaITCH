#include "src/frontend/ui_helpers.hpp"
#include "src/frontend/theme.hpp"
#include <algorithm>
#include <cctype>
#include <limits>
#include <wx/imaglist.h>
#include <wx/settings.h>

#ifdef __WXMSW__
#include <windows.h>
#include <commctrl.h>
#endif

namespace app::frontend::ui {

namespace {
const char* const kFieldBoxName = "itch_text_field_box";
}

int header_text_width(wxListCtrl* list, const wxString& text) {
#ifdef __WXMSW__
    HWND hdr = ListView_GetHeader(static_cast<HWND>(list->GetHWND()));
    if (hdr) {
        HFONT font = reinterpret_cast<HFONT>(::SendMessageW(hdr, WM_GETFONT, 0, 0));
        HDC dc = ::GetDC(hdr);
        if (dc) {
            HGDIOBJ old = font ? ::SelectObject(dc, font) : nullptr;
            SIZE sz{0, 0};
            ::GetTextExtentPoint32W(dc, text.wc_str(), static_cast<int>(text.length()), &sz);
            if (old) ::SelectObject(dc, old);
            ::ReleaseDC(hdr, dc);
            return sz.cx;
        }
    }
#endif
    int w = 0, h = 0;
    list->GetTextExtent(text, &w, &h);
    return w;
}

int header_height(wxListCtrl* list) {
#ifdef __WXMSW__
    HWND hdr = ListView_GetHeader(static_cast<HWND>(list->GetHWND()));
    RECT r{0, 0, 0, 0};
    if (hdr && ::GetWindowRect(hdr, &r)) {
        return static_cast<int>(r.bottom - r.top);
    }
#endif
    return Theme::px(list, 24);
}

bool has_vertical_scrollbar(wxListCtrl* list) {
#ifdef __WXMSW__
    return (::GetWindowLongPtr(static_cast<HWND>(list->GetHWND()), GWL_STYLE) & WS_VSCROLL) != 0;
#else
    (void)list;
    return false;
#endif
}

void distribute_list_columns(wxListCtrl* list, const std::vector<ColumnSpec>& columns, std::size_t flexible_index) {
    if (!list || columns.empty() || flexible_index >= columns.size()) return;

    // Ancho útil: área cliente SIN la barra vertical (visible ahora o necesaria con las filas actuales).
    const int sb_w = wxSystemSettings::GetMetric(wxSYS_VSCROLL_X, list);
    const wxSize client = list->GetClientSize();
    int full_w = client.GetWidth() + (has_vertical_scrollbar(list) ? sb_w : 0);
    if (full_w <= 50) {
        full_w = list->GetSize().GetWidth();
    }
    if (full_w <= 50) return;

    int row_h = Theme::px(list, Theme::is_touch() ? 42 : 20);
    const int rows = list->GetItemCount();
    if (rows > 0) {
        wxRect item_rect;
        if (list->GetItemRect(0, item_rect) && item_rect.GetHeight() > 0) {
            row_h = item_rect.GetHeight();
        }
    }
    const int rows_h = header_height(list) + rows * row_h;
    const bool needs_vbar = has_vertical_scrollbar(list) || (client.GetHeight() > 0 && rows_h > client.GetHeight());
    const int budget = full_w - (needs_vbar ? sb_w : 0) - std::max(2, Theme::px(list, 2));

    const int hpad = Theme::px(list, 16);
    const std::size_t n = columns.size();
    std::vector<int> want(n), floor_w(n);
    for (std::size_t i = 0; i < n; ++i) {
        const auto& c = columns[i];
        const int hdr = header_text_width(list, c.header) + hpad;
        const int floor_content = c.floor_content_px >= 0 ? c.floor_content_px : c.content_px;
        const int pad = Theme::px(list, c.content_pad);
        const int extra = Theme::px(list, c.extra_px);
        want[i] = std::max(hdr, c.content_px + pad + extra);
        floor_w[i] = std::max(hdr, floor_content + pad + extra);
    }
    const int flex_min = header_text_width(list, columns[flexible_index].header) + hpad;

    std::vector<int> width(n);
    int others = 0;
    for (std::size_t i = 0; i < n; ++i) {
        if (i == flexible_index) continue;
        width[i] = want[i];
        others += width[i];
    }
    // Si no queda lugar para el encabezado de la flexible, las demás ceden hasta su contenido protegido.
    int deficit = flex_min - (budget - others);
    for (std::size_t i = 0; i < n && deficit > 0; ++i) {
        if (i == flexible_index) continue;
        const int give = std::min(deficit, width[i] - floor_w[i]);
        if (give > 0) {
            width[i] -= give;
            deficit -= give;
        }
    }
    others = 0;
    for (std::size_t i = 0; i < n; ++i) {
        if (i != flexible_index) others += width[i];
    }
    width[flexible_index] = std::max(flex_min, budget - others);

    int total_applied = 0;
    for (std::size_t i = 0; i < n; ++i) {
        if (list->GetColumnWidth(static_cast<int>(i)) != width[i]) {
            list->SetColumnWidth(static_cast<int>(i), width[i]);
        }
        total_applied += width[i];
    }
#ifdef __WXMSW__
    if (total_applied <= list->GetClientSize().GetWidth()) {
        ::ShowScrollBar(static_cast<HWND>(list->GetHWND()), SB_HORZ, FALSE);
    }
#endif
}

void apply_touch_row_height(wxListCtrl* list) {
    if (!list) return;
    list->AssignImageList(new wxImageList(1, Theme::px(list, 42)), wxIMAGE_LIST_SMALL);
}

wxWindow* make_text_field(wxWindow* parent, wxTextCtrl*& out, int fixed_height, int fixed_width, const wxFont& font, long style) {
    const wxFont use_font = font.IsOk() ? font : Theme::get_font_body();
    const int phys_w = (fixed_width > 0) ? Theme::px(parent, fixed_width) : -1;
    if (fixed_height <= 0) {
        out = new wxTextCtrl(parent, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, style);
        out->SetFont(use_font);
        if (phys_w > 0) {
            out->SetMinSize(wxSize(phys_w, -1));
        }
        return out;
    }

    const int phys_h = Theme::px(parent, fixed_height);
    auto* box = new wxPanel(parent, wxID_ANY, wxDefaultPosition, wxSize(phys_w, phys_h), wxBORDER_SIMPLE);
    box->SetName(kFieldBoxName);
    box->SetBackgroundColour(Theme::ColorSurface);

    out = new wxTextCtrl(box, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE | style);
    out->SetFont(use_font);
    out->SetBackgroundColour(Theme::ColorSurface);

    // Alto del contenedor independiente del tema: nunca menor que el campo natural + 2.
    const int best_h = out->GetBestSize().GetHeight();
    const int box_h = std::max(phys_h, best_h + Theme::px(box, 2));
    box->SetMinSize(wxSize(phys_w, box_h));
    box->SetSize(wxSize(phys_w, box_h));

    auto* sz = new wxBoxSizer(wxVERTICAL);
    sz->AddStretchSpacer(1);
    sz->Add(out, 0, wxEXPAND | wxLEFT | wxRIGHT, Theme::px(box, 6));
    sz->AddStretchSpacer(1);
    box->SetSizer(sz);

    wxTextCtrl* edit = out;
    box->Bind(wxEVT_LEFT_DOWN, [edit](wxMouseEvent&) { edit->SetFocus(); });
    return box;
}

void set_text_field_enabled(wxTextCtrl* edit, bool enabled) {
    if (!edit) return;
    edit->Enable(enabled);
    wxWindow* parent = edit->GetParent();
    if (!parent || parent->GetName() != kFieldBoxName) return;
    // El campo deshabilitado se pinta con el color de control del sistema: el contenedor lo sigue
    // para que no se vea un recuadro gris dentro de un contenedor blanco.
    const wxColour bg = enabled ? Theme::ColorSurface : wxSystemSettings::GetColour(wxSYS_COLOUR_BTNFACE);
    edit->SetBackgroundColour(bg);
    parent->SetBackgroundColour(bg);
    edit->Refresh();
    parent->Refresh();
}

TouchComboBox::TouchComboBox(wxWindow* parent, wxWindowID id, const wxSize& size, const wxArrayString& choices)
    : wxOwnerDrawnComboBox(parent, id, wxEmptyString, wxDefaultPosition, size, choices, wxCB_READONLY) {}

wxCoord TouchComboBox::OnMeasureItem(size_t) const {
    return Theme::is_touch() ? Theme::px(this, 44) : -1;
}

void TouchComboBox::OnDrawItem(wxDC& dc, const wxRect& rect, int item, int flags) const {
    if (item == wxNOT_FOUND) return;
    const wxString text = GetString(static_cast<unsigned int>(item));
    wxCoord tw = 0;
    wxCoord th = 0;
    dc.GetTextExtent(text.empty() ? wxString(wxT("Ag")) : text, &tw, &th);
    const int y = rect.y + std::max(0, (rect.height - th) / 2);
    const int x = rect.x + ((flags & wxODCB_PAINTING_CONTROL) ? Theme::px(this, 8) : Theme::px(this, 10));
    dc.DrawText(text, x, y);
}

bool parse_quantity_to_base_units(
    const std::string& raw_text,
    const std::string& unit_code,
    std::int64_t& out_base,
    std::string& out_error) {
    std::size_t start = 0;
    while (start < raw_text.size() && std::isspace(static_cast<unsigned char>(raw_text[start]))) {
        ++start;
    }
    std::size_t end = raw_text.size();
    while (end > start && std::isspace(static_cast<unsigned char>(raw_text[end - 1]))) {
        --end;
    }
    const std::string trimmed = raw_text.substr(start, end - start);
    if (trimmed.empty()) {
        out_error = "Escribe una cantidad mayor que cero.";
        return false;
    }
    if (trimmed[0] == '-') {
        out_error = "La cantidad debe ser un número entero mayor que cero.";
        return false;
    }

    constexpr std::int64_t kMaxInt64 = std::numeric_limits<std::int64_t>::max();
    std::int64_t value = 0;
    for (unsigned char ch : trimmed) {
        if (ch < '0' || ch > '9') {
            out_error = "La cantidad debe ser un número entero mayor que cero.";
            return false;
        }
        const int digit = static_cast<int>(ch - '0');
        if (value > (kMaxInt64 - digit) / 10) {
            out_error = "La cantidad ingresada es demasiado grande.";
            return false;
        }
        value = value * 10 + digit;
    }
    if (value <= 0) {
        out_error = "La cantidad debe ser mayor que cero.";
        return false;
    }

    std::string unit_low;
    unit_low.reserve(unit_code.size());
    for (unsigned char ch : unit_code) {
        unit_low.push_back(static_cast<char>(std::tolower(ch)));
    }

    std::int64_t factor = 1;
    if (unit_low == "g" || unit_low == "gr" || unit_low == "l" || unit_low == "lt" ||
        unit_low == "litro" || unit_low == "litros") {
        factor = 1000;
    } else if (unit_low == "kg") {
        factor = 1000000;
    } else if (unit_low == "ml" || unit_low == "pz" || unit_low == "pieza" ||
               unit_low == "piezas" || unit_low == "u" || unit_low == "unidades") {
        factor = 1;
    } else {
        out_error = "Elige una unidad válida.";
        return false;
    }

    if (value > kMaxInt64 / factor) {
        out_error = "La cantidad ingresada es demasiado grande para guardarse.";
        return false;
    }
    out_base = value * factor;
    return true;
}

void style_tile_button(
    wxButton* btn,
    const wxString& label,
    const std::string& icon_name,
    TileTone tone,
    int min_w_log,
    int min_h_log,
    int icon_size_log,
    int pad_x_log,
    const wxFont& custom_font
) {
    if (!btn) return;

    wxColour bg = Theme::ColorSurface;
    wxColour fg = Theme::ColorTextSecondary;
    wxFontWeight default_weight = wxFONTWEIGHT_MEDIUM;

    switch (tone) {
        case TileTone::Neutral:
            bg = Theme::ColorSurface;
            fg = Theme::ColorTextSecondary;
            break;
        case TileTone::SubnavInactive:
            bg = Theme::ColorBorderSubtle;
            fg = Theme::ColorTextSecondary;
            break;
        case TileTone::Active:
            bg = Theme::ColorSurface;
            fg = Theme::ColorBrand;
            default_weight = wxFONTWEIGHT_BOLD;
            break;
        case TileTone::Brand:
            bg = Theme::ColorBrand;
            fg = Theme::ColorSurface;
            default_weight = wxFONTWEIGHT_BOLD;
            break;
        case TileTone::Success:
            bg = Theme::ColorSuccess;
            fg = Theme::ColorSurface;
            default_weight = wxFONTWEIGHT_BOLD;
            break;
        case TileTone::Destructive:
            bg = Theme::ColorSurface;
            fg = Theme::ColorError;
            default_weight = wxFONTWEIGHT_MEDIUM;
            break;
        case TileTone::Disabled:
            bg = Theme::ColorBorderSubtle;
            fg = Theme::ColorTextMuted;
            default_weight = wxFONTWEIGHT_MEDIUM;
            break;
        case TileTone::SidebarActive:
            bg = Theme::ColorSurface;
            fg = Theme::ColorBrandDeep;
            default_weight = wxFONTWEIGHT_BOLD;
            break;
        case TileTone::SidebarInactive:
            bg = wxColour(0x7F, 0x1D, 0x1D);
            fg = wxColour(0xFE, 0xE2, 0xE2);
            default_weight = wxFONTWEIGHT_NORMAL;
            break;
    }

    const wxFont font = custom_font.IsOk() ? custom_font : Theme::get_font_small(default_weight);
    btn->SetLabel(label);
    btn->SetFont(font);
    btn->SetBackgroundColour(bg);
    btn->SetForegroundColour(fg);

    const bool has_icon = !icon_name.empty();
    if (has_icon) {
        Theme::setup_button_icon(btn, icon_name, wxSize(icon_size_log, icon_size_log), fg);
        btn->SetBitmapPosition(wxTOP);
        btn->SetBitmapMargins(0, Theme::px(btn, 4));
    } else {
        btn->SetBitmap(wxNullBitmap);
    }

    // Medición real por cada renglón con la fuente aplicada (nunca recorta texto).
    int max_line_w = 0;
    int total_text_h = 0;
    wxArrayString lines = wxSplit(label, '\n');
    if (lines.empty() && !label.empty()) {
        lines.Add(label);
    }
    for (const auto& ln : lines) {
        int lw = 0, lh = 0;
        btn->GetTextExtent(ln, &lw, &lh, nullptr, nullptr, &font);
        max_line_w = std::max(max_line_w, lw);
        total_text_h += lh;
    }
    const int pad_x_px = Theme::px(btn, std::max(16, pad_x_log));
    const int icon_h_px = has_icon ? (Theme::px(btn, icon_size_log) + Theme::px(btn, 4)) : 0;
    // 12 lógicos (6 arriba + 6 abajo dentro del área cliente) + 2 px físicos fijos del borde nativo de botón Win32.
    const int pad_y_px = Theme::px(btn, 12) + 2;

    const int req_w = std::max(Theme::px(btn, min_w_log), max_line_w + pad_x_px);
    const int req_h = std::max(Theme::px(btn, min_h_log), icon_h_px + total_text_h + pad_y_px);

    btn->InvalidateBestSize();
    btn->SetMinSize(wxSize(req_w, req_h));
    btn->Refresh();
}

void style_disabled_button(wxButton* btn, int min_h_log) {
    if (!btn) return;
    btn->SetBackgroundColour(Theme::ColorBorderSubtle);
    btn->SetForegroundColour(Theme::ColorTextMuted);
    btn->SetFont(Theme::get_font_body(wxFONTWEIGHT_MEDIUM));
    btn->SetBitmap(wxNullBitmap);
    if (min_h_log > 0) {
        const wxSize cur = btn->GetMinSize();
        btn->SetMinSize(wxSize(cur.GetWidth(), std::max(cur.GetHeight(), Theme::px(btn, min_h_log))));
    }
    btn->Refresh();
}

} // namespace app::frontend::ui
