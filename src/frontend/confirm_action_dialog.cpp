#include "src/frontend/confirm_action_dialog.hpp"
#include "src/frontend/ui_helpers.hpp"

namespace app::frontend {

ConfirmActionDialog::ConfirmActionDialog(

    wxWindow* parent,
    const wxString& title,
    const wxString& heading,
    const wxString& body,
    const wxString& cancel_label,
    const wxString& confirm_label,
    bool destructive,
    const wxString& info_box_title,
    const wxString& info_box_body,
    const wxString& warning_box_text,
    bool default_confirm

) : wxDialog(parent, wxID_ANY, title, wxDefaultPosition, wxDefaultSize,
                 wxDEFAULT_DIALOG_STYLE) {
    Theme::apply_app_icon(this);
    SetBackgroundColour(Theme::ColorSurface);
    const bool touch = Theme::is_touch();
    const int btn_h = touch ? 48 : 38;
    const int wrap_w = Theme::px(this, touch ? 660 : 540);

    auto* root = new wxBoxSizer(wxVERTICAL);

    auto* lbl_head = new wxStaticText(this, wxID_ANY, heading);
    lbl_head->SetFont(Theme::get_font_title(wxFONTWEIGHT_BOLD));
    lbl_head->SetForegroundColour(destructive ? Theme::ColorError : Theme::ColorBrandDeep);
    lbl_head->Wrap(wrap_w);
    root->Add(lbl_head, 0, wxLEFT | wxRIGHT | wxTOP, Theme::px(this, 20));

    if (!info_box_body.empty()) {
        auto* info_card = new CardPanel(this, wxID_ANY);
        info_card->set_card_background(Theme::ColorSurfaceSubtle);
        info_card->set_card_border(Theme::ColorBorder, 1);
        auto* info_sizer = new wxBoxSizer(wxVERTICAL);

        if (!info_box_title.empty()) {
            auto* lbl_it = new wxStaticText(info_card, wxID_ANY, info_box_title);
            lbl_it->SetFont(Theme::get_font_subtitle(wxFONTWEIGHT_BOLD));
            lbl_it->SetForegroundColour(Theme::ColorText);
            info_sizer->Add(lbl_it, 0, wxLEFT | wxRIGHT | wxTOP, Theme::px(this, 12));
        }
        auto* lbl_ib = new wxStaticText(info_card, wxID_ANY, info_box_body);
        lbl_ib->SetFont(Theme::get_font_body());
        lbl_ib->SetForegroundColour(Theme::ColorText);
        lbl_ib->Wrap(wrap_w - Theme::px(this, 28));
        info_sizer->Add(lbl_ib, 0, wxALL, Theme::px(this, 12));

        info_card->SetSizer(info_sizer);
        root->Add(info_card, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, Theme::px(this, 14));
    }

    if (!warning_box_text.empty()) {
        auto* warn_card = new CardPanel(this, wxID_ANY);
        warn_card->set_card_background(Theme::ColorErrorSoft);
        warn_card->set_card_border(Theme::ColorError, 1);
        auto* warn_sizer = new wxBoxSizer(wxVERTICAL);

        auto* lbl_w = new wxStaticText(warn_card, wxID_ANY, warning_box_text);
        lbl_w->SetFont(Theme::get_font_body(wxFONTWEIGHT_MEDIUM));
        lbl_w->SetForegroundColour(Theme::ColorError);
        lbl_w->Wrap(wrap_w - Theme::px(this, 28));
        warn_sizer->Add(lbl_w, 0, wxALL, Theme::px(this, 14));

        warn_card->SetSizer(warn_sizer);
        root->Add(warn_card, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, Theme::px(this, 14));
    }

    if (!body.empty()) {
        auto* lbl_body = new wxStaticText(this, wxID_ANY, body);
        lbl_body->SetFont(Theme::get_font_body());
        lbl_body->SetForegroundColour(Theme::ColorText);
        lbl_body->Wrap(wrap_w);
        root->Add(lbl_body, 0, wxLEFT | wxRIGHT | wxTOP, Theme::px(this, 16));
    }

    auto* btn_row = new wxBoxSizer(wxHORIZONTAL);
    btn_row->AddStretchSpacer(1);

    wxButton* btn_cancel = nullptr;
    if (!cancel_label.empty()) {
        btn_cancel = new wxButton(this, wxID_CANCEL, cancel_label);
        Theme::style_button_secondary(btn_cancel, btn_h);
        Theme::setup_button_icon(btn_cancel, "cancel", wxSize(20, 20), Theme::ColorTextSecondary);
        Theme::ensure_button_min_size(btn_cancel, touch ? 140 : 120, btn_h);
        btn_row->Add(btn_cancel, 0, wxRIGHT, Theme::px(this, 12));
    }

    auto* btn_confirm = new wxButton(this, wxID_OK, confirm_label);
    if (destructive) {
        Theme::style_button_destructive(btn_confirm, btn_h);
        Theme::setup_button_icon(btn_confirm, cancel_label.empty() ? "cancel" : "history", wxSize(20, 20), Theme::ColorSurface);
    } else {
        Theme::style_button_primary(btn_confirm, btn_h);
        Theme::setup_button_icon(btn_confirm, "check_circle", wxSize(20, 20), Theme::ColorSurface);
    }
    const int min_confirm_w = cancel_label.empty() ? (touch ? 150 : 130) : (touch ? 220 : 180);
    Theme::ensure_button_min_size(btn_confirm, min_confirm_w, btn_h);
    btn_row->Add(btn_confirm, 0);

    root->Add(btn_row, 0, wxEXPAND | wxALL, Theme::px(this, 20));
    SetSizerAndFit(root);
    if (GetSize().GetWidth() > Theme::px(this, 880)) {
        SetClientSize(wxSize(Theme::px(this, 880), GetClientSize().GetHeight()));
    }
    if (btn_cancel && !default_confirm) {
        btn_cancel->SetFocus();
    } else {
        btn_confirm->SetDefault();
        btn_confirm->SetFocus();
    }
    if (parent) {
        CentreOnParent();
    } else {
        CentreOnScreen();
    }
}

void ConfirmActionDialog::show_notice(
    wxWindow* parent,
    const wxString& title,
    const wxString& body,
    bool destructive
) {
    ConfirmActionDialog dlg(
        parent,
        title,
        title,
        body,
        wxEmptyString,
        wxT("Aceptar"),
        destructive
    );
    dlg.ShowModal();
}

bool ConfirmActionDialog::ask_yes_no(
    wxWindow* parent,
    const wxString& title,
    const wxString& body,
    bool destructive,
    bool default_yes
) {
    ConfirmActionDialog dlg(
        parent,
        title,
        title,
        body,
        wxT("No"),
        wxT("Sí"),
        destructive,
        wxEmptyString,
        wxEmptyString,
        wxEmptyString,
        default_yes
    );
    return dlg.ShowModal() == wxID_OK;
}

} // namespace app::frontend
