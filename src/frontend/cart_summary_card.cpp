#include "src/frontend/cart_summary_card.hpp"
#include "src/frontend/ui_helpers.hpp"
#include <wx/statline.h>
#include <algorithm>

namespace app::frontend {

CartSummaryCard::CartSummaryCard(wxWindow* parent, bool with_lines, bool show_cancel_button)
    : CardPanel(parent), with_lines_(with_lines), show_cancel_button_(show_cancel_button) {
    const bool touch = Theme::is_touch();

    auto* outer_sizer = new wxBoxSizer(wxVERTICAL);
    card_sizer_ = new wxBoxSizer(wxVERTICAL);
    pad_lr_ = Theme::px(this, 16);
    const int gap_v = Theme::px(this, touch ? 6 : 12);

    lbl_title_ = new wxStaticText(this, wxID_ANY, wxT("CUENTA ACTUAL"));
    lbl_title_->SetFont(Theme::get_font_subtitle(wxFONTWEIGHT_BOLD));
    lbl_title_->SetForegroundColour(Theme::ColorText);
    card_sizer_->Add(lbl_title_, 0, wxEXPAND);
    title_spacer_ = card_sizer_->AddSpacer(Theme::px(this, touch ? 6 : 10));

    lbl_shift_ = new wxStaticText(this, wxID_ANY, wxT("Turno: Verificando..."));
    lbl_shift_->SetFont(Theme::get_font_small(wxFONTWEIGHT_MEDIUM));
    lbl_shift_->SetForegroundColour(Theme::ColorTextMuted);
    card_sizer_->Add(lbl_shift_, 0, wxEXPAND | wxBOTTOM, Theme::px(this, touch ? 6 : 12));

    lbl_count_ = new wxStaticText(this, wxID_ANY, wxT("0 artículos en carrito"));
    lbl_count_->SetFont(Theme::get_font_body(wxFONTWEIGHT_MEDIUM));
    lbl_count_->SetForegroundColour(Theme::ColorTextSecondary);
    card_sizer_->Add(lbl_count_, 0, wxEXPAND | wxBOTTOM, Theme::px(this, touch ? 6 : 12));

    top_rule_ = new wxStaticLine(this, wxID_ANY);
    card_sizer_->Add(top_rule_, 0, wxEXPAND);

    if (with_lines_) {
        // Lista compacta de las líneas del carrito: solo se desplaza en vertical, dentro de su propia área.
        lines_scroll_ = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL | wxBORDER_NONE);
        lines_scroll_->SetBackgroundColour(Theme::ColorSurface);
        lines_scroll_->SetScrollRate(0, Theme::px(this, 8));
        lines_sizer_ = new wxBoxSizer(wxVERTICAL);
        lbl_empty_ = new wxStaticText(lines_scroll_, wxID_ANY, wxT("Toque una tarjeta para agregar."));
        lbl_empty_->SetFont(Theme::get_font_body());
        lbl_empty_->SetForegroundColour(Theme::ColorTextMuted);
        lines_sizer_->Add(lbl_empty_, 0, wxTOP | wxBOTTOM, Theme::px(this, 8));
        lines_scroll_->SetSizer(lines_sizer_);
        lines_scroll_->SetMinSize(wxSize(-1, Theme::px(this, touch ? 56 : 64)));
        card_sizer_->Add(lines_scroll_, 1, wxEXPAND);
        card_sizer_->Add(new wxStaticLine(this, wxID_ANY), 0, wxEXPAND);
    }
    card_sizer_->AddSpacer(gap_v);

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

    card_sizer_->Add(make_summary_row(wxT("Subtotal:"), &lbl_subtotal_, false, &lbl_subtotal_caption_), 0, wxEXPAND | wxBOTTOM, Theme::px(this, touch ? 6 : 12));
    card_sizer_->Add(make_summary_row(wxT("Descuento:"), &lbl_discount_, false, &lbl_discount_caption_), 0, wxEXPAND | wxBOTTOM, Theme::px(this, touch ? 6 : 12));
    lbl_discount_caption_->Hide();
    lbl_discount_->Hide();
    card_sizer_->Add(make_summary_row(wxT("Autorizado:"), &lbl_manual_, false, &lbl_manual_caption_), 0, wxEXPAND | wxBOTTOM, Theme::px(this, touch ? 6 : 12));
    lbl_manual_caption_->Hide();
    lbl_manual_->Hide();
    tax_row_ = make_summary_row(wxT("Impuesto:"), &lbl_tax_, false, &lbl_tax_caption_);
    card_sizer_->Add(tax_row_, 0, wxEXPAND | wxBOTTOM, Theme::px(this, touch ? 6 : 12));
    card_sizer_->Show(tax_row_, false);
    lbl_tax_caption_->Hide();
    lbl_tax_->Hide();
    lbl_notice_ = new wxStaticText(this, wxID_ANY, wxEmptyString);
    lbl_notice_->SetFont(Theme::get_font_small(wxFONTWEIGHT_BOLD));
    lbl_notice_->SetForegroundColour(Theme::ColorError);
    lbl_notice_->Hide();
    card_sizer_->Add(lbl_notice_, 0, wxEXPAND | wxBOTTOM, Theme::px(this, 2));
    card_sizer_->Add(make_summary_row(wxT("TOTAL:"), &lbl_total_, true, nullptr), 0, wxEXPAND | wxBOTTOM, Theme::px(this, touch ? 6 : 14));

    int card_w = Theme::px(this, touch ? (with_lines_ ? 340 : 304) : 285);

    if (touch) {
        // T19 (Opción B aprobada): Cobrar en cuadro a lo ancho y debajo Efectivo, Tarjeta y Transferencia.
        btn_checkout_ = new wxButton(this, wxID_ANY, wxT("Cobrar"), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
        ui::style_tile_button(
            btn_checkout_, wxT("Cobrar"), "receipt_long", ui::TileTone::Success,
            64, 64, 22, 16, Theme::get_font_body(wxFONTWEIGHT_BOLD));
        card_sizer_->Add(btn_checkout_, 0, wxEXPAND | wxBOTTOM, Theme::px(this, 6));

        auto* pay_row = new wxBoxSizer(wxHORIZONTAL);
        const int pay_gap = Theme::px(this, 6);
        auto make_pay_tile = [&](const wxString& label, const std::string& icon, contracts::PaymentMethod method) {
            auto* b = new wxButton(this, wxID_ANY, label, wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
            ui::style_tile_button(
                b, label, icon, ui::TileTone::Neutral,
                64, 64, 20, 14, Theme::get_font_small(wxFONTWEIGHT_BOLD));
            b->Bind(wxEVT_BUTTON, [this, method](wxCommandEvent&) {
                if (!destroying_ && on_direct_pay_) on_direct_pay_(method);
            });
            return b;
        };
        btn_pay_cash_ = make_pay_tile(wxT("Efectivo"), "account_balance_wallet", contracts::PaymentMethod::Efectivo);
        btn_pay_card_ = make_pay_tile(wxT("Tarjeta"), "point_of_sale", contracts::PaymentMethod::Tarjeta);
        btn_pay_transfer_ = make_pay_tile(wxT("Transferencia"), "check_circle", contracts::PaymentMethod::Transferencia);

        const int pay_row_min =
            btn_pay_cash_->GetMinWidth() + btn_pay_card_->GetMinWidth() + btn_pay_transfer_->GetMinWidth() + 2 * pay_gap;
        card_w = std::max(card_w, pay_row_min + 2 * pad_lr_);

        pay_row->Add(btn_pay_cash_, 2, wxEXPAND | wxRIGHT, pay_gap);
        pay_row->Add(btn_pay_card_, 2, wxEXPAND | wxRIGHT, pay_gap);
        pay_row->Add(btn_pay_transfer_, 3, wxEXPAND);
        card_sizer_->Add(pay_row, 0, wxEXPAND | (show_cancel_button_ ? wxBOTTOM : 0), show_cancel_button_ ? Theme::px(this, 6) : 0);

        if (show_cancel_button_) {
            btn_cancel_ = new wxButton(this, wxID_ANY, wxT("Cancelar pedido"), wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
            ui::style_tile_button(
                btn_cancel_, wxT("Cancelar pedido"), "cancel", ui::TileTone::Neutral,
                64, 64, 20, 16, Theme::get_font_small(wxFONTWEIGHT_MEDIUM));
            btn_cancel_->SetToolTip(wxT("Vaciar el carrito actual sin cobrar"));
            card_sizer_->Add(btn_cancel_, 0, wxEXPAND);
        }
    } else {
        const int checkout_h = 50;
        btn_checkout_ = new wxButton(this, wxID_ANY, wxT("Cobrar"));
        Theme::style_button_success(btn_checkout_, checkout_h);
        Theme::setup_button_icon(btn_checkout_, "receipt_long", wxSize(22, 22), Theme::ColorSurface);
        Theme::ensure_button_min_size(btn_checkout_, -1, checkout_h);
        card_sizer_->Add(btn_checkout_, 0, wxEXPAND | wxBOTTOM, Theme::px(this, 16));

        if (show_cancel_button_) {
            const int cancel_h = 36;
            btn_cancel_ = new wxButton(this, wxID_ANY, wxT("Cancelar pedido"));
            Theme::style_button_secondary(btn_cancel_, cancel_h);
            Theme::setup_button_icon(btn_cancel_, "cancel", wxSize(16, 16), Theme::ColorTextSecondary);
            Theme::ensure_button_min_size(btn_cancel_, -1, cancel_h);
            btn_cancel_->SetToolTip(wxT("Vaciar el carrito actual sin cobrar"));
            card_sizer_->Add(btn_cancel_, 0, wxEXPAND);
        }
    }

    if (!with_lines_) card_sizer_->AddStretchSpacer(1);
    outer_sizer->Add(card_sizer_, 1, wxEXPAND | wxALL, pad_lr_);
    SetMinSize(wxSize(card_w, -1));
    SetMaxSize(wxSize(card_w, -1));
    SetSizer(outer_sizer);
}

CartSummaryCard::~CartSummaryCard() {
    destroying_ = true;
    on_minus_ = nullptr;
    on_plus_ = nullptr;
    on_remove_ = nullptr;
    on_direct_pay_ = nullptr;
}

void CartSummaryCard::set_checkout_busy(bool busy) {
    if (btn_checkout_) btn_checkout_->Enable(!busy);
    if (btn_pay_cash_) btn_pay_cash_->Enable(!busy);
    if (btn_pay_card_) btn_pay_card_->Enable(!busy);
    if (btn_pay_transfer_) btn_pay_transfer_->Enable(!busy);
}

void CartSummaryCard::set_direct_pay_handler(DirectPayHandler on_direct_pay) {
    on_direct_pay_ = std::move(on_direct_pay);
}

void CartSummaryCard::set_line_handlers(LineHandler on_minus, LineHandler on_remove, LineHandler on_plus) {
    on_minus_ = std::move(on_minus);
    on_remove_ = std::move(on_remove);
    on_plus_ = std::move(on_plus);
}

void CartSummaryCard::set_compact(bool compact, bool low) {
    if (compact == compact_ && low == low_) return;
    compact_ = compact;
    low_ = low;
    apply_compact();
    Layout();
}

void CartSummaryCard::apply_compact() {
    lbl_title_->Show(!compact_);
    if (title_spacer_) title_spacer_->Show(!compact_);
    lbl_shift_->Show(!compact_);
    // B21/B21b: con las líneas a la vista y poca altura, ningún descuento ni aviso puede quitarle a la lista la altura
    // de una línea completa: antes se ocultan el conteo y el subtotal.
    const bool tight = compact_ && with_lines_;
    const bool crowded = with_lines_ && low_ && has_discount_ && has_notice_;
    const bool save_rows = (tight && (has_discount_ || has_manual_ || has_notice_)) || crowded;
    const bool show_subtotal = !compact_ && !crowded;
    lbl_subtotal_caption_->Show(show_subtotal);
    lbl_subtotal_->Show(show_subtotal);
    lbl_count_->Show(!save_rows);
    const bool merged = tight && has_discount_ && has_manual_ && !has_notice_;
    const bool show_discount = has_discount_ && !(tight && has_notice_);
    const bool show_manual = has_manual_ && !merged;
    lbl_discount_caption_->SetLabel(merged ? wxT("Desc. y autorizado:") : wxT("Descuento:"));
    lbl_discount_->SetLabel(merged ? discount_text_ + wxString::FromUTF8(" · ") + manual_text_ : discount_text_);
    lbl_discount_->InvalidateBestSize();
    lbl_discount_caption_->Show(show_discount);
    lbl_discount_->Show(show_discount);
    lbl_manual_caption_->Show(show_manual);
    lbl_manual_->Show(show_manual);
    // B25: el impuesto sumado explica la diferencia entre el subtotal y el total; sale con el subtotal.
    const bool show_tax_row = has_tax_ && show_subtotal;
    card_sizer_->Show(tax_row_, show_tax_row);
    lbl_tax_caption_->Show(show_tax_row);
    lbl_tax_->Show(show_tax_row);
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
    has_discount_ = cart.discount.cents() > 0;
    has_tax_ = cart.price_mode == contracts::PriceTaxMode::Added && cart.added_tax.cents() > 0;
    lbl_tax_->SetLabel(wxString::FromUTF8(cart.added_tax.to_string().c_str()));
    lbl_tax_->InvalidateBestSize();
    lbl_count_->SetLabel(wxString::Format(wxT("%lld artículos en carrito"), static_cast<long long>(cart.total_items)));
    lbl_subtotal_->SetLabel(wxString::FromUTF8(cart.subtotal.to_string().c_str()));
    discount_text_ = wxString::Format(wxT("-%s"), wxString::FromUTF8(cart.discount.to_string().c_str()));
    lbl_discount_->SetForegroundColour(Theme::ColorSuccess);
    // B21: descuento autorizado y aviso (los importes son los del servicio)
    has_manual_ = cart.manual_discount.cents() > 0;
    manual_text_ = wxString::Format(wxT("-%s"), wxString::FromUTF8(cart.manual_discount.to_string().c_str()));
    lbl_manual_->SetLabel(manual_text_);
    lbl_manual_->SetForegroundColour(Theme::ColorSuccess);
    lbl_manual_->InvalidateBestSize();
    has_notice_ = !cart.manual_discount_notice.empty();
    if (cart.manual_discount_notice.empty()) {
        lbl_notice_->SetLabel(wxEmptyString);
        lbl_notice_->Hide();
    } else {
        lbl_notice_->SetLabel(wxString::FromUTF8(cart.manual_discount_notice.c_str()));
        const int width = GetMinSize().GetWidth() > 0 ? GetMinSize().GetWidth() : GetClientSize().GetWidth();
        lbl_notice_->Wrap(std::max(Theme::px(this, 150), width - 2 * pad_lr_ - Theme::px(this, 4)));
        lbl_notice_->Show();
    }
    lbl_total_->SetLabel(wxString::FromUTF8(cart.total.to_string().c_str()));

    lbl_subtotal_->InvalidateBestSize();
    lbl_total_->InvalidateBestSize();
    apply_compact();
    if (with_lines_) update_lines(cart.items);
    Layout();
}

void CartSummaryCard::ensure_row(std::size_t index) {
    while (rows_.size() <= index) {
        const bool touch = Theme::is_touch();
        const int btn = Theme::px(this, touch ? 64 : 36);
        const int rm_w = Theme::px(this, touch ? 48 : 36);
        LineRow r;
        r.panel = new wxPanel(lines_scroll_, wxID_ANY);
        r.panel->SetBackgroundColour(Theme::ColorSurface);
        auto* col = new wxBoxSizer(wxVERTICAL);
        r.name = new wxStaticText(r.panel, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxST_ELLIPSIZE_END);
        r.name->SetFont(Theme::get_font_body(wxFONTWEIGHT_MEDIUM));
        r.name->SetForegroundColour(Theme::ColorText);
        r.detail = new wxStaticText(r.panel, wxID_ANY, wxEmptyString);
        r.detail->SetFont(Theme::get_font_body());
        r.detail->SetForegroundColour(Theme::ColorTextSecondary);
        r.minus = new wxButton(r.panel, wxID_ANY, wxT("−"), wxDefaultPosition, wxSize(btn, btn), wxBU_EXACTFIT);
        r.minus->SetToolTip(wxT("Quitar una pieza"));
        if (touch) {
            ui::style_tile_button(r.minus, wxT("−"), "", ui::TileTone::Neutral, 64, 64, 0, 12,
                                  Theme::get_font_title(wxFONTWEIGHT_BOLD));
            r.plus = new wxButton(r.panel, wxID_ANY, wxT("+"), wxDefaultPosition, wxSize(btn, btn), wxBU_EXACTFIT);
            r.plus->SetToolTip(wxT("Agregar una pieza"));
            ui::style_tile_button(r.plus, wxT("+"), "", ui::TileTone::Neutral, 64, 64, 0, 12,
                                  Theme::get_font_title(wxFONTWEIGHT_BOLD));
        } else {
            r.minus->SetMinSize(wxSize(btn, btn));
            Theme::style_button_secondary(r.minus, 36);
        }
        r.remove = new wxButton(r.panel, wxID_ANY, wxT("×"), wxDefaultPosition, wxSize(rm_w, btn), wxBU_EXACTFIT);
        r.remove->SetMinSize(wxSize(rm_w, btn));
        r.remove->SetToolTip(wxT("Quitar la línea"));
        Theme::style_button_secondary(r.remove, touch ? 64 : 36);

        if (touch) {
            auto* row = new wxBoxSizer(wxHORIZONTAL);
            auto* info = new wxBoxSizer(wxVERTICAL);
            info->Add(r.name, 0, wxEXPAND | wxBOTTOM, Theme::px(this, 2));
            info->Add(r.detail, 0, wxEXPAND);
            row->Add(info, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, Theme::px(this, 6));
            row->Add(r.minus, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, Theme::px(this, 4));
            row->Add(r.plus, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, Theme::px(this, 4));
            row->Add(r.remove, 0, wxALIGN_CENTER_VERTICAL);
            col->Add(row, 0, wxEXPAND | wxTOP | wxBOTTOM, Theme::px(this, 4));
        } else {
            col->Add(r.name, 0, wxEXPAND | wxTOP, Theme::px(this, 8));
            auto* bottom = new wxBoxSizer(wxHORIZONTAL);
            bottom->Add(r.detail, 1, wxALIGN_CENTER_VERTICAL);
            bottom->Add(r.minus, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, Theme::px(this, 4));
            bottom->Add(r.remove, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, Theme::px(this, 4));
            col->Add(bottom, 0, wxEXPAND | wxTOP | wxBOTTOM, Theme::px(this, 4));
        }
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
        if (r.plus) {
            r.plus->Bind(wxEVT_BUTTON, [this, idx](wxCommandEvent&) {
                if (destroying_ || idx >= items_.size() || !on_plus_) return;
                const auto item = items_[idx];
                on_plus_(item);
            });
        }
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
