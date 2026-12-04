#include "src/frontend/pos_panel.hpp"
#include "src/frontend/checkout_dialog.hpp"
#include "src/frontend/checkout_flow.hpp"
#include "src/frontend/confirm_action_dialog.hpp"
#include "src/frontend/manual_discount_dialog.hpp"
#include "src/frontend/cart_summary_card.hpp"
#include "src/frontend/ticket_print_dialog.hpp"
#include "src/frontend/ticket_history_dialog.hpp"
#include "src/frontend/theme.hpp"
#include "src/frontend/ui_helpers.hpp"
#include <wx/statline.h>
#include <wx/imaglist.h>
#include <wx/dcclient.h>
#include <wx/settings.h>
#include <wx/wrapsizer.h>
#include <algorithm>
#include <chrono>

#ifdef _WIN32
#include <windows.h>
#endif

namespace app::frontend {

namespace {

std::string format_line_discount_text(const contracts::CartItemDto& item) {
    if (item.line_discount.cents() <= 0) {
        return "";
    }
    const std::string promo = item.promotion_name.empty() ? std::string("Descuento") : item.promotion_name;
    return promo + ": -" + item.line_discount.to_string();
}

} // namespace

PosPanel::PosPanel(
    wxWindow* parent,
    services::ServiceRegistry services
) : wxPanel(parent, wxID_ANY), services_(std::move(services)), scan_status_timer_(this, wxNewId()) {
    setup_ui();
    update_shift_display();
    load_catalog_products();
    refresh_cart();
    // specs.md:112 — al abrir Venta, enfocar la búsqueda para teclado o lector USB.
    CallAfter([this]() {
        if (!destroying_ && !IsBeingDeleted()) {
            focus_search();
        }
    });
}

PosPanel::~PosPanel() {
    destroying_ = true;
    scan_status_timer_.Stop();
    Unbind(wxEVT_SIZE, &PosPanel::on_size, this);
    if (list_items_) {
        list_items_->Unbind(wxEVT_LIST_ITEM_ACTIVATED, &PosPanel::on_item_activated, this);
    }
    if (keypad_) {
        keypad_->hide_keypad(false);
    }
    DestroyChildren();
}

void PosPanel::setup_ui() {
    SetBackgroundColour(Theme::ColorBackground);
    bool touch = Theme::is_touch();
    auto* main_sizer = new wxBoxSizer(wxHORIZONTAL);

    // =========================================================================
    // Columna Izquierda: Captura de Pedido, Búsqueda, Notas y Tabla de Artículos
    // =========================================================================
    left_box_ = new wxBoxSizer(wxVERTICAL);
    auto* left_box = left_box_;

    // Tarjeta superior para búsqueda, selección y notas
    auto* search_card = new CardPanel(this);
    auto* card_inner_sizer = new wxBoxSizer(wxVERTICAL);

    // ORDEN ESTRICTO DE CREACIÓN DE TEXTCTRL PARA TEST AUTOMATIZADO (edits[0], edits[1], edits[2]):
    // 1. txt_search_ en contenedor centrado verticalmente
    auto* search_box = new wxPanel(search_card, wxID_ANY, wxDefaultPosition, Theme::px(this, wxSize(touch ? 120 : 120, touch ? 48 : 32)), wxBORDER_SIMPLE);
    search_box->SetBackgroundColour(Theme::ColorSurface);
    txt_search_ = new wxTextCtrl(search_box, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE | wxTE_PROCESS_ENTER);
    txt_search_->SetHint(wxT("Buscar código o nombre..."));
    txt_search_->SetFont(touch ? Theme::get_font_body(wxFONTWEIGHT_MEDIUM) : Theme::get_font_body());
    txt_search_->SetBackgroundColour(Theme::ColorSurface);
    auto* search_box_sizer = new wxBoxSizer(wxVERTICAL);
    search_box_sizer->AddStretchSpacer(1);
    search_box_sizer->Add(txt_search_, 0, wxEXPAND | wxLEFT | wxRIGHT, Theme::px(this, 6));
    search_box_sizer->AddStretchSpacer(1);
    search_box->SetSizer(search_box_sizer);
    search_box->Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent&) {
        txt_search_->SetFocus();
    });

    // 2. txt_qty_ en contenedor centrado vertical y horizontalmente (elimina desfase superior en campos altos)
    auto* qty_box = new wxPanel(search_card, wxID_ANY, wxDefaultPosition, Theme::px(this, wxSize(touch ? 52 : 48, touch ? 48 : 32)), wxBORDER_SIMPLE);
    qty_box->SetBackgroundColour(Theme::ColorSurface);
    txt_qty_ = new wxTextCtrl(qty_box, wxID_ANY, wxT("1"), wxDefaultPosition, wxDefaultSize, wxBORDER_NONE | wxTE_CENTRE);
    txt_qty_->SetFont(Theme::get_font_body());
    txt_qty_->SetBackgroundColour(Theme::ColorSurface);
    auto* qty_box_sizer = new wxBoxSizer(wxVERTICAL);
    qty_box_sizer->AddStretchSpacer(1);
    qty_box_sizer->Add(txt_qty_, 0, wxEXPAND);
    qty_box_sizer->AddStretchSpacer(1);
    qty_box->SetSizer(qty_box_sizer);
    qty_box->Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent& evt) {
        evt.Skip();
        txt_qty_->SetFocus();
        txt_qty_->SelectAll();
    });

    // 3. txt_notes_ en contenedor centrado verticalmente
    auto* notes_box = new wxPanel(search_card, wxID_ANY, wxDefaultPosition, Theme::px(this, wxSize(-1, touch ? 48 : 32)), wxBORDER_SIMPLE);
    notes_box->SetBackgroundColour(Theme::ColorSurface);
    txt_notes_ = new wxTextCtrl(notes_box, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE | wxTE_PROCESS_ENTER);
    txt_notes_->SetHint(wxT("Nota de preparación (ej. sin hielo, con poca azúcar, para llevar...)"));
    txt_notes_->SetFont(touch ? Theme::get_font_body(wxFONTWEIGHT_MEDIUM) : Theme::get_font_body());
    txt_notes_->SetBackgroundColour(Theme::ColorSurface);
    auto* notes_box_sizer = new wxBoxSizer(wxVERTICAL);
    notes_box_sizer->AddStretchSpacer(1);
    notes_box_sizer->Add(txt_notes_, 0, wxEXPAND | wxLEFT | wxRIGHT, Theme::px(this, 8));
    notes_box_sizer->AddStretchSpacer(1);
    notes_box->SetSizer(notes_box_sizer);
    notes_box->Bind(wxEVT_LEFT_DOWN, [this](wxMouseEvent&) {
        txt_notes_->SetFocus();
    });

    // Botones stepper para cantidad: en Táctil cuadros >= 64 lógicos (ui::style_tile_button, T19/T19b).
    const int qty_btn_sz = touch ? 48 : 32;
    btn_qty_minus_ = new wxButton(search_card, wxID_ANY, wxT("−"), wxDefaultPosition, wxDefaultSize,
                                  touch ? wxBU_EXACTFIT : 0);
    btn_qty_plus_ = new wxButton(search_card, wxID_ANY, wxT("+"), wxDefaultPosition, wxDefaultSize,
                                 touch ? wxBU_EXACTFIT : 0);
    if (touch) {
        ui::style_tile_button(btn_qty_minus_, wxT("−"), "", ui::TileTone::Neutral, 64, 64, 0, 12,
                              Theme::get_font_title(wxFONTWEIGHT_BOLD));
        ui::style_tile_button(btn_qty_plus_, wxT("+"), "", ui::TileTone::Neutral, 64, 64, 0, 12,
                              Theme::get_font_title(wxFONTWEIGHT_BOLD));
    } else {
        Theme::style_button_secondary(btn_qty_minus_, qty_btn_sz);
        Theme::style_button_secondary(btn_qty_plus_, qty_btn_sz);
        btn_qty_minus_->SetFont(Theme::get_font_subtitle(wxFONTWEIGHT_BOLD));
        btn_qty_plus_->SetFont(Theme::get_font_subtitle(wxFONTWEIGHT_BOLD));
        Theme::ensure_button_min_size(btn_qty_minus_, qty_btn_sz, qty_btn_sz);
        Theme::ensure_button_min_size(btn_qty_plus_, qty_btn_sz, qty_btn_sz);
    }

    btn_qty_minus_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        long q = 1;
        txt_qty_->GetValue().ToLong(&q);
        if (q > 1) {
            txt_qty_->SetValue(wxString::Format(wxT("%ld"), q - 1));
        }
    });
    btn_qty_plus_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        long q = 1;
        txt_qty_->GetValue().ToLong(&q);
        if (q + 1 <= 999999) {
            txt_qty_->SetValue(wxString::Format(wxT("%ld"), q + 1));
        }
    });

    // Otros controles de la tarjeta
    btn_search_ = new wxButton(search_card, wxID_ANY, wxT("Buscar"));
    Theme::style_button_secondary(btn_search_, qty_btn_sz);
    Theme::setup_button_icon(btn_search_, "search", wxSize(touch ? 20 : 16, touch ? 20 : 16), Theme::ColorTextSecondary);
    Theme::ensure_button_min_size(btn_search_, touch ? 100 : 90, qty_btn_sz);

    choice_products_ = new wxOwnerDrawnComboBox(
        search_card,
        wxID_ANY,
        wxEmptyString,
        wxDefaultPosition,
        Theme::px(this, wxSize(-1, qty_btn_sz)),
        0,
        nullptr,
        wxCB_READONLY
    );
    choice_products_->SetFont(Theme::get_font_body());
    choice_products_->SetMinSize(Theme::px(this, wxSize(120, qty_btn_sz)));
    // El texto del producto elegido también queda como nombre de la ventana nativa: lo leen los lectores de pantalla
    // y la prueba GUI de B26 (el desplegable propio no expone su texto de otra forma).
    choice_products_->Bind(wxEVT_COMBOBOX, [this](wxCommandEvent& event) {
        choice_products_->SetLabel(choice_products_->GetString(event.GetSelection()));
        event.Skip();
    });

    auto* lbl_qty = new wxStaticText(search_card, wxID_ANY, wxT("Cant:"));
    lbl_qty->SetFont(Theme::get_font_body(wxFONTWEIGHT_MEDIUM));
    lbl_qty->SetForegroundColour(Theme::ColorTextSecondary);

    // Etiqueta limpia sin + textual repetido y un único icono Material add
    const int add_btn_h = touch ? 48 : 36;
    btn_add_ = new wxButton(search_card, wxID_ANY, wxT("Agregar al Carrito"));
    Theme::style_button_primary(btn_add_, add_btn_h);
    Theme::setup_button_icon(btn_add_, "add", wxSize(18, 18), Theme::ColorSurface);
    Theme::ensure_button_min_size(btn_add_, touch ? 175 : 180, add_btn_h);

    // Distribución en 3 filas (Estándar y Táctil): notas en su propia fila (>= 350 log en 1200x720 Táctil).
    const int row_gap = Theme::px(this, 6);
    auto* search_row = new wxBoxSizer(wxHORIZONTAL);
    search_row->Add(search_box, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, row_gap);
    search_row->Add(btn_search_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, row_gap);
    search_row->Add(choice_products_, 2, wxALIGN_CENTER_VERTICAL);
    card_inner_sizer->Add(search_row, 0, wxEXPAND | wxBOTTOM, row_gap);

    // Fila 2: Notas específicas de preparación (ancho completo en ambos perfiles)
    auto* notes_row = new wxBoxSizer(wxHORIZONTAL);
    notes_row->Add(notes_box, 1, wxALIGN_CENTER_VERTICAL);
    card_inner_sizer->Add(notes_row, 0, wxEXPAND | wxBOTTOM, row_gap);

    // Fila 3: Steppers de cantidad [−] [ 1 ] [+] y Botón Agregar
    if (touch) {
        lbl_qty->Hide();
        auto* row3 = new wxBoxSizer(wxHORIZONTAL);
        row3->Add(btn_qty_minus_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, Theme::px(this, 6));
        row3->Add(qty_box, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, Theme::px(this, 6));
        row3->Add(btn_qty_plus_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, Theme::px(this, 10));
        row3->Add(btn_add_, 0, wxALIGN_CENTER_VERTICAL);
        card_inner_sizer->Add(row3, 0, wxEXPAND);
    } else {
        auto* qty_add_row = new wxWrapSizer(wxHORIZONTAL, wxREMOVE_LEADING_SPACES);
        auto* qty_group = new wxBoxSizer(wxHORIZONTAL);
        qty_group->Add(lbl_qty, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, Theme::px(this, 4));
        qty_group->Add(btn_qty_minus_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, Theme::px(this, 3));
        qty_group->Add(qty_box, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, Theme::px(this, 3));
        qty_group->Add(btn_qty_plus_, 0, wxALIGN_CENTER_VERTICAL);
        qty_add_row->Add(qty_group, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT | wxBOTTOM, Theme::px(this, 4));
        qty_add_row->Add(btn_add_, 0, wxALIGN_CENTER_VERTICAL | wxBOTTOM, Theme::px(this, 2));
        card_inner_sizer->Add(qty_add_row, 0, wxEXPAND);
    }

    auto* search_card_outer = new wxBoxSizer(wxVERTICAL);
    search_card_pad_item_ = search_card_outer->Add(card_inner_sizer, 1, wxEXPAND | wxALL, Theme::px(this, 16));
    search_card->SetSizer(search_card_outer);
    left_box->Add(search_card, 0, wxEXPAND | wxBOTTOM, Theme::px(this, touch ? 6 : 10));

    // Tabla de líneas de venta (ListCtrl)
    list_items_ = new wxListCtrl(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxLC_REPORT | wxLC_SINGLE_SEL);
    list_items_->SetFont(Theme::get_font_body());

    // Altura de fila de la tabla del carrito >= 42 px lógicos en Touch mediante ImageList (B29a: el usuario
    // eligió 42, igual que las demás tablas; al 125 % la fila pasa de 51 a 53 px).
    auto* img_list = new wxImageList(1, Theme::px(list_items_, touch ? 42 : 24));
    list_items_->AssignImageList(img_list, wxIMAGE_LIST_SMALL);

    wxClientDC list_dc(list_items_);
    list_dc.SetFont(list_items_->GetFont());
    auto calc_col_width = [&](const wxString& title, int min_pad_logical, int fallback_w_logical) {
        int tw = 0, th = 0;
        list_dc.GetTextExtent(title, &tw, &th);
        return std::max(tw + Theme::px(list_items_, min_pad_logical), Theme::px(list_items_, fallback_w_logical));
    };

    const int header_pad_logical = touch ? 18 : 14;
    // Ancho mínimo de SKU calculado con GetTextExtent del SKU más largo ("BAG-01")
    // más ancho de imagen (1px) y padding/reserva nativa de icono en SysListView32
    int sku_sample_w = 0, sku_sample_h = 0;
    list_dc.GetTextExtent(wxT("BAG-01"), &sku_sample_w, &sku_sample_h);
    int img_and_native_pad = Theme::px(list_items_, touch ? 30 : 26);
    int col_sku = std::max(calc_col_width(wxT("SKU"), header_pad_logical, touch ? 55 : 50), sku_sample_w + 1 + img_and_native_pad);

    int col_cant = calc_col_width(wxT("Cant."), header_pad_logical + 2, touch ? 52 : 48);
    int col_subtotal = calc_col_width(wxT("Subtotal"), header_pad_logical + 4, touch ? 74 : 70);
    int col_descuento = calc_col_width(wxT("Descuento"), header_pad_logical + 4, touch ? 110 : 100);
    int col_total = calc_col_width(wxT("Total"), header_pad_logical + 4, touch ? 68 : 64);
    int col_prod = Theme::px(list_items_, touch ? 120 : 115);
    int col_notas = Theme::px(list_items_, touch ? 85 : 80);

    list_items_->InsertColumn(0, wxT("SKU"), wxLIST_FORMAT_LEFT, col_sku);
    list_items_->InsertColumn(1, wxT("Producto"), wxLIST_FORMAT_LEFT, col_prod);
    list_items_->InsertColumn(2, wxT("Notas"), wxLIST_FORMAT_LEFT, col_notas);
    list_items_->InsertColumn(3, wxT("Cant."), wxLIST_FORMAT_RIGHT, col_cant);
    list_items_->InsertColumn(4, wxT("Subtotal"), wxLIST_FORMAT_RIGHT, col_subtotal);
    list_items_->InsertColumn(5, wxT("Descuento"), wxLIST_FORMAT_LEFT, col_descuento);
    list_items_->InsertColumn(6, wxT("Total"), wxLIST_FORMAT_RIGHT, col_total);
    list_items_->SetMinSize(Theme::px(list_items_, wxSize(250, touch ? 80 : 100)));

    left_box->Add(list_items_, 1, wxEXPAND | wxBOTTOM, Theme::px(this, touch ? 6 : 6));

    lbl_cart_line_detail_ = new wxStaticText(this, wxID_ANY, wxEmptyString);
    lbl_cart_line_detail_->SetFont(Theme::get_font_small(wxFONTWEIGHT_MEDIUM));
    lbl_cart_line_detail_->SetForegroundColour(Theme::ColorTextSecondary);
    lbl_cart_line_detail_->Hide();
    left_box->Add(lbl_cart_line_detail_, 0, wxEXPAND | wxBOTTOM, Theme::px(this, touch ? 8 : 6));

    // Fila inferior de tabla: Acciones contextuales y barra fija al pie en Táctil (cuadros >= 64 lógicos)
    wxSizer* table_actions_wrap = touch
        ? static_cast<wxSizer*>(new wxBoxSizer(wxHORIZONTAL))
        : static_cast<wxSizer*>(new wxWrapSizer(wxHORIZONTAL, wxREMOVE_LEADING_SPACES));
    const int act_gap = Theme::px(this, 6);

    if (touch) {
        btn_edit_qty_ = new wxButton(this, wxID_ANY, wxT("Editar\ncantidad"), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
        ui::style_tile_button(btn_edit_qty_, wxT("Editar\ncantidad"), "edit", ui::TileTone::Neutral, 64, 64, 16, 16);

        btn_edit_notes_ = new wxButton(this, wxID_ANY, wxT("Editar\nnota"), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
        ui::style_tile_button(btn_edit_notes_, wxT("Editar\nnota"), "sticky_note_2", ui::TileTone::Neutral, 64, 64, 16, 16);

        btn_remove_item_ = new wxButton(this, wxID_ANY, wxT("Quitar\nlínea"), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
        ui::style_tile_button(btn_remove_item_, wxT("Quitar\nlínea"), "delete", ui::TileTone::Destructive, 64, 64, 16, 16);

        btn_cancel_order_ = new wxButton(this, wxID_ANY, wxT("Cancelar\npedido"), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
        ui::style_tile_button(btn_cancel_order_, wxT("Cancelar\npedido"), "cancel", ui::TileTone::Neutral, 64, 64, 16, 16);
        btn_cancel_order_->SetToolTip(wxT("Vaciar el carrito actual sin cobrar"));

        btn_more_actions_ = new wxButton(this, wxID_ANY, wxT("Más\nacciones"), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
        ui::style_tile_button(btn_more_actions_, wxT("Más\nacciones"), "more_horiz", ui::TileTone::Neutral, 64, 64, 16, 16);

        // Igualar altura de toda la fila de cuadros
        int tile_h = Theme::px(this, 64);
        for (wxButton* b : {btn_edit_qty_, btn_edit_notes_, btn_remove_item_, btn_cancel_order_, btn_more_actions_}) {
            tile_h = std::max(tile_h, b->GetMinHeight());
        }
        for (wxButton* b : {btn_edit_qty_, btn_edit_notes_, btn_remove_item_, btn_cancel_order_, btn_more_actions_}) {
            b->SetMinSize(wxSize(b->GetMinWidth(), tile_h));
        }

        table_actions_wrap->Add(btn_edit_qty_, 0, wxRIGHT, act_gap);
        table_actions_wrap->Add(btn_edit_notes_, 0, wxRIGHT, act_gap);
        table_actions_wrap->Add(btn_remove_item_, 0, wxRIGHT, act_gap);
        table_actions_wrap->Add(btn_cancel_order_, 0, wxRIGHT, act_gap);
        table_actions_wrap->Add(btn_more_actions_, 0, 0, 0);
    } else {
        const int action_btn_h = 34;

        btn_edit_qty_ = new wxButton(this, wxID_ANY, wxT("Editar cantidad"));
        Theme::style_button_secondary(btn_edit_qty_, action_btn_h);
        Theme::setup_button_icon(btn_edit_qty_, "edit", wxSize(16, 16), Theme::ColorTextSecondary);
        Theme::ensure_button_min_size(btn_edit_qty_, 145, action_btn_h);

        btn_edit_notes_ = new wxButton(this, wxID_ANY, wxT("Editar nota"));
        Theme::style_button_secondary(btn_edit_notes_, action_btn_h);
        Theme::setup_button_icon(btn_edit_notes_, "sticky_note_2", wxSize(16, 16), Theme::ColorTextSecondary);
        Theme::ensure_button_min_size(btn_edit_notes_, 125, action_btn_h);

        btn_remove_item_ = new wxButton(this, wxID_ANY, wxT("Quitar línea"));
        Theme::style_button_destructive(btn_remove_item_, action_btn_h);
        Theme::setup_button_icon(btn_remove_item_, "delete", wxSize(16, 16), Theme::ColorError);
        Theme::ensure_button_min_size(btn_remove_item_, 125, action_btn_h);

        btn_more_actions_ = new wxButton(this, wxID_ANY, wxT("Más acciones ▾"), wxDefaultPosition, wxDefaultSize);
        Theme::style_button_secondary(btn_more_actions_, action_btn_h);
        const wxSize more_icon_sz(18, 18);
        Theme::setup_button_icon(btn_more_actions_, "more_horiz", more_icon_sz, Theme::ColorTextSecondary);
        int more_tw = 0, more_th = 0;
        btn_more_actions_->GetTextExtent(btn_more_actions_->GetLabel(), &more_tw, &more_th);
        const int more_icon_margins = Theme::px(btn_more_actions_, 8) * 2;
        const int more_btn_padding = Theme::px(btn_more_actions_, 24);
        const int more_w = more_tw + Theme::px(btn_more_actions_, more_icon_sz.GetWidth()) + more_icon_margins + more_btn_padding;
        btn_more_actions_->InvalidateBestSize();
        const wxSize more_best = btn_more_actions_->GetBestSize();
        const int final_more_w = std::max(more_w, more_best.GetWidth());
        const int final_more_h = std::max(Theme::px(btn_more_actions_, action_btn_h), more_best.GetHeight());
        btn_more_actions_->SetMinSize(wxSize(final_more_w, final_more_h));
        btn_more_actions_->SetSize(wxSize(final_more_w, final_more_h));

        table_actions_wrap->Add(btn_edit_qty_, 0, wxRIGHT | wxBOTTOM, act_gap);
        table_actions_wrap->Add(btn_edit_notes_, 0, wxRIGHT | wxBOTTOM, act_gap);
        table_actions_wrap->Add(btn_remove_item_, 0, wxRIGHT | wxBOTTOM, act_gap);
        table_actions_wrap->Add(btn_more_actions_, 0, wxBOTTOM, act_gap);
    }
    left_box->Add(table_actions_wrap, 0, wxEXPAND);

    left_box->SetMinSize(Theme::px(this, wxSize(350, -1)));
    main_sizer->Add(left_box, 1, wxEXPAND | wxRIGHT, Theme::px(this, touch ? 16 : 14));

    // =========================================================================
    // Columna Derecha: CUENTA ACTUAL (Tarjeta blanca Cupertino)
    // =========================================================================
    // T18/T19: la tarjeta «CUENTA ACTUAL» es la misma que usa el Catálogo visual (cart_summary_card).
    // En Táctil, Cancelar pedido ya vive en la barra fija inferior de Venta para conservar su orden estable.
    summary_card_ = new CartSummaryCard(this, false, !touch);
    auto* account_card = summary_card_;
    lbl_shift_status_ = summary_card_->shift_label();
    lbl_total_val_ = summary_card_->total_label();
    btn_checkout_ = summary_card_->checkout_button();
    if (!touch) {
        btn_cancel_order_ = summary_card_->cancel_button();
    }

    // T20: aviso no modal de escaneo en la columna derecha bajo la cuenta (nunca resta alto a la tabla del carrito).
    pnl_scan_status_ = new wxPanel(this, wxID_ANY);
    pnl_scan_status_->SetBackgroundColour(Theme::ColorErrorSoft);
    auto* scan_status_sizer = new wxBoxSizer(wxVERTICAL);
    lbl_scan_status_ = new wxStaticText(pnl_scan_status_, wxID_ANY, wxEmptyString);
    lbl_scan_status_->SetFont(Theme::get_font_small(wxFONTWEIGHT_BOLD));
    lbl_scan_status_->SetForegroundColour(Theme::ColorError);
    scan_status_sizer->Add(lbl_scan_status_, 1, wxEXPAND | wxALL, Theme::px(this, 8));
    pnl_scan_status_->SetSizer(scan_status_sizer);
    pnl_scan_status_->Hide();

    auto* right_col = new wxBoxSizer(wxVERTICAL);
    right_col->Add(account_card, 1, wxEXPAND);
    right_col->Add(pnl_scan_status_, 0, wxEXPAND | wxTOP, Theme::px(this, 6));
    main_sizer->Add(right_col, 0, wxEXPAND);

    SetSizer(main_sizer);

    // Eventos
    btn_search_->Bind(wxEVT_BUTTON, &PosPanel::on_search, this);
    txt_search_->Bind(wxEVT_TEXT_ENTER, &PosPanel::on_search_enter, this);
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
        if (!destroying_ && !IsBeingDeleted()) hide_scan_status();
    }, scan_status_timer_.GetId());
    btn_add_->Bind(wxEVT_BUTTON, &PosPanel::on_add_item, this);
    txt_notes_->Bind(wxEVT_TEXT_ENTER, &PosPanel::on_add_item, this);
    if (btn_cart_minus_) btn_cart_minus_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { on_step_selected_quantity(-1); });
    if (btn_cart_plus_) btn_cart_plus_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { on_step_selected_quantity(+1); });
    btn_remove_item_->Bind(wxEVT_BUTTON, &PosPanel::on_remove_selected_item, this);
    btn_edit_qty_->Bind(wxEVT_BUTTON, &PosPanel::on_edit_quantity, this);
    btn_edit_notes_->Bind(wxEVT_BUTTON, &PosPanel::on_edit_notes, this);
    btn_more_actions_->Bind(wxEVT_BUTTON, &PosPanel::on_more_actions, this);
    list_items_->Bind(wxEVT_LIST_ITEM_ACTIVATED, &PosPanel::on_item_activated, this);
    list_items_->Bind(wxEVT_LIST_ITEM_SELECTED, [this](wxListEvent&) { update_contextual_actions(); });
    list_items_->Bind(wxEVT_LIST_ITEM_DESELECTED, [this](wxListEvent&) { update_contextual_actions(); });
    if (btn_cancel_order_) btn_cancel_order_->Bind(wxEVT_BUTTON, &PosPanel::on_cancel_order, this);
    btn_checkout_->Bind(wxEVT_BUTTON, &PosPanel::on_checkout, this);
    summary_card_->set_direct_pay_handler([this](contracts::PaymentMethod method) {
        run_checkout_with_method(method);
    });
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { wxCommandEvent d; on_open_ticket_history(d); }, 1001);
    Bind(wxEVT_MENU, [this](wxCommandEvent&) { wxCommandEvent d; on_cancel_order(d); }, 1002);

    Bind(wxEVT_SIZE, &PosPanel::on_size, this);

    update_contextual_actions();

    if (touch) {
        keypad_ = new ui::NumericKeypad(this);
        keypad_->bind_field(
            txt_qty_,
            qty_box,
            false,
            search_card,
            [this, search_card, account_card]() {
                std::vector<wxRect> rects;
                auto add_rect = [&](wxWindow* w) {
                    if (!w || !w->IsShownOnScreen()) return;
                    rects.emplace_back(ScreenToClient(w->GetScreenPosition()), w->GetSize());
                };
                add_rect(search_card);
                add_rect(lbl_total_val_);
                add_rect(btn_checkout_);
                add_rect(btn_cancel_order_);
                // Evita invadir los controles de la columna de cuenta si hay holgura suficiente.
                if (GetClientSize().GetWidth() >= Theme::px(this, 800)) {
                    add_rect(account_card);
                }
                return rects;
            }
        );
    }
}

void PosPanel::update_contextual_actions() {
    if (destroying_) return;
    long sel = list_items_->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
    bool has_sel = (sel >= 0 && sel < static_cast<long>(current_cart_items_.size()));

    if (btn_cart_minus_) btn_cart_minus_->Enable(has_sel);
    if (btn_cart_plus_) btn_cart_plus_->Enable(has_sel);
    if (btn_edit_qty_) btn_edit_qty_->Enable(has_sel);
    if (btn_edit_notes_) btn_edit_notes_->Enable(has_sel);
    if (btn_remove_item_) btn_remove_item_->Enable(has_sel);

    if (has_sel) {
        const auto& item = current_cart_items_[sel];
        if (btn_edit_qty_) btn_edit_qty_->SetToolTip(wxString::Format(wxT("Cambiar cantidad de '%s'"), wxString::FromUTF8(item.name.c_str())));
        if (btn_edit_notes_) btn_edit_notes_->SetToolTip(wxString::Format(wxT("Editar nota de '%s'"), wxString::FromUTF8(item.name.c_str())));
        if (btn_remove_item_) btn_remove_item_->SetToolTip(wxString::Format(wxT("Quitar '%s' del carrito"), wxString::FromUTF8(item.name.c_str())));

        if (lbl_cart_line_detail_) {
            std::string detail = item.name + " (" + std::to_string(item.quantity) + " x " +
                                 item.unit_price.to_string() + ") — Original: " + item.subtotal.to_string();
            const std::string disc = format_line_discount_text(item);
            if (!disc.empty()) {
                detail += " | " + disc;
                lbl_cart_line_detail_->SetForegroundColour(Theme::ColorSuccess);
            } else {
                lbl_cart_line_detail_->SetForegroundColour(Theme::ColorTextSecondary);
            }
            detail += " | Total: " + item.line_total.to_string();
            if (!item.notes.empty()) {
                detail += " · Nota: " + item.notes;
            }
            last_line_detail_ = std::move(detail);
            if (compact_touch_height_) {
                lbl_cart_line_detail_->Hide();
            } else {
                lbl_cart_line_detail_->Show();
                update_line_detail_wrap();
            }
        }
    } else {
        if (btn_edit_qty_) btn_edit_qty_->SetToolTip(wxT("Seleccione una línea de la tabla para editar su cantidad"));
        if (btn_edit_notes_) btn_edit_notes_->SetToolTip(wxT("Seleccione una línea de la tabla para editar su nota"));
        if (btn_remove_item_) btn_remove_item_->SetToolTip(wxT("Seleccione una línea de la tabla para quitarla"));
        last_line_detail_.clear();
        if (lbl_cart_line_detail_) {
            lbl_cart_line_detail_->Hide();
        }
    }
    if (left_box_) {
        Layout();
    }
}

void PosPanel::update_line_detail_wrap() {
    if (!lbl_cart_line_detail_ || !lbl_cart_line_detail_->IsShown()) return;
    int avail_w = list_items_ ? list_items_->GetSize().GetWidth() : GetClientSize().GetWidth();
    if (avail_w <= 40) avail_w = Theme::px(this, 340);
    const int wrap_w = std::max(Theme::px(this, 160), avail_w - Theme::px(this, 12));
    const wxString text = wxString::FromUTF8(last_line_detail_);

    wxClientDC dc(lbl_cart_line_detail_);
    dc.SetFont(lbl_cart_line_detail_->GetFont());
    wxString wrapped;
    wxString cur_line;
    int line_count = 0;
    size_t pos = 0;
    while (pos < text.length()) {
        size_t next = text.find(wxT(' '), pos);
        wxString word = (next == wxString::npos) ? text.Mid(pos) : text.Mid(pos, next - pos);
        wxString cand = cur_line.IsEmpty() ? word : (cur_line + wxT(" ") + word);
        if (!cur_line.IsEmpty() && dc.GetTextExtent(cand).GetWidth() > wrap_w) {
            if (!wrapped.IsEmpty()) wrapped += wxT("\n");
            wrapped += cur_line;
            ++line_count;
            cur_line = word;
        } else {
            cur_line = cand;
        }
        if (next == wxString::npos) break;
        pos = next + 1;
    }
    if (!cur_line.IsEmpty()) {
        if (!wrapped.IsEmpty()) wrapped += wxT("\n");
        wrapped += cur_line;
        ++line_count;
    }
    line_count = std::max(1, line_count);
    const int line_h = dc.GetTextExtent(wxT("Ág")).GetHeight();
    const wxSize ext = dc.GetMultiLineTextExtent(wrapped);
    const int min_h = std::max(ext.GetHeight(), line_count * line_h) + Theme::px(this, 2);

    lbl_cart_line_detail_->SetMinSize(wxDefaultSize);
    lbl_cart_line_detail_->SetLabel(wrapped);
    lbl_cart_line_detail_->InvalidateBestSize();
    lbl_cart_line_detail_->SetMinSize(wxSize(-1, min_h));
    Layout();
}

void PosPanel::update_list_column_widths() {
    if (destroying_ || sizing_columns_ || !list_items_ || !list_items_->IsShown() ||
        list_items_->GetClientSize().GetWidth() <= 0) {
        return;
    }
    sizing_columns_ = true;

    const int client_w = list_items_->GetClientSize().GetWidth();
    int budget = client_w;
    if (!ui::has_vertical_scrollbar(list_items_)) {
        const int item_count = list_items_->GetItemCount();
        if (item_count > 0) {
            wxRect r0;
            int row_h = Theme::px(list_items_, Theme::is_touch() ? 42 : 24);
            if (list_items_->GetItemRect(0, r0, wxLIST_RECT_BOUNDS) && r0.GetHeight() > 0) {
                row_h = r0.GetHeight();
            }
            const int avail_h = list_items_->GetClientSize().GetHeight() - ui::header_height(list_items_);
            if (avail_h > 0 && item_count * row_h > avail_h) {
                budget -= wxSystemSettings::GetMetric(wxSYS_VSCROLL_X, list_items_);
            }
        }
    }
    budget = std::max(0, budget - Theme::px(list_items_, 2));
    if (budget <= 0) {
        sizing_columns_ = false;
        return;
    }

    wxClientDC dc(list_items_);
    dc.SetFont(list_items_->GetFont());

    const int pad_px = Theme::px(list_items_, 14);
    const int hdr_pad_px = Theme::px(list_items_, 16);
    const int sku_extra_px = Theme::px(list_items_, Theme::is_touch() ? 30 : 26);

    const wxString headers[7] = {
        wxT("SKU"), wxT("Producto"), wxT("Notas"), wxT("Cant."),
        wxT("Subtotal"), wxT("Descuento"), wxT("Total")
    };
    int hdr_floor[7]{};
    for (int i = 0; i < 7; ++i) {
        hdr_floor[i] = ui::header_text_width(list_items_, headers[i]) + hdr_pad_px;
    }

    int max_sku = dc.GetTextExtent(wxT("BAG-01")).GetWidth();
    int max_prod = dc.GetTextExtent(wxT("Producto")).GetWidth();
    int max_notas = dc.GetTextExtent(wxT("Notas")).GetWidth();
    int max_cant = dc.GetTextExtent(wxT("Cant.")).GetWidth();
    int max_sub = dc.GetTextExtent(wxT("Subtotal")).GetWidth();
    int max_desc = dc.GetTextExtent(wxT("Descuento")).GetWidth();
    int max_tot = dc.GetTextExtent(wxT("Total")).GetWidth();

    for (const auto& item : current_cart_items_) {
        max_sku = std::max(max_sku, dc.GetTextExtent(wxString::FromUTF8(item.sku)).GetWidth());
        max_prod = std::max(max_prod, dc.GetTextExtent(wxString::FromUTF8(item.name)).GetWidth());
        if (!item.notes.empty()) {
            max_notas = std::max(max_notas, dc.GetTextExtent(wxString::FromUTF8(item.notes)).GetWidth());
        }
        max_cant = std::max(max_cant, dc.GetTextExtent(wxString::Format(wxT("%lld"), item.quantity)).GetWidth());
        max_sub = std::max(max_sub, dc.GetTextExtent(wxString::FromUTF8(item.subtotal.to_string())).GetWidth());
        const std::string disc = format_line_discount_text(item);
        if (!disc.empty()) {
            max_desc = std::max(max_desc, dc.GetTextExtent(wxString::FromUTF8(disc)).GetWidth());
        }
        max_tot = std::max(max_tot, dc.GetTextExtent(wxString::FromUTF8(item.line_total.to_string())).GetWidth());
    }

    int w[7]{};
    w[0] = std::max(hdr_floor[0], max_sku + sku_extra_px);
    w[3] = std::max(hdr_floor[3], max_cant + pad_px);
    w[4] = std::max(hdr_floor[4], max_sub + pad_px);
    w[5] = std::max(hdr_floor[5], max_desc + pad_px);
    w[6] = std::max(hdr_floor[6], max_tot + pad_px);

    const int prod_floor = hdr_floor[1];
    const int notas_floor = hdr_floor[2];
    const int prod_need = std::max(prod_floor, max_prod + pad_px);
    const int notas_need = std::max(notas_floor, max_notas + pad_px);

    auto sum_fixed = [&]() { return w[0] + w[3] + w[4] + w[5] + w[6]; };
    int rem = budget - sum_fixed();

    // En 960x600 estrecho, Descuento cede primero hasta su encabezado antes de recortar encabezados.
    if (rem < prod_floor + notas_floor) {
        const int deficit = (prod_floor + notas_floor) - rem;
        const int desc_spare = std::max(0, w[5] - hdr_floor[5]);
        const int cut_desc = std::min(deficit, desc_spare);
        w[5] -= cut_desc;
        rem += cut_desc;
    }
    if (rem < prod_floor + notas_floor) {
        int deficit = (prod_floor + notas_floor) - rem;
        const int order[4] = {4, 6, 3, 0};
        for (int idx : order) {
            if (deficit <= 0) break;
            const int spare = std::max(0, w[idx] - hdr_floor[idx]);
            const int cut = std::min(deficit, spare);
            w[idx] -= cut;
            rem += cut;
            deficit -= cut;
        }
    }

    if (rem <= prod_floor + notas_floor) {
        w[1] = std::max(Theme::px(list_items_, 48), rem - notas_floor);
        w[2] = std::max(Theme::px(list_items_, 36), rem - w[1]);
    } else {
        // Producto recibe lo que necesita hasta max(280 logicos, 65 % de rem) antes de dar el resto a Notas.
        const int max_prod_for_rem = std::max(prod_floor, rem - notas_floor);
        const int prod_cap = std::min(
            max_prod_for_rem,
            std::max(Theme::px(list_items_, 280), (rem * 65) / 100)
        );
        w[1] = std::min(std::max(prod_floor, prod_need), prod_cap);
        w[2] = rem - w[1];
        // Si Producto aun necesita mas y Notas ya supera su contenido medido, transferir excedente a Producto.
        if (w[1] < prod_need && w[2] > notas_need) {
            const int transfer = std::min(prod_need - w[1], w[2] - notas_need);
            w[1] += transfer;
            w[2] -= transfer;
        }
    }

    // Ajuste final exacto para evitar WS_HSCROLL y cubrir 100 % del presupuesto.
    int total_w = 0;
    for (int i = 0; i < 7; ++i) total_w += w[i];
    if (total_w < budget) {
        w[2] += (budget - total_w);
    } else if (total_w > budget) {
        int excess = total_w - budget;
        const int trim_order[7] = {2, 1, 5, 4, 6, 3, 0};
        for (int idx : trim_order) {
            if (excess <= 0) break;
            const int can_cut = std::max(0, w[idx] - hdr_floor[idx]);
            const int cut = std::min(excess, can_cut);
            w[idx] -= cut;
            excess -= cut;
        }
        if (excess > 0) {
            const int min_col = Theme::px(list_items_, 28);
            for (int idx : trim_order) {
                if (excess <= 0) break;
                const int can_cut = std::max(0, w[idx] - min_col);
                const int cut = std::min(excess, can_cut);
                w[idx] -= cut;
                excess -= cut;
            }
        }
    }

    for (int i = 0; i < 7; ++i) {
        if (list_items_->GetColumnWidth(i) != w[i]) {
            list_items_->SetColumnWidth(i, w[i]);
        }
    }
    sizing_columns_ = false;
}

void PosPanel::apply_touch_height_budget() {
    if (destroying_ || IsBeingDeleted() || !Theme::is_touch()) return;
    const int panel_h = GetClientSize().GetHeight();
    if (panel_h <= 0) return;
    // T19b: en 960x600 Táctil (alto útil ~412 log) ocultamos el detalle redundante bajo la tabla y ajustamos
    // los cuadros −/+ de la tarjeta de búsqueda a 48 log (piso táctil T1) para garantizar >= 3 líneas completas
    // del carrito; en 1200x720 y pantalla completa (>= 460 log) −/+ miden 64 log completos.
    const bool compact = panel_h < Theme::px(this, 460);
    const int target_tile_log = compact ? 48 : 64;
    bool changed = false;
    if (target_tile_log != last_qty_tile_log_) {
        last_qty_tile_log_ = target_tile_log;
        if (btn_qty_minus_) {
            ui::style_tile_button(btn_qty_minus_, wxT("−"), "", ui::TileTone::Neutral,
                                  target_tile_log, target_tile_log, 0, 12,
                                  Theme::get_font_title(wxFONTWEIGHT_BOLD));
        }
        if (btn_qty_plus_) {
            ui::style_tile_button(btn_qty_plus_, wxT("+"), "", ui::TileTone::Neutral,
                                  target_tile_log, target_tile_log, 0, 12,
                                  Theme::get_font_title(wxFONTWEIGHT_BOLD));
        }
        changed = true;
    }
    if (compact != compact_touch_height_) {
        compact_touch_height_ = compact;
        // B30: con la fila del carrito en 42 lógicos, a 960x600 al 125 % faltaban 5 px para la tercera fila
        // completa (cabecera 32 + 3 x 54 = 194 px; había 189). En compacto el relleno de la tarjeta de búsqueda
        // baja de 16 a 12 lógicos (gana 2 x 5 px); fuera de compacto vuelve a 16.
        if (search_card_pad_item_) {
            search_card_pad_item_->SetBorder(Theme::px(this, compact ? 12 : 16));
        }
        if (lbl_cart_line_detail_) {
            if (compact) {
                lbl_cart_line_detail_->Hide();
            } else if (!last_line_detail_.empty()) {
                lbl_cart_line_detail_->Show();
                update_line_detail_wrap();
            }
        }
        changed = true;
    }
    if (changed) {
        Layout();
    }
}

void PosPanel::on_size(wxSizeEvent& evt) {
    evt.Skip();
    CallAfter([this]() {
        if (destroying_ || IsBeingDeleted()) return;
        apply_touch_height_budget();
        Layout();
        update_list_column_widths();
        update_line_detail_wrap();
        Layout();
    });
}

void PosPanel::on_more_actions(wxCommandEvent&) {
    wxMenu menu;
    menu.Append(1001, wxT("Historial y reimpresión de tickets..."));
    menu.Append(1002, wxT("Cancelar pedido actual"));
    menu.Append(1003, wxString::FromUTF8("Descuento..."));   // B21: descuento manual de la cuenta

    menu.Bind(wxEVT_MENU, [this](wxCommandEvent& e) {
        if (e.GetId() == 1001) {
            wxCommandEvent dummy;
            on_open_ticket_history(dummy);
        } else if (e.GetId() == 1002) {
            wxCommandEvent dummy;
            on_cancel_order(dummy);
        } else if (e.GetId() == 1003) {
            on_manual_discount();
        }
    });

    PopupMenu(&menu);
}

void PosPanel::on_manual_discount() {
    if (!services_.cart_service) return;
    if (current_cart_items_.empty()) {
        ConfirmActionDialog::show_notice(this, wxString::FromUTF8("Descuento"),
                                         wxString::FromUTF8("Agregue productos antes de aplicar un descuento."), false);
        return;
    }
    {
        ManualDiscountDialog dlg(this, services_.cart_service);
        dlg.ShowModal();
    }
    if (destroying_) return;
    active_idempotency_key_.clear();
    refresh_cart();
    focus_search();
}

void PosPanel::update_shift_display() {
    summary_card_->update_shift(services_);
}

void PosPanel::load_catalog_products(const std::string& query) {
    if (!services_.catalog_service) return;

    auto res = services_.catalog_service->search_products(query, std::nullopt, 0, 50, false);
    if (!res.is_success()) return;

    loaded_products_ = res.value();
    choice_products_->Clear();

    for (const auto& prod : loaded_products_) {
        wxString item_label = wxString::Format(
            wxT("[%s] %s — %s"),
            wxString::FromUTF8(prod.sku.c_str()),
            wxString::FromUTF8(prod.name.c_str()),
            wxString::FromUTF8(ui::price_text(prod).c_str())
        );
        choice_products_->Append(item_label);
    }

    if (!loaded_products_.empty()) {
        choice_products_->SetSelection(0);
        choice_products_->SetLabel(choice_products_->GetString(0));
    } else {
        choice_products_->SetLabel(wxEmptyString);
    }
}

void PosPanel::on_search(wxCommandEvent&) {
    std::string query = std::string(txt_search_->GetValue().ToUTF8().data());
    load_catalog_products(query);
}

void PosPanel::focus_search() {
    if (destroying_ || IsBeingDeleted() || !txt_search_) return;
    if (txt_search_->IsShownOnScreen() && txt_search_->IsEnabled()) {
        txt_search_->SetFocus();
    }
}

void PosPanel::hide_scan_status() {
    scan_status_timer_.Stop();
    if (!pnl_scan_status_ || !lbl_scan_status_) return;
    if (pnl_scan_status_->IsShown()) {
        lbl_scan_status_->SetLabel(wxEmptyString);
        pnl_scan_status_->Hide();
        Layout();
    }
}

void PosPanel::show_scan_status(const wxString& message, bool is_error) {
    if (destroying_ || !pnl_scan_status_ || !lbl_scan_status_) return;
    pnl_scan_status_->SetBackgroundColour(is_error ? Theme::ColorErrorSoft : Theme::ColorSuccessSoft);
    lbl_scan_status_->SetForegroundColour(is_error ? Theme::ColorError : Theme::ColorSuccess);

    int max_w = summary_card_ ? (summary_card_->GetSize().GetWidth() - Theme::px(this, 16)) : Theme::px(this, 280);
    if (max_w < Theme::px(this, 160)) max_w = Theme::px(this, 280);

    lbl_scan_status_->SetMinSize(wxDefaultSize);
    lbl_scan_status_->SetLabel(message);
    lbl_scan_status_->Wrap(max_w);
    lbl_scan_status_->InvalidateBestSize();
    wxClientDC dc(lbl_scan_status_);
    dc.SetFont(lbl_scan_status_->GetFont());
    const wxSize ext = dc.GetMultiLineTextExtent(lbl_scan_status_->GetLabel());
    lbl_scan_status_->SetMinSize(wxSize(max_w, ext.GetHeight() + Theme::px(this, 2)));

    pnl_scan_status_->Show();
    pnl_scan_status_->Layout();
    Layout();
    scan_status_timer_.StartOnce(4000);
}

void PosPanel::on_search_enter(wxCommandEvent&) {
    if (destroying_ || processing_scan_ || !txt_search_) return;
    struct ScanGuard {
        bool& flag;
        explicit ScanGuard(bool& f) : flag(f) { flag = true; }
        ~ScanGuard() { flag = false; }
    } guard(processing_scan_);

    wxString raw = txt_search_->GetValue();
    raw.Trim(true).Trim(false);
    const std::string code = std::string(raw.ToUTF8().data());
    if (code.empty()) {
        load_catalog_products("");
        focus_search();
        return;
    }

    if (!services_.catalog_service || !services_.cart_service) {
        load_catalog_products(code);
        return;
    }

    auto exact = services_.catalog_service->get_product_by_sku_or_barcode(code);
    if (!exact.is_success()) {
        // No coincide exacto con SKU ni código de barras: búsqueda normal por texto.
        load_catalog_products(code);
        if (loaded_products_.empty()) {
            show_scan_status(wxString::Format(wxT("Sin coincidencias para «%s»."), raw), true);
        } else {
            hide_scan_status();
        }
        focus_search();
        return;
    }

    // Coincidencia exacta: limpiar búsqueda de inmediato (síncrono) para no perder el siguiente escaneo.
    txt_search_->ChangeValue(wxEmptyString);
    const auto& prod = exact.value();

    // Producto agotado (decisión del servicio vía stock_status y mensaje compartido de contrato).
    if (prod.is_active && prod.stock_tracked && prod.stock_status == "OUT") {
        show_scan_status(wxString::FromUTF8(contracts::format_out_of_stock_scan_message(prod).c_str()), true);
        focus_search();
        return;
    }

    long qty = 1;
    if (txt_qty_) {
        long parsed = 1;
        if (txt_qty_->GetValue().ToLong(&parsed) && parsed > 1) {
            qty = parsed;
        }
    }
    const std::string notes = txt_notes_ ? std::string(txt_notes_->GetValue().ToUTF8().data()) : std::string();

    // Si está inactivo, add_item devuelve el mensaje exacto del servicio y no agrega.
    auto add_res = services_.cart_service->add_item(prod.id, qty, notes);
    if (!add_res.is_success()) {
        show_scan_status(wxString::FromUTF8(add_res.error_message().c_str()), true);
        focus_search();
        return;
    }

    if (txt_notes_) txt_notes_->Clear();
    if (txt_qty_) txt_qty_->SetValue(wxT("1"));
    active_idempotency_key_.clear();
    refresh_cart();
    show_scan_status(
        wxString::Format(wxT("Agregado: %s (x%ld)"), wxString::FromUTF8(prod.name.c_str()), qty),
        false
    );
    focus_search();
}

void PosPanel::on_add_item(wxCommandEvent&) {
    int sel = choice_products_->GetSelection();
    if (sel < 0 || sel >= static_cast<int>(loaded_products_.size())) {
        ConfirmActionDialog::show_notice(this, wxT("Aviso"), wxT("Seleccione un producto del catálogo para agregar."), false);
        return;
    }

    const auto& prod = loaded_products_[sel];

    long qty = 1;
    txt_qty_->GetValue().ToLong(&qty);
    if (qty <= 0) {
        ConfirmActionDialog::show_notice(this, wxT("Cantidad Inválida"), wxT("La cantidad debe ser mayor a 0."), true);
        txt_qty_->SetFocus();
        return;
    }

    std::string notes = std::string(txt_notes_->GetValue().ToUTF8().data());
    if (notes.length() > 250) {
        ConfirmActionDialog::show_notice(this, wxT("Nota demasiado larga"), wxT("La nota de preparación no puede exceder 250 caracteres."), true);
        txt_notes_->SetFocus();
        return;
    }

    auto res = services_.cart_service->add_item(prod.id, qty, notes);
    if (!res.is_success()) {
        ConfirmActionDialog::show_notice(
            this,
            wxT("Error de Carrito"),
            wxString::Format(wxT("Error al agregar artículo: %s"), wxString::FromUTF8(res.error_message().c_str())),
            true
        );
        return;
    }

    txt_notes_->Clear();
    txt_qty_->SetValue(wxT("1"));
    active_idempotency_key_.clear();
    refresh_cart();
    focus_search();
}

void PosPanel::refresh_cart() {
    if (!services_.cart_service) return;

    auto res = services_.cart_service->get_cart();
    if (!res.is_success()) return;

    const auto& cart = res.value();
    current_cart_items_ = cart.items;

    list_items_->DeleteAllItems();
    long idx = 0;
    for (const auto& item : current_cart_items_) {
        long row = list_items_->InsertItem(idx, wxString::FromUTF8(item.sku.c_str()));
        list_items_->SetItem(row, 1, wxString::FromUTF8(item.name.c_str()));
        list_items_->SetItem(row, 2, wxString::FromUTF8(item.notes.c_str()));
        list_items_->SetItem(row, 3, wxString::Format(wxT("%lld"), item.quantity));
        list_items_->SetItem(row, 4, wxString::FromUTF8(item.subtotal.to_string().c_str()));
        list_items_->SetItem(row, 5, wxString::FromUTF8(format_line_discount_text(item)));
        list_items_->SetItem(row, 6, wxString::FromUTF8(item.line_total.to_string().c_str()));
        if (item.line_discount.cents() > 0) {
            list_items_->SetItemTextColour(row, Theme::ColorBrandDeep);
        }
        idx++;
    }

    if (!current_cart_items_.empty()) {
        list_items_->SetItemState(0, wxLIST_STATE_SELECTED | wxLIST_STATE_FOCUSED, wxLIST_STATE_SELECTED | wxLIST_STATE_FOCUSED);
    }
    update_list_column_widths();

    summary_card_->update(cart);
    Layout();

    update_contextual_actions();
}

void PosPanel::on_remove_selected_item(wxCommandEvent&) {
    long sel = list_items_->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
    if (sel < 0 || sel >= static_cast<long>(current_cart_items_.size())) {
        ConfirmActionDialog::show_notice(this, wxT("Aviso"), wxT("Seleccione una línea de la tabla para quitarla."), false);
        return;
    }

    const auto& item = current_cart_items_[sel];
    auto res = services_.cart_service->remove_item(item.line_id);
    if (!res.is_success()) {
        ConfirmActionDialog::show_notice(
            this,
            wxT("Error"),
            wxString::Format(wxT("Error al quitar artículo: %s"), wxString::FromUTF8(res.error_message().c_str())),
            true
        );
        return;
    }

    active_idempotency_key_.clear();
    refresh_cart();
}

void PosPanel::on_edit_quantity(wxCommandEvent&) {
    long sel = list_items_->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
    if (sel < 0 || sel >= static_cast<long>(current_cart_items_.size())) {
        ConfirmActionDialog::show_notice(this, wxT("Aviso"), wxT("Seleccione una línea de la tabla para editar su cantidad."), false);
        return;
    }

    const auto& item = current_cart_items_[sel];
    const wxString prompt_msg = wxString::Format(
        wxT("Ingrese la nueva cantidad para '%s':"), wxString::FromUTF8(item.name.c_str()));
    const wxString initial_val = wxString::Format(wxT("%lld"), item.quantity);

    wxString entered_val;
    if (Theme::is_touch()) {
        wxDialog dlg(this, wxID_ANY, wxT("Editar Cantidad"), wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE);
        Theme::apply_app_icon(&dlg);
        dlg.SetBackgroundColour(Theme::ColorBackground);
        auto* root = new wxBoxSizer(wxVERTICAL);

        auto* lbl_msg = new wxStaticText(&dlg, wxID_ANY, prompt_msg);
        lbl_msg->SetFont(Theme::get_font_body(wxFONTWEIGHT_MEDIUM));
        lbl_msg->SetForegroundColour(Theme::ColorText);
        lbl_msg->Wrap(Theme::px(&dlg, 340));
        root->Add(lbl_msg, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, Theme::px(&dlg, 16));

        wxTextCtrl* txt_edit_qty = nullptr;
        auto* field_box = ui::make_text_field(
            &dlg, txt_edit_qty, 48, -1, Theme::get_font_body(), wxTE_CENTRE | wxTE_PROCESS_ENTER);
        txt_edit_qty->ChangeValue(initial_val);
        txt_edit_qty->SelectAll();
        root->Add(field_box, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, Theme::px(&dlg, 12));

        auto* kpad = new ui::NumericKeypad(&dlg, false, false);
        kpad->set_target_field(txt_edit_qty, false);
        root->Add(kpad, 0, wxALIGN_CENTER_HORIZONTAL | wxLEFT | wxRIGHT | wxTOP, Theme::px(&dlg, 14));

        auto* btn_row = new wxBoxSizer(wxHORIZONTAL);
        const int btn_h = 56;
        auto* btn_cancel = new wxButton(&dlg, wxID_CANCEL, wxT("Cancelar"));
        Theme::style_button_secondary(btn_cancel, btn_h);
        Theme::ensure_button_min_size(btn_cancel, 130, btn_h);

        auto* btn_ok = new wxButton(&dlg, wxID_OK, wxT("Aceptar"));
        Theme::style_button_primary(btn_ok, btn_h);
        Theme::ensure_button_min_size(btn_ok, 140, btn_h);

        btn_row->Add(btn_cancel, 1, wxRIGHT, Theme::px(&dlg, 10));
        btn_row->Add(btn_ok, 1);
        root->Add(btn_row, 0, wxEXPAND | wxALL, Theme::px(&dlg, 16));

        dlg.SetSizerAndFit(root);
        dlg.Centre();
        txt_edit_qty->SetFocus();
        txt_edit_qty->Bind(wxEVT_TEXT_ENTER, [&dlg](wxCommandEvent&) { dlg.EndModal(wxID_OK); });

        if (dlg.ShowModal() != wxID_OK) return;
        entered_val = txt_edit_qty->GetValue();
    } else {
        wxTextEntryDialog dlg(this, prompt_msg, wxT("Editar Cantidad"), initial_val);
        if (dlg.ShowModal() != wxID_OK) return;
        entered_val = dlg.GetValue();
    }

    long new_qty = 0;
    if (!entered_val.ToLong(&new_qty) || new_qty < 0) {
        ConfirmActionDialog::show_notice(this, wxT("Valor Inválido"), wxT("La cantidad debe ser un número entero mayor o igual a 0."), true);
        return;
    }

    auto res = services_.cart_service->update_quantity(item.line_id, new_qty);
    if (!res.is_success()) {
        ConfirmActionDialog::show_notice(
            this,
            wxT("Error"),
            wxString::Format(wxT("Error al actualizar cantidad: %s"), wxString::FromUTF8(res.error_message().c_str())),
            true
        );
        return;
    }

    active_idempotency_key_.clear();
    refresh_cart();
    focus_search();
}

void PosPanel::on_edit_notes(wxCommandEvent&) {
    long sel = list_items_->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
    if (sel < 0 || sel >= static_cast<long>(current_cart_items_.size())) {
        ConfirmActionDialog::show_notice(this, wxT("Aviso"), wxT("Seleccione una línea de la tabla para editar su nota."), false);
        return;
    }

    const auto& item = current_cart_items_[sel];
    wxTextEntryDialog dlg(
        this,
        wxString::Format(wxT("Nota de preparación para '%s' (máx. 250 caracteres):"), wxString::FromUTF8(item.name.c_str())),
        wxT("Editar Nota de Preparación"),
        wxString::FromUTF8(item.notes.c_str())
    );

    if (dlg.ShowModal() != wxID_OK) return;

    std::string new_notes = std::string(dlg.GetValue().Trim().Trim(false).ToUTF8());
    auto res = services_.cart_service->update_item_notes(item.line_id, new_notes);
    if (!res.is_success()) {
        ConfirmActionDialog::show_notice(
            this,
            wxT("Error"),
            wxString::Format(wxT("Error al actualizar nota: %s"), wxString::FromUTF8(res.error_message().c_str())),
            true
        );
        return;
    }

    active_idempotency_key_.clear();
    refresh_cart();
    focus_search();
}

void PosPanel::on_open_ticket_history(wxCommandEvent&) {
    TicketHistoryDialog dlg(this, services_);
    dlg.ShowModal();
    focus_search();
}

void PosPanel::on_item_activated(wxListEvent&) {
    wxCommandEvent dummy;
    on_edit_quantity(dummy);
}

void PosPanel::on_cancel_order(wxCommandEvent&) {
    if (run_cancel_order(this, services_, active_idempotency_key_)) {
        refresh_cart();
    }
    focus_search();
}

void PosPanel::on_step_selected_quantity(int delta) {
    if (destroying_ || !services_.cart_service) return;
    long sel = list_items_->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
    if (sel < 0 || sel >= static_cast<long>(current_cart_items_.size())) return;

    const auto item = current_cart_items_[sel];
    const long new_qty = static_cast<long>(item.quantity) + delta;
    auto res = (new_qty <= 0)
        ? services_.cart_service->remove_item(item.line_id)
        : services_.cart_service->update_quantity(item.line_id, new_qty);
    if (!res.is_success()) {
        ConfirmActionDialog::show_notice(
            this,
            wxT("Error"),
            wxString::Format(wxT("Error al actualizar cantidad: %s"), wxString::FromUTF8(res.error_message().c_str())),
            true
        );
        return;
    }
    active_idempotency_key_.clear();
    refresh_cart();
    if (new_qty > 0 && sel < list_items_->GetItemCount()) {
        list_items_->SetItemState(sel, wxLIST_STATE_SELECTED, wxLIST_STATE_SELECTED);
        update_contextual_actions();
    }
}

void PosPanel::on_checkout(wxCommandEvent&) {
    run_checkout_with_method(std::nullopt);
}

void PosPanel::run_checkout_with_method(std::optional<contracts::PaymentMethod> initial_method) {
    // T18/T19: el cobro es el mismo flujo que usa el Catálogo visual (checkout_flow).
    const auto outcome = run_checkout(this, services_, active_idempotency_key_, [this](bool busy) {
        if (summary_card_) summary_card_->set_checkout_busy(busy);
    }, initial_method);
    if (outcome == CheckoutOutcome::NoShift) {
        update_shift_display();
    } else if (outcome == CheckoutOutcome::Sold || outcome == CheckoutOutcome::Conflict || outcome == CheckoutOutcome::Failed) {
        refresh_cart();   // B21: un rechazo puede haber quitado el descuento autorizado
    }
    focus_search();
}

} // namespace app::frontend
