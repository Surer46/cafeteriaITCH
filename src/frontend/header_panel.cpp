#include "src/frontend/header_panel.hpp"
#include <wx/datetime.h>
#include <wx/dcbuffer.h>
#include <algorithm>

namespace app::frontend {

HeaderPanel::HeaderPanel(wxWindow* parent, const std::string& app_title,
                         const std::string& shift_status, const std::string& user_name,
                         std::function<void(UiProfile)> on_profile_changed)
    : wxPanel(parent, wxID_ANY),
      app_title_(app_title),
      shift_status_(shift_status),
      user_name_(user_name),
      on_profile_changed_(std::move(on_profile_changed)),
      clock_timer_(this) {
    SetBackgroundStyle(wxBG_STYLE_PAINT);
    SetBackgroundColour(Theme::ColorSurface);
    Bind(wxEVT_ERASE_BACKGROUND, [](wxEraseEvent&) {});

    auto* main_sizer = new wxBoxSizer(wxHORIZONTAL);

    // 1. Marca / Título Cafetería ITCH II a la izquierda
    auto* brand_box = new wxBoxSizer(wxHORIZONTAL);
    title_text_ = new wxStaticText(this, wxID_ANY, wxString::FromUTF8(app_title_.c_str()));
    title_text_->SetFont(Theme::get_font_title(wxFONTWEIGHT_BOLD));
    title_text_->SetForegroundColour(Theme::ColorBrandDeep);
    brand_box->Add(title_text_, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, Theme::px(this, 16));

    main_sizer->Add(brand_box, 0, wxALIGN_CENTER_VERTICAL | wxTOP | wxBOTTOM, Theme::px(this, 10));
    main_sizer->AddStretchSpacer(1);

    // 2. Controles y estado a la derecha
    auto* right_box = new wxBoxSizer(wxHORIZONTAL);

    // Reloj con fecha y hora local (no aumenta el alto del encabezado; cae a solo hora si no cabe).
    datetime_text_ = new wxStaticText(this, wxID_ANY, wxEmptyString);
    datetime_text_->SetFont(Theme::get_font_small(wxFONTWEIGHT_MEDIUM));
    datetime_text_->SetForegroundColour(Theme::ColorTextSecondary);
    right_box->Add(datetime_text_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, Theme::px(this, 14));

    // Selector rápido de perfil (Estándar / Touch - FE-08 / FE-09)
    profile_toggle_btn_ = new wxButton(this, wxID_ANY, Theme::is_touch() ? wxT("Estándar") : wxT("Touch"));
    profile_toggle_btn_->SetToolTip(wxT("Alternar tamaño de interfaz entre Estándar y Touch"));
    Theme::style_button_secondary(profile_toggle_btn_, Theme::is_touch() ? 48 : 34);
    Theme::setup_button_icon(profile_toggle_btn_, "touch_app", wxSize(18, 18), Theme::ColorTextSecondary);
    profile_toggle_btn_->Bind(wxEVT_BUTTON, &HeaderPanel::on_toggle_profile, this);
    right_box->Add(profile_toggle_btn_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, Theme::px(this, 14));

    // Badge de estado de caja
    bool is_open = (shift_status_.find("Abierta") != std::string::npos);
    shift_badge_ = new StatusBadge(this, wxString::FromUTF8(shift_status_.c_str()), is_open);
    right_box->Add(shift_badge_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, Theme::px(this, 14));

    // Píldora de cuenta / usuario
    auto* user_box = new wxBoxSizer(wxHORIZONTAL);
    wxBitmapBundle person_icon = Theme::get_icon("person", wxSize(20, 20), Theme::ColorBrandDeep);
    if (person_icon.IsOk()) {
        user_avatar_ = new wxStaticBitmap(this, wxID_ANY, person_icon);
        user_box->Add(user_avatar_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, Theme::px(this, 6));
    }

    user_text_ = new wxStaticText(this, wxID_ANY, wxString::FromUTF8(user_name_.c_str()));
    user_text_->SetFont(Theme::get_font_body(wxFONTWEIGHT_BOLD));
    user_text_->SetForegroundColour(Theme::ColorText);
    user_box->Add(user_text_, 0, wxALIGN_CENTER_VERTICAL);

    right_box->Add(user_box, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, Theme::px(this, 16));

    main_sizer->Add(right_box, 0, wxALIGN_CENTER_VERTICAL | wxTOP | wxBOTTOM, Theme::px(this, 10));

    SetSizer(main_sizer);

    Bind(wxEVT_PAINT, &HeaderPanel::on_paint, this);
    Bind(wxEVT_SIZE, &HeaderPanel::on_size, this);
    Bind(wxEVT_TIMER, &HeaderPanel::on_clock_timer, this);

    update_clock_display();
    schedule_next_minute();
}

HeaderPanel::~HeaderPanel() {
    destroying_ = true;
    clock_timer_.Stop();
    Unbind(wxEVT_TIMER, &HeaderPanel::on_clock_timer, this);
    Unbind(wxEVT_SIZE, &HeaderPanel::on_size, this);
}

void HeaderPanel::on_clock_timer(wxTimerEvent&) {
    if (destroying_ || IsBeingDeleted()) return;
    update_clock_display();
    schedule_next_minute();
}

void HeaderPanel::on_size(wxSizeEvent& evt) {
    evt.Skip();
    if (destroying_ || IsBeingDeleted()) return;
    update_clock_display();
}

void HeaderPanel::schedule_next_minute() {
    if (destroying_ || IsBeingDeleted()) return;
    const wxDateTime now = wxDateTime::Now();
    const int sec = now.GetSecond();
    const int ms = now.GetMillisecond();
    int delay_ms = (60 - sec) * 1000 - ms + 50;
    if (delay_ms < 200) delay_ms = 60000;
    clock_timer_.StartOnce(delay_ms);
}

void HeaderPanel::update_clock_display() {
    if (destroying_ || IsBeingDeleted() || !datetime_text_) return;
    const wxDateTime now = wxDateTime::Now();
    const wxString full_str = now.Format(wxT("%d/%m/%Y %H:%M"));
    const wxString time_str = now.Format(wxT("%H:%M"));

    const wxFont clock_font = Theme::get_font_small(wxFONTWEIGHT_MEDIUM);
    datetime_text_->SetFont(clock_font);

    int full_w = 0, full_h = 0;
    datetime_text_->GetTextExtent(full_str, &full_w, &full_h, nullptr, nullptr, &clock_font);

    bool use_full = true;
    const int total_w = GetClientSize().GetWidth();
    if (total_w > 0) {
        int left_w = Theme::px(this, 16) + (title_text_ ? title_text_->GetBestSize().GetWidth() : 0);
        int right_other_w = Theme::px(this, 16);  // margen derecho
        if (profile_toggle_btn_) right_other_w += profile_toggle_btn_->GetBestSize().GetWidth() + Theme::px(this, 14);
        if (shift_badge_) right_other_w += shift_badge_->GetBestSize().GetWidth() + Theme::px(this, 14);
        if (user_avatar_) right_other_w += user_avatar_->GetBestSize().GetWidth() + Theme::px(this, 6);
        if (user_text_) right_other_w += user_text_->GetBestSize().GetWidth();
        const int avail_for_clock = total_w - left_w - right_other_w - Theme::px(this, 28);
        use_full = (full_w <= avail_for_clock);
    }

    const wxString target = use_full ? full_str : time_str;
    if (datetime_text_->GetLabel() != target) {
        datetime_text_->SetLabel(target);
        datetime_text_->InvalidateBestSize();
        Layout();
    }
}

void HeaderPanel::update_status(const std::string& shift_status, const std::string& user_name) {
    shift_status_ = shift_status;
    user_name_ = user_name;

    if (shift_badge_) {
        bool is_open = (shift_status_.find("Abierta") != std::string::npos);
        shift_badge_->set_status(wxString::FromUTF8(shift_status_.c_str()), is_open);
    }
    if (user_text_) {
        user_text_->SetLabel(wxString::FromUTF8(user_name_.c_str()));
    }
    update_clock_display();
    Layout();
}

void HeaderPanel::on_paint(wxPaintEvent&) {
    wxAutoBufferedPaintDC dc(this);
    dc.SetBackground(wxBrush(Theme::ColorSurface));
    dc.Clear();

    wxSize sz = GetClientSize();
    // Borde inferior sutil de 1px
    dc.SetPen(wxPen(Theme::ColorBorderSubtle, 1));
    dc.DrawLine(0, sz.GetHeight() - 1, sz.GetWidth(), sz.GetHeight() - 1);
}

void HeaderPanel::sync_profile_button() {
    if (title_text_) {
        title_text_->SetFont(Theme::get_font_title(wxFONTWEIGHT_BOLD));
        title_text_->InvalidateBestSize();
    }
    if (user_text_) {
        user_text_->SetFont(Theme::get_font_body(wxFONTWEIGHT_BOLD));
        user_text_->InvalidateBestSize();
    }
    if (shift_badge_) {
        bool is_open = (shift_status_.find("Abierta") != std::string::npos);
        shift_badge_->set_status(wxString::FromUTF8(shift_status_.c_str()), is_open);
        shift_badge_->InvalidateBestSize();
    }
    if (!profile_toggle_btn_) {
        update_clock_display();
        InvalidateBestSize();
        Layout();
        Refresh();
        return;
    }
    // Restablecer tamaño mínimo antes de reestilizar para que al volver de Táctil (48 log) a Estándar (34 log)
    // no persista el alto mínimo previo de Táctil.
    profile_toggle_btn_->SetMinSize(wxDefaultSize);
    profile_toggle_btn_->SetLabel(Theme::is_touch() ? wxT("Estándar") : wxT("Touch"));
    Theme::style_button_secondary(profile_toggle_btn_, Theme::is_touch() ? 48 : 34);
    Theme::setup_button_icon(profile_toggle_btn_, "touch_app", wxSize(18, 18), Theme::ColorTextSecondary);
    update_clock_display();
    InvalidateBestSize();
    Layout();
    Refresh();
}

void HeaderPanel::on_toggle_profile(wxCommandEvent&) {
    UiProfile next_profile = Theme::is_touch() ? UiProfile::Standard : UiProfile::Touch;
    Theme::set_profile(next_profile);
    sync_profile_button();

    if (on_profile_changed_) {
        on_profile_changed_(next_profile);
    }
}

} // namespace app::frontend
