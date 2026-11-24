#include "src/frontend/cart_summary_card.hpp"
#include <wx/statline.h>

namespace app::frontend {

CartSummaryCard::CartSummaryCard(wxWindow* parent, bool with_lines)
    : CardPanel(parent), with_lines_(with_lines) {
    const bool touch = Theme::is_touch();
    const int card_w = FromDIP(touch ? 295 : 285);
    SetMinSize(wxSize(card_w, -1));
    SetMaxSize(wxSize(card_w, -1));

    card_sizer_ = new wxBoxSizer(wxVERTICAL);
    pad_lr_ = FromDIP(touch ? 18 : 16);
    const int pad_lr = pad_lr_;

    lbl_title_ = new wxStaticText(this, wxID_ANY, wxT("CUENTA ACTUAL"));
    lbl_title_->SetFont(Theme::get_font_subtitle(wxFONTWEIGHT_BOLD));
    lbl_title_->SetForegroundColour(Theme::ColorText);
    card_sizer_->Add(lbl_title_, 0, wxALL, pad_lr);

    lbl_shift_ = new wxStaticText(this, wxID_ANY, wxT("Turno: Verificando..."));
    lbl_shift_->SetFont(Theme::get_font_small(wxFONTWEIGHT_MEDIUM));
    lbl_shift_->SetForegroundColour(Theme::ColorTextMuted);
    card_sizer_->Add(lbl_shift_, 0, wxLEFT | wxRIGHT | wxBOTTOM, pad_lr);

    lbl_count_ = new wxStaticText(this, wxID_ANY, wxT("0 artículos en carrito"));
    lbl_count_->SetFont(Theme::get_font_body(wxFONTWEIGHT_MEDIUM));
    lbl_count_->SetForegroundColour(Theme::ColorTextSecondary);
    card_sizer_->Add(lbl_count_, 0, wxLEFT | wxRIGHT | wxBOTTOM, pad_lr);

    top_rule_ = new wxStaticLine(this, wxID_ANY);
    card_sizer_->Add(top_rule_, 0, wxEXPAND | wxLEFT | wxRIGHT, pad_lr);

    if (with_lines_) {
        // Lista compacta de las líneas del carrito: solo se desplaza en vertical, dentro de su propia área.
        lines_scroll_ = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL | wxBORDER_NONE);
        lines_scroll_->SetBackgroundColour(Theme::ColorSurface);
        lines_scroll_->SetScrollRate(0, FromDIP(8));
        lines_sizer_ = new wxBoxSizer(wxVERTICAL);
        lbl_empty_ = new wxStaticText(lines_scroll_, wxID_ANY, wxT("Toque una tarjeta para agregar."));
        lbl_empty_->SetFont(Theme::get_font_body());
        lbl_empty_->SetForegroundColour(Theme::ColorTextMuted);
        lines_sizer_->Add(lbl_empty_, 0, wxTOP | wxBOTTOM, FromDIP(8));
        lines_scroll_->SetSizer(lines_sizer_);
        lines_scroll_->SetMinSize(wxSize(-1, FromDIP(touch ? 84 : 64)));
        card_sizer_->Add(lines_scroll_, 1, wxEXPAND | wxLEFT | wxRIGHT, pad_lr);
        card_sizer_->Add(new wxStaticLine(this, wxID_ANY), 0, wxEXPAND | wxLEFT | wxRIGHT, pad_lr);
    }
    card_sizer_->AddSpacer(FromDIP(touch ? 16 : 12));

    auto make_summary_row = [&](const wxString& label, wxStaticText** out_val, bool is_total, wxStaticText** out_cap) {
        auto* row = new wxBoxSizer(wxHORIZONTAL);
        auto* l = new wxStaticText(this, wxID_ANY, label);
        auto* v = new wxStaticText(this, wxID_ANY, wxT("$0.00"), wxDefaultPosition, wxDefaultSize, wxALIGN_RIGHT);
        *out_val = v;
        if (out_cap) *out_cap = l;
        if (is_total) {
            l->SetFont(Theme::get_font_subtitle(wxFONTWEIGHT_BOLD));
            l->SetForegroundColour(Theme::ColorText);
            v->SetFont(Theme::get_font_hero(wxFONTWEIGHT_BOLD));
            v->SetForegroundColour(Theme::ColorBrand);
        } else {
            l->SetFont(Theme::get_font_body(wxFONTWEIGHT_MEDIUM));
            l->SetForegroundColour(Theme::ColorTextSecondary);
            v->SetFont(Theme::get_font_body(wxFONTWEIGHT_BOLD));
            v->SetForegroundColour(Theme::ColorText);
        }
        row->Add(l, 0, wxALIGN_CENTER_VERTICAL);
        row->AddStretchSpacer(1);
        row->Add(v, 0, wxALIGN_CENTER_VERTICAL);
        return row;
    };

    card_sizer_->Add(make_summary_row(wxT("Subtotal:"), &lbl_subtotal_, false, &lbl_subtotal_caption_), 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, pad_lr);
    card_sizer_->Add(make_summary_row(wxT("Descuento:"), &lbl_discount_, false, &lbl_discount_caption_), 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, pad_lr);
    lbl_discount_caption_->Hide();
    lbl_discount_->Hide();
    card_sizer_->Add(make_summary_row(wxT("TOTAL:"), &lbl_total_, true, nullptr), 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, pad_lr);

    const int checkout_h = touch ? 60 : 50;
    btn_checkout_ = new wxButton(this, wxID_ANY, wxT("Cobrar"));
    Theme::style_button_success(btn_checkout_, checkout_h);
    Theme::setup_button_icon(btn_checkout_, "receipt_long", wxSize(touch ? 26 : 22, touch ? 26 : 22), Theme::ColorSurface);
    Theme::ensure_button_min_size(btn_checkout_, -1, checkout_h);
    card_sizer_->Add(btn_checkout_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, pad_lr);

    const int cancel_h = touch ? 48 : 36;
    btn_cancel_ = new wxButton(this, wxID_ANY, wxT("Cancelar pedido"));
    Theme::style_button_secondary(btn_cancel_, cancel_h);
    Theme::setup_button_icon(btn_cancel_, "cancel", wxSize(touch ? 18 : 16, touch ? 18 : 16), Theme::ColorTextSecondary);
    Theme::ensure_button_min_size(btn_cancel_, -1, cancel_h);
    btn_cancel_->SetToolTip(wxT("Vaciar el carrito actual sin cobrar"));
    card_sizer_->Add(btn_cancel_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxBOTTOM, pad_lr);

    if (!with_lines_) card_sizer_->AddStretchSpacer(1);
    SetSizer(card_sizer_);
}

CartSummaryCard::~CartSummaryCard() {
    destroying_ = true;
    on_minus_ = nullptr;
    on_remove_ = nullptr;
}

void CartSummaryCard::set_line_handlers(LineHandler on_minus, LineHandler on_remove) {
    on_minus_ = std::move(on_minus);
    on_remove_ = std::move(on_remove);
}

void CartSummaryCard::set_compact(bool compact) {
    if (compact == compact_) return;
    compact_ = compact;
    apply_compact();
    Layout();
}

void CartSummaryCard::apply_compact() {
    lbl_title_->Show(!compact_);
    lbl_shift_->Show(!compact_);
    const bool show_subtotal = !compact_ || has_discount_;
    lbl_subtotal_caption_->Show(show_subtotal);
    lbl_subtotal_->Show(show_subtotal);
}

void CartSummaryCard::update_shift(const services::ServiceRegistry& services) {
    if (!services.shift_service) return;
    auto shift_res = services.shift_service->get_current_shift();
    if (shift_res.is_success()) {
        lbl_shift_->SetLabel(wxString::Format(
            wxT("Turno activo: %s"), wxString::FromUTF8(shift_res.value().register_name.c_str())));
        lbl_shift_->SetForegroundColour(wxColour(34, 150, 70));
    } else {
        lbl_shift_->SetLabel(wxT("Caja Principal · Cerrada"));
        lbl_shift_->SetForegroundColour(wxColour(180, 20, 30));
    }
    lbl_shift_->Refresh();
}

void CartSummaryCard::update(const contracts::CartSummaryDto& cart) {
    const bool has_discount = cart.discount.cents() > 0;
    has_discount_ = has_discount;
    lbl_count_->SetLabel(wxString::Format(wxT("%lld artículos en carrito"), static_cast<long long>(cart.total_items)));
    lbl_subtotal_->SetLabel(wxString::FromUTF8(cart.subtotal.to_string().c_str()));
    if (has_discount) {
        lbl_discount_->SetLabel(wxString::Format(wxT("-%s"), wxString::FromUTF8(cart.discount.to_string().c_str())));
        lbl_discount_->SetForegroundColour(Theme::ColorSuccess);
    }
    lbl_discount_caption_->Show(has_discount);
    lbl_discount_->Show(has_discount);
    lbl_total_->SetLabel(wxString::FromUTF8(cart.total.to_string().c_str()));

    lbl_subtotal_->InvalidateBestSize();
    lbl_discount_->InvalidateBestSize();
    lbl_total_->InvalidateBestSize();
    apply_compact();
    if (with_lines_) update_lines(cart.items);
    Layout();
}

void CartSummaryCard::ensure_row(std::size_t index) {
    while (rows_.size() <= index) {
        const bool touch = Theme::is_touch();
        const int btn = FromDIP(touch ? 48 : 36);
        LineRow r;
        r.panel = new wxPanel(lines_scroll_, wxID_ANY);
        r.panel->SetBackgroundColour(Theme::ColorSurface);
        auto* col = new wxBoxSizer(wxVERTICAL);
        r.name = new wxStaticText(r.panel, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        r.name->SetFont(Theme::get_font_body(wxFONTWEIGHT_MEDIUM));
        r.name->SetForegroundColour(Theme::ColorText);
        col->Add(r.name, 0, wxEXPAND | wxTOP, FromDIP(8));
        auto* bottom = new wxBoxSizer(wxHORIZONTAL);
        r.detail = new wxStaticText(r.panel, wxID_ANY, wxEmptyString);
        r.detail->SetFont(Theme::get_font_body());
        r.detail->SetForegroundColour(Theme::ColorTextSecondary);
        bottom->Add(r.detail, 1, wxALIGN_CENTER_VERTICAL);
        r.minus = new wxButton(r.panel, wxID_ANY, wxT("−"), wxDefaultPosition, wxSize(btn, btn), wxBU_EXACTFIT);
        r.minus->SetMinSize(wxSize(btn, btn));
        r.minus->SetToolTip(wxT("Quitar una pieza"));
        Theme::style_button_secondary(r.minus, touch ? 48 : 36);
        r.remove = new wxButton(r.panel, wxID_ANY, wxT("×"), wxDefaultPosition, wxSize(btn, btn), wxBU_EXACTFIT);
        r.remove->SetMinSize(wxSize(btn, btn));
        r.remove->SetToolTip(wxT("Quitar la línea"));
        Theme::style_button_secondary(r.remove, touch ? 48 : 36);
        bottom->Add(r.minus, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(4));
        bottom->Add(r.remove, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(4));
        col->Add(bottom, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP(4));
        r.rule = new wxStaticLine(r.panel, wxID_ANY);
        col->Add(r.rule, 0, wxEXPAND);
        r.panel->SetSizer(col);
        lines_sizer_->Add(r.panel, 0, wxEXPAND);

        const std::size_t idx = rows_.size();
        r.minus->Bind(wxEVT_BUTTON, [this, idx](wxCommandEvent&) {
            if (destroying_ || idx >= items_.size() || !on_minus_) return;
            const auto item = items_[idx];
            on_minus_(item);
        });
        r.remove->Bind(wxEVT_BUTTON, [this, idx](wxCommandEvent&) {
            if (destroying_ || idx >= items_.size() || !on_remove_) return;
            const auto item = items_[idx];
            on_remove_(item);
        });
        rows_.push_back(r);
    }
}

void CartSummaryCard::update_lines(const std::vector<contracts::CartItemDto>& items) {
    items_ = items;
    for (std::size_t i = 0; i < items_.size(); ++i) {
        ensure_row(i);
        auto& r = rows_[i];
        const auto& it = items_[i];
        r.name->SetLabel(wxString::FromUTF8(it.name.c_str()));
        r.detail->SetLabel(wxString::Format(wxT("%lld ×   %s"), static_cast<long long>(it.quantity),
                                            wxString::FromUTF8(it.line_total.to_string().c_str())));
        r.panel->Show();
    }
    for (std::size_t i = items_.size(); i < rows_.size(); ++i) rows_[i].panel->Hide();
    lbl_empty_->Show(items_.empty());
    lines_scroll_->FitInside();
    lines_scroll_->Layout();
}

} // namespace app::frontend
