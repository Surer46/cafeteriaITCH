#include "src/frontend/visual_catalog_panel.hpp"
#include "src/frontend/cart_summary_card.hpp"
#include "src/frontend/checkout_flow.hpp"
#include "src/frontend/confirm_action_dialog.hpp"
#include "src/frontend/manual_discount_dialog.hpp"
#include "src/frontend/ui_helpers.hpp"
#include <wx/dcmemory.h>
#include <wx/image.h>
#include <wx/log.h>
#include <wx/mstream.h>
#include <algorithm>
#include <list>
#include <unordered_map>
#include <unordered_set>

namespace app::frontend {

// ---------------------------------------------------------------------------------------------------------------
// Caché de miniaturas en memoria, de tamaño limitado (LRU). Guarda bitmaps ya reducidos al tamaño de la tarjeta
// (máx. 64×64 lógicos) y recuerda las imágenes que fallaron para no reintentarlas en cada página.
// ---------------------------------------------------------------------------------------------------------------
class ThumbnailCache {
public:
    static constexpr std::size_t kCapacity = 48;       // miniaturas decodificadas en memoria
    static constexpr std::size_t kFailedCapacity = 512; // ids con imagen fallida

    const wxBitmap* get(const std::string& id) {
        auto it = map_.find(id);
        if (it == map_.end()) return nullptr;
        lru_.splice(lru_.begin(), lru_, it->second.pos);
        return &it->second.bmp;
    }
    void put(const std::string& id, const wxBitmap& bmp) {
        auto it = map_.find(id);
        if (it != map_.end()) {
            it->second.bmp = bmp;
            lru_.splice(lru_.begin(), lru_, it->second.pos);
            return;
        }
        lru_.push_front(id);
        map_[id] = Entry{bmp, lru_.begin()};
        while (map_.size() > kCapacity) {
            map_.erase(lru_.back());
            lru_.pop_back();
        }
    }
    bool failed(const std::string& id) const { return failed_.count(id) != 0; }
    void mark_failed(const std::string& id) {
        if (failed_.size() >= kFailedCapacity) failed_.clear();
        failed_.insert(id);
    }
    std::size_t size() const { return map_.size(); }

private:
    struct Entry {
        wxBitmap bmp;
        std::list<std::string>::iterator pos;
    };
    std::list<std::string> lru_;
    std::unordered_map<std::string, Entry> map_;
    std::unordered_set<std::string> failed_;
};

namespace {

constexpr int kSearchDebounceMs = 220;

void ensure_image_handlers() {
    if (!wxImage::FindHandler(wxBITMAP_TYPE_PNG)) wxImage::AddHandler(new wxPNGHandler());
    if (!wxImage::FindHandler(wxBITMAP_TYPE_JPEG)) wxImage::AddHandler(new wxJPEGHandler());
}

wxString ellipsize(wxWindow* w, const wxFont& f, wxString s, int max_px) {
    int tw = 0, th = 0;
    w->GetTextExtent(s, &tw, &th, nullptr, nullptr, &f);
    if (tw <= max_px) return s;
    while (!s.empty()) {
        s.RemoveLast();
        w->GetTextExtent(s + wxT("…"), &tw, &th, nullptr, nullptr, &f);
        if (tw <= max_px) break;
    }
    return s + wxT("…");
}

// Parte el texto en dos líneas como máximo con medidas reales; si no cabe, la segunda termina en «…».
wxString wrap_two_lines(wxWindow* w, const wxFont& f, const wxString& text, int max_px) {
    auto ext = [&](const wxString& s) {
        int tw = 0, th = 0;
        w->GetTextExtent(s, &tw, &th, nullptr, nullptr, &f);
        return tw;
    };
    if (max_px <= 0 || ext(text) <= max_px) return text;
    wxArrayString words = wxSplit(text, ' ');
    wxString line1;
    std::size_t i = 0;
    for (; i < words.size(); ++i) {
        wxString candidate = line1.empty() ? words[i] : line1 + wxT(" ") + words[i];
        if (ext(candidate) <= max_px) {
            line1 = candidate;
        } else {
            break;
        }
    }
    if (line1.empty()) {
        // Una sola palabra más ancha que la línea: se corta por caracteres.
        wxString word = words.empty() ? text : words[0];
        wxString cut;
        std::size_t k = 0;
        while (k < word.size() && ext(cut + word[k]) <= max_px) cut += word[k++];
        if (cut.empty() && k < word.size()) cut = word.Left(1);
        line1 = cut;
        wxString rest = word.Mid(cut.size());
        for (std::size_t j = 1; j < words.size(); ++j) rest += wxT(" ") + words[j];
        return line1 + wxT("\n") + ellipsize(w, f, rest, max_px);
    }
    wxString rest;
    for (; i < words.size(); ++i) rest += (rest.empty() ? wxT("") : wxT(" ")) + words[i];
    return line1 + wxT("\n") + ellipsize(w, f, rest, max_px);
}

} // namespace

VisualCatalogPanel::VisualCatalogPanel(wxWindow* parent, services::ServiceRegistry services)
    : wxPanel(parent, wxID_ANY), services_(std::move(services)),
      search_timer_(this, wxNewId()), scan_status_timer_(this, wxNewId()),
      thumbs_(std::make_unique<ThumbnailCache>()) {
    ensure_image_handlers();
    setup_ui();
    summary_->update_shift(services_);
    load_categories();
    refresh_cart();
    CallAfter([this]() {
        if (!destroying_ && !IsBeingDeleted()) {
            focus_search();
        }
    });
}

VisualCatalogPanel::~VisualCatalogPanel() {
    destroying_ = true;
    search_timer_.Stop();
    scan_status_timer_.Stop();
    Unbind(wxEVT_TIMER, &VisualCatalogPanel::on_search_timer, this, search_timer_.GetId());
    Unbind(wxEVT_SIZE, &VisualCatalogPanel::on_panel_size, this);
    DestroyChildren();
}

void VisualCatalogPanel::setup_ui() {
    SetBackgroundColour(Theme::ColorBackground);
    const bool touch = Theme::is_touch();
    const int ctrl_h = touch ? 48 : 36;

    auto* main_sizer = new wxBoxSizer(wxHORIZONTAL);
    auto* left = new wxBoxSizer(wxVERTICAL);

    // Búsqueda incremental por nombre (también acepta SKU o código de barras, como el servicio)
    auto* search_box = ui::make_text_field(this, txt_search_, ctrl_h, -1, Theme::get_font_body(), wxTE_PROCESS_ENTER);
    txt_search_->SetHint(wxT("Buscar código o nombre..."));
    left->Add(search_box, 0, wxEXPAND | wxBOTTOM, Theme::px(this, 8));

    // T20: aviso no modal de escaneo (oculto en reposo, se oculta a los 4 s o en el siguiente escaneo)
    pnl_scan_status_ = new wxPanel(this, wxID_ANY);
    pnl_scan_status_->SetBackgroundColour(Theme::ColorErrorSoft);
    auto* scan_status_sizer = new wxBoxSizer(wxVERTICAL);
    lbl_scan_status_ = new wxStaticText(pnl_scan_status_, wxID_ANY, wxEmptyString);
    lbl_scan_status_->SetFont(Theme::get_font_small(wxFONTWEIGHT_BOLD));
    lbl_scan_status_->SetForegroundColour(Theme::ColorError);
    scan_status_sizer->Add(lbl_scan_status_, 1, wxEXPAND | wxALL, Theme::px(this, 8));
    pnl_scan_status_->SetSizer(scan_status_sizer);
    pnl_scan_status_->Hide();
    left->Add(pnl_scan_status_, 0, wxEXPAND | wxBOTTOM, Theme::px(this, 8));

    // Categorías como filtro (fila de chips con flechas si no caben)
    chips_host_ = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxSize(-1, Theme::px(this, ctrl_h)));
    chips_host_->SetBackgroundColour(Theme::ColorBackground);
    chips_host_->SetMinSize(wxSize(-1, Theme::px(this, ctrl_h)));
    chip_prev_ = new wxButton(chips_host_, wxID_ANY, wxT("‹"), wxDefaultPosition, wxSize(Theme::px(this, ctrl_h), Theme::px(this, ctrl_h)), wxBU_EXACTFIT);
    chip_next_ = new wxButton(chips_host_, wxID_ANY, wxT("›"), wxDefaultPosition, wxSize(Theme::px(this, ctrl_h), Theme::px(this, ctrl_h)), wxBU_EXACTFIT);
    Theme::style_button_secondary(chip_prev_, ctrl_h);
    Theme::style_button_secondary(chip_next_, ctrl_h);
    chip_prev_->SetToolTip(wxT("Categorías anteriores"));
    chip_next_->SetToolTip(wxT("Más categorías"));
    chip_prev_->Hide();
    chip_next_->Hide();
    left->Add(chips_host_, 0, wxEXPAND | wxBOTTOM, Theme::px(this, 8));

    // Cuadrícula de tarjetas (controles reales; se crean solo las que caben)
    grid_host_ = new wxPanel(this, wxID_ANY);
    grid_host_->SetBackgroundColour(Theme::ColorBackground);
    lbl_empty_ = new wxStaticText(grid_host_, wxID_ANY, wxEmptyString, wxDefaultPosition, wxDefaultSize, wxALIGN_CENTRE_HORIZONTAL);
    lbl_empty_->SetFont(Theme::get_font_body());
    lbl_empty_->SetForegroundColour(Theme::ColorTextMuted);
    lbl_empty_->Hide();
    left->Add(grid_host_, 1, wxEXPAND);

    // Navegación entre páginas
    auto* nav = new wxBoxSizer(wxHORIZONTAL);
    btn_prev_ = new wxButton(this, wxID_ANY, wxT("Anterior"));
    Theme::style_button_secondary(btn_prev_, ctrl_h);
    Theme::ensure_button_min_size(btn_prev_, touch ? 120 : 100, ctrl_h);
    lbl_page_ = new wxStaticText(this, wxID_ANY, wxT("Página 1"), wxDefaultPosition, wxDefaultSize, wxALIGN_CENTRE_HORIZONTAL);
    lbl_page_->SetFont(Theme::get_font_body(wxFONTWEIGHT_MEDIUM));
    lbl_page_->SetForegroundColour(Theme::ColorTextSecondary);
    btn_next_ = new wxButton(this, wxID_ANY, wxT("Siguiente"));
    Theme::style_button_secondary(btn_next_, ctrl_h);
    Theme::ensure_button_min_size(btn_next_, touch ? 120 : 100, ctrl_h);
    // B21: «Descuento» va en la fila de paginación para no quitar altura a las líneas del carrito.
    btn_discount_ = new wxButton(this, wxID_ANY, wxT("Descuento"));
    Theme::style_button_secondary(btn_discount_, ctrl_h);
    Theme::ensure_button_min_size(btn_discount_, touch ? 110 : 96, ctrl_h);
    btn_discount_->SetToolTip(wxString::FromUTF8("Descuento manual a la cuenta, con motivo"));
    nav->Add(btn_prev_, 0, wxALIGN_CENTER_VERTICAL);
    nav->AddStretchSpacer(1);
    nav->Add(btn_discount_, 0, wxALIGN_CENTER_VERTICAL);
    nav->AddStretchSpacer(1);
    nav->Add(lbl_page_, 0, wxALIGN_CENTER_VERTICAL);
    nav->AddStretchSpacer(1);
    nav->Add(btn_next_, 0, wxALIGN_CENTER_VERTICAL);
    nav_row_ = nav;
    left->Add(nav, 0, wxEXPAND | wxTOP, Theme::px(this, 8));
    left->SetMinSize(Theme::px(this, wxSize(300, -1)));

    main_sizer->Add(left, 1, wxEXPAND | wxRIGHT, Theme::px(this, touch ? 16 : 14));

    // Resumen de la cuenta compartido con Venta, con la lista de líneas del carrito
    summary_ = new CartSummaryCard(this, true);
    main_sizer->Add(summary_, 0, wxEXPAND);
    SetSizer(main_sizer);

    compute_metrics();

    // Eventos
    txt_search_->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { on_search_text(); });
    txt_search_->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent&) { on_search_enter(); });
    Bind(wxEVT_TIMER, &VisualCatalogPanel::on_search_timer, this, search_timer_.GetId());
    Bind(wxEVT_TIMER, [this](wxTimerEvent&) {
        if (!destroying_ && !IsBeingDeleted()) hide_scan_status();
    }, scan_status_timer_.GetId());
    chip_prev_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (destroying_) return;
        if (chip_first_ > 0) --chip_first_;
        layout_chips();
    });
    chip_next_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (destroying_) return;
        if (chip_last_ < static_cast<int>(chips_.size()) - 1) ++chip_first_;
        layout_chips();
    });
    chips_host_->Bind(wxEVT_SIZE, [this](wxSizeEvent& e) {
        e.Skip();
        if (!destroying_) layout_chips();
    });
    grid_host_->Bind(wxEVT_SIZE, [this](wxSizeEvent& e) {
        e.Skip();
        if (!destroying_) on_grid_size();
    });
    btn_discount_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (!destroying_) on_manual_discount();
    });
    btn_prev_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (destroying_ || page_size_ == 0) return;
        offset_ = offset_ > page_size_ ? offset_ - page_size_ : 0;
        reload_page();
    });
    btn_next_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) {
        if (destroying_ || !has_next_) return;
        offset_ += page_size_;
        reload_page();
    });
    summary_->checkout_button()->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { on_checkout(std::nullopt); });
    if (summary_->cancel_button()) {
        summary_->cancel_button()->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { on_cancel_order(); });
    }
    summary_->set_direct_pay_handler([this](contracts::PaymentMethod method) { on_checkout(method); });
    summary_->set_line_handlers(
        [this](const contracts::CartItemDto& item) { on_line_minus(item); },
        [this](const contracts::CartItemDto& item) { on_line_remove(item); },
        [this](const contracts::CartItemDto& item) { on_line_plus(item); });
    Bind(wxEVT_SIZE, &VisualCatalogPanel::on_panel_size, this);
}

void VisualCatalogPanel::on_panel_size(wxSizeEvent& evt) {
    evt.Skip();
    if (destroying_) return;
    // Con poca altura el resumen oculta el renglón del turno para dejar espacio a las líneas del carrito.
    // B29a: el umbral usa Theme::px porque la tarjeta del resumen (CartSummaryCard) ya crece con el factor
    // Táctil; con FromDIP la tarjeta no se compactaba al 100 % y el área de líneas quedaba en 0 px.
    const int height = GetClientSize().GetHeight();
    summary_->set_compact(height < Theme::px(this, Theme::is_touch() ? 470 : 430), height < Theme::px(this, 500));
}

// ------------------------------------------------------------------------------------------------ categorías

void VisualCatalogPanel::load_categories() {
    categories_.clear();
    if (services_.catalog_service) {
        auto res = services_.catalog_service->list_categories();
        if (res.is_success()) categories_ = res.value();
    }
    rebuild_chips();
}

void VisualCatalogPanel::rebuild_chips() {
    for (auto* c : chips_) c->Destroy();
    chips_.clear();
    const int ctrl_h = Theme::is_touch() ? 48 : 36;
    std::vector<wxString> labels{wxT("Todas")};
    for (const auto& c : categories_) labels.push_back(wxString::FromUTF8(c.c_str()));
    for (std::size_t i = 0; i < labels.size(); ++i) {
        auto* b = new wxButton(chips_host_, wxID_ANY, labels[i], wxDefaultPosition, wxDefaultSize, wxBU_EXACTFIT);
        Theme::style_button_secondary(b, ctrl_h);
        const int idx = static_cast<int>(i);
        b->Bind(wxEVT_BUTTON, [this, idx](wxCommandEvent&) {
            if (!destroying_) select_category(idx);
        });
        chips_.push_back(b);
    }
    selected_chip_ = 0;
    chip_first_ = 0;
    style_chips();
    layout_chips();
}

void VisualCatalogPanel::style_chips() {
    const int ctrl_h = Theme::is_touch() ? 48 : 36;
    for (std::size_t i = 0; i < chips_.size(); ++i) {
        if (static_cast<int>(i) == selected_chip_) {
            Theme::style_button_primary(chips_[i], ctrl_h);
        } else {
            Theme::style_button_secondary(chips_[i], ctrl_h);
        }
        chips_[i]->Refresh();
    }
}

void VisualCatalogPanel::layout_chips() {
    if (!chips_host_ || chips_.empty()) return;
    const int W = chips_host_->GetClientSize().GetWidth();
    const int H = chips_host_->GetClientSize().GetHeight();
    if (W <= 0) return;
    const int gap = Theme::px(this, 8);
    const int arrow_w = Theme::px(this, Theme::is_touch() ? 48 : 36);
    std::vector<int> widths;
    int total = 0;
    for (auto* b : chips_) {
        int tw = 0, th = 0;
        const wxFont chip_font = b->GetFont();
        b->GetTextExtent(b->GetLabel(), &tw, &th, nullptr, nullptr, &chip_font);
        const int w = tw + 2 * Theme::px(this, 16);
        widths.push_back(w);
        total += w + gap;
    }
    total -= gap;
    const bool overflow = total > W;
    chip_prev_->Show(overflow);
    chip_next_->Show(overflow);
    int x0 = 0, x1 = W;
    if (overflow) {
        x0 = arrow_w + gap;
        x1 = W - arrow_w - gap;
        chip_prev_->SetSize(0, 0, arrow_w, H);
        chip_next_->SetSize(W - arrow_w, 0, arrow_w, H);
    } else {
        chip_first_ = 0;
    }
    chip_first_ = std::clamp(chip_first_, 0, static_cast<int>(chips_.size()) - 1);
    int x = x0;
    chip_last_ = chip_first_ - 1;
    for (std::size_t i = 0; i < chips_.size(); ++i) {
        const bool before = static_cast<int>(i) < chip_first_;
        if (before || x + widths[i] > x1) {
            // El primero visible siempre se muestra, aunque sea más ancho que el espacio.
            if (!(static_cast<int>(i) == chip_first_)) {
                chips_[i]->Hide();
                continue;
            }
        }
        chips_[i]->SetSize(x, 0, std::min(widths[i], std::max(x1 - x, 1)), H);
        chips_[i]->Show();
        x += widths[i] + gap;
        chip_last_ = static_cast<int>(i);
    }
    // Los siguientes al último visible quedan ocultos
    for (std::size_t i = chip_last_ + 1; i < chips_.size(); ++i) chips_[i]->Hide();
    chip_prev_->Enable(chip_first_ > 0);
    chip_next_->Enable(chip_last_ < static_cast<int>(chips_.size()) - 1);
}

void VisualCatalogPanel::select_category(int chip_index) {
    if (chip_index == selected_chip_) return;
    selected_chip_ = chip_index;
    offset_ = 0;
    style_chips();
    reload_page();
}

// ------------------------------------------------------------------------------------------------ búsqueda

void VisualCatalogPanel::on_search_text() {
    if (destroying_) return;
    search_timer_.Start(kSearchDebounceMs, wxTIMER_ONE_SHOT);
}

void VisualCatalogPanel::on_search_timer(wxTimerEvent&) {
    if (destroying_ || IsBeingDeleted()) return;
    query_ = std::string(txt_search_->GetValue().ToUTF8().data());
    offset_ = 0;
    reload_page();
}

// ------------------------------------------------------------------------------------------------ medidas

void VisualCatalogPanel::compute_metrics() {
    const bool touch = Theme::is_touch();
    thumb_px_ = Theme::px(this, touch ? 64 : 56);
    const wxFont name_font = Theme::get_font_body(wxFONTWEIGHT_MEDIUM);
    const wxFont price_font = Theme::get_font_subtitle(wxFONTWEIGHT_BOLD);
    const wxFont status_font = Theme::get_font_small(wxFONTWEIGHT_BOLD);
    const wxFont btn_font = touch ? Theme::get_font_small(wxFONTWEIGHT_BOLD) : Theme::get_font_body(wxFONTWEIGHT_BOLD);
    int w = 0, name_h = 0, price_h = 0, status_h = 0, add_text_w = 0, add_text_h = 0;
    GetTextExtent(wxT("Ag"), &w, &name_h, nullptr, nullptr, &name_font);
    GetTextExtent(wxT("$0.00"), &w, &price_h, nullptr, nullptr, &price_font);
    GetTextExtent(wxT("Ag"), &w, &status_h, nullptr, nullptr, &status_font);
    GetTextExtent(wxT("+ imp."), &tax_label_w_, &w, nullptr, nullptr, &status_font);
    GetTextExtent(wxT("Agregar"), &add_text_w, &add_text_h, nullptr, nullptr, &btn_font);
    if (touch) {
        add_w_ = std::max(add_text_w + Theme::px(this, 16), Theme::px(this, 64));
        add_h_ = std::max(Theme::px(this, 22) + Theme::px(this, 4) + add_text_h + Theme::px(this, 14), Theme::px(this, 64));
    } else {
        add_h_ = Theme::px(this, 36);
        add_w_ = std::max(add_text_w + 2 * Theme::px(this, 16), Theme::px(this, 92));
    }
    // Alto mínimo de la tarjeta: relleno de 16 arriba y abajo + el mayor entre texto (nombre de 2 líneas + 4 +
    // precio/estado), la imagen y el botón Agregar (cuadro >= 64 en Táctil, 36 en Estándar).
    const int text_h = 2 * name_h + Theme::px(this, 4) + std::max(price_h, status_h);
    card_min_h_ = 2 * Theme::px(this, 16) + std::max({text_h, thumb_px_, add_h_});
}

void VisualCatalogPanel::ensure_slots(std::size_t count) {
    const bool touch = Theme::is_touch();
    const int pad = Theme::px(this, 16);
    const int gap = Theme::px(this, 12);
    while (slots_.size() < count) {
        CardSlot s;
        s.panel = new CardPanel(grid_host_);
        auto* h = new wxBoxSizer(wxHORIZONTAL);
        s.thumb = new wxStaticBitmap(s.panel, wxID_ANY, placeholder_bitmap(), wxDefaultPosition, wxSize(thumb_px_, thumb_px_));
        s.thumb->SetMinSize(wxSize(thumb_px_, thumb_px_));
        s.name = new wxStaticText(s.panel, wxID_ANY, wxEmptyString);
        s.name->SetFont(Theme::get_font_body(wxFONTWEIGHT_MEDIUM));
        s.name->SetForegroundColour(Theme::ColorText);
        s.price = new wxStaticText(s.panel, wxID_ANY, wxEmptyString);
        s.price->SetFont(Theme::get_font_subtitle(wxFONTWEIGHT_BOLD));
        s.price->SetForegroundColour(Theme::ColorBrand);
        s.status = new wxStaticText(s.panel, wxID_ANY, wxEmptyString);
        s.status->SetFont(Theme::get_font_small(wxFONTWEIGHT_BOLD));
        s.tax = new wxStaticText(s.panel, wxID_ANY, wxT("+ imp."));
        s.tax->SetFont(Theme::get_font_small(wxFONTWEIGHT_BOLD));
        s.tax->SetForegroundColour(Theme::ColorTextMuted);
        s.add = new wxButton(s.panel, wxID_ANY, wxT("Agregar"), wxDefaultPosition, wxDefaultSize,
                             touch ? wxBU_EXACTFIT : 0);
        if (touch) {
            ui::style_tile_button(s.add, wxT("Agregar"), "add", ui::TileTone::Brand,
                                  64, 64, 22, 16, Theme::get_font_small(wxFONTWEIGHT_BOLD));
            add_w_ = std::max(add_w_, s.add->GetMinWidth());
            add_h_ = std::max(add_h_, s.add->GetMinHeight());
            s.add->SetMinSize(wxSize(add_w_, add_h_));
        } else {
            Theme::style_button_primary(s.add, 36);
            s.add->SetMinSize(wxSize(add_w_, add_h_));
        }

        auto* text_col = new wxBoxSizer(wxVERTICAL);
        text_col->Add(s.name, 0, wxEXPAND);
        text_col->AddSpacer(Theme::px(this, 4));
        auto* price_row = new wxBoxSizer(wxHORIZONTAL);
        price_row->Add(s.price, 0, wxALIGN_CENTER_VERTICAL);
        s.tax_gap = price_row->AddSpacer(Theme::px(this, 8));
        price_row->Add(s.tax, 0, wxALIGN_CENTER_VERTICAL);
        price_row->AddSpacer(Theme::px(this, 8));
        s.price_row = price_row;
        price_row->Add(s.status, 0, wxALIGN_CENTER_VERTICAL);
        text_col->Add(price_row, 0, wxEXPAND);

        h->AddSpacer(pad);
        h->Add(s.thumb, 0, wxALIGN_CENTER_VERTICAL);
        h->AddSpacer(gap);
        h->Add(text_col, 1, wxALIGN_CENTER_VERTICAL);
        h->AddSpacer(gap);
        h->Add(s.add, 0, wxALIGN_CENTER_VERTICAL);
        h->AddSpacer(pad);
        s.panel->SetSizer(h);

        const std::size_t idx = slots_.size();
        s.add->Bind(wxEVT_BUTTON, [this, idx](wxCommandEvent&) {
            if (!destroying_) on_card_add(idx);
        });
        // Tocar cualquier parte de la tarjeta también agrega (el botón es la acción visible)
        auto tap = [this, idx](wxMouseEvent& e) {
            e.Skip();
            if (!destroying_) on_card_add(idx);
        };
        s.panel->Bind(wxEVT_LEFT_UP, tap);
        s.thumb->Bind(wxEVT_LEFT_UP, tap);
        s.name->Bind(wxEVT_LEFT_UP, tap);
        s.price->Bind(wxEVT_LEFT_UP, tap);
        s.status->Bind(wxEVT_LEFT_UP, tap);
        s.tax->Bind(wxEVT_LEFT_UP, tap);
        s.panel->Hide();
        slots_.push_back(s);
    }
}

wxBitmap VisualCatalogPanel::placeholder_bitmap() {
    if (placeholder_.IsOk() && placeholder_.GetWidth() == thumb_px_) return placeholder_;
    wxBitmap bmp(thumb_px_, thumb_px_);
    {
        wxMemoryDC dc(bmp);
        dc.SetBackground(wxBrush(Theme::ColorSurfaceSubtle));
        dc.Clear();
        dc.SetPen(wxPen(Theme::ColorBorderSubtle));
        dc.SetBrush(*wxTRANSPARENT_BRUSH);
        dc.DrawRectangle(0, 0, thumb_px_, thumb_px_);
        const int icon = std::max(16, thumb_px_ / 2);
        wxBitmapBundle bundle = Theme::get_icon("inventory_2", wxSize(icon, icon), Theme::ColorTextMuted);
        wxBitmap ib = bundle.GetBitmap(wxSize(icon, icon));
        if (ib.IsOk()) dc.DrawBitmap(ib, (thumb_px_ - ib.GetWidth()) / 2, (thumb_px_ - ib.GetHeight()) / 2, true);
    }
    placeholder_ = bmp;
    return placeholder_;
}

void VisualCatalogPanel::on_grid_size() {
    if (destroying_ || !grid_host_) return;
    layout_cards();
}

void VisualCatalogPanel::layout_cards() {
    const int W = grid_host_->GetClientSize().GetWidth();
    const int H = grid_host_->GetClientSize().GetHeight();
    if (W <= 0 || H <= 0) return;
    const bool touch = Theme::is_touch();
    const int gap = Theme::px(this, 12);
    // Ancho mínimo de tarjeta: relleno de 16 a cada lado + imagen + dos separaciones + botón Agregar + al menos
    // 100 (Estándar) o 120 (Táctil) lógicos para el texto, de modo que el nombre en dos líneas no se trunque.
    // B26: con productos "+ imp." la fila del precio lleva además la etiqueta y su separación.
    const int tax_extra = plus_tax_seen_ ? tax_label_w_ + Theme::px(this, 8) : 0;
    const int min_w = 2 * Theme::px(this, 16) + thumb_px_ + 2 * gap + add_w_ + Theme::px(this, touch ? 120 : 100) + tax_extra;
    // Columnas y filas con el tamaño medido del área (no hay constantes por resolución).
    cols_ = std::max(1, (W + gap) / (min_w + gap));
    rows_ = std::max(1, (H + gap) / (card_min_h_ + gap));
    const std::size_t new_page = static_cast<std::size_t>(cols_) * static_cast<std::size_t>(rows_);
    const bool page_changed = new_page != page_size_;
    page_size_ = new_page;
    ensure_slots(page_size_);

    // Las tarjetas llenan el ancho y el alto del área (sin franjas).
    int card_w0 = W;
    for (std::size_t i = 0; i < slots_.size(); ++i) {
        if (i >= page_size_) { slots_[i].panel->Hide(); continue; }
        const int r = static_cast<int>(i) / cols_;
        const int c = static_cast<int>(i) % cols_;
        const int x0 = c * (W + gap) / cols_;
        const int x1 = (c + 1) * (W + gap) / cols_ - gap;
        const int y0 = r * (H + gap) / rows_;
        const int y1 = (r + 1) * (H + gap) / rows_ - gap;
        slots_[i].panel->SetSize(x0, y0, x1 - x0, y1 - y0);
        card_w0 = std::min(card_w0, x1 - x0);
    }
    // Ancho disponible para el texto: tarjeta − relleno − imagen − separaciones − botón.
    text_w_ = std::max(Theme::px(this, 60), card_w0 - 2 * Theme::px(this, 16) - thumb_px_ - 2 * gap - add_w_);

    if (page_changed) {
        reload_page();
    } else {
        fill_cards();
    }
}

// ------------------------------------------------------------------------------------------------ datos

void VisualCatalogPanel::reload_page() {
    if (destroying_ || page_size_ == 0) return;
    products_.clear();
    has_next_ = false;
    wxString error;
    if (!services_.catalog_service) {
        error = wxT("El catálogo no está disponible.");
    } else {
        std::optional<std::string> category;
        if (selected_chip_ > 0 && selected_chip_ - 1 < static_cast<int>(categories_.size())) {
            category = categories_[selected_chip_ - 1];
        }
        // page_size + 1 para saber si hay página siguiente sin pedir el total.
        auto res = services_.catalog_service->search_products(query_, category, offset_, page_size_ + 1, false);
        if (!res.is_success()) {
            error = wxString::FromUTF8(res.error_message().c_str());
        } else {
            products_ = res.value();
            if (products_.empty() && offset_ > 0) {
                // La página quedó vacía (p. ej. cambió el catálogo): volver a la anterior.
                offset_ = offset_ > page_size_ ? offset_ - page_size_ : 0;
                auto retry = services_.catalog_service->search_products(query_, category, offset_, page_size_ + 1, false);
                if (retry.is_success()) products_ = retry.value();
            }
            if (products_.size() > page_size_) {
                has_next_ = true;
                products_.resize(page_size_);
            }
        }
    }
    if (!error.empty()) {
        lbl_empty_->SetLabel(error);
    } else if (products_.empty()) {
        lbl_empty_->SetLabel(query_.empty() && selected_chip_ == 0
            ? wxT("No hay productos para vender.") : wxT("No hay productos que coincidan."));
    }
    fill_cards();
    update_nav();
    // B26: la primera página con productos "+ imp." ensancha la tarjeta mínima; se redistribuye una sola vez.
    if (!plus_tax_seen_ && std::any_of(products_.begin(), products_.end(), [](const contracts::ProductDto& p) { return p.price_plus_tax; })) {
        plus_tax_seen_ = true;
        layout_cards();
    }
}

void VisualCatalogPanel::update_nav() {
    const std::size_t page_no = page_size_ > 0 ? offset_ / page_size_ + 1 : 1;
    lbl_page_->SetLabel(wxString::Format(wxT("Página %zu"), page_no));
    btn_prev_->Enable(offset_ > 0);
    btn_next_->Enable(has_next_);
    Layout();
}

void VisualCatalogPanel::fill_cards() {
    pending_thumbs_.clear();
    for (std::size_t i = 0; i < slots_.size(); ++i) fill_slot(i);
    const bool empty = products_.empty();
    lbl_empty_->Show(empty);
    if (empty) {
        const wxSize sz = grid_host_->GetClientSize();
        const wxSize best = lbl_empty_->GetBestSize();
        lbl_empty_->SetSize((sz.x - best.x) / 2, std::max(0, sz.y / 3), best.x, best.y);
    }
    schedule_thumbnails();
}

void VisualCatalogPanel::fill_slot(std::size_t i) {
    auto& s = slots_[i];
    if (i >= products_.size() || i >= page_size_) {
        s.panel->Hide();
        s.shown_product_id.clear();
        return;
    }
    const auto& p = products_[i];
    const bool out = p.stock_status == "OUT";
    const bool low = p.stock_status == "LOW";

    const wxFont name_font = Theme::get_font_body(wxFONTWEIGHT_MEDIUM);
    s.name->SetLabel(wrap_two_lines(this, name_font, wxString::FromUTF8(p.name.c_str()), text_w_));
    s.price->SetLabel(wxString::FromUTF8(p.price.to_string().c_str()));
    if (out) {
        s.status->SetLabel(wxT("Agotado"));
        s.status->SetForegroundColour(Theme::ColorError);
    } else if (low) {
        s.status->SetLabel(wxT("Poco"));
        s.status->SetForegroundColour(Theme::ColorAccentText);
    } else if (p.is_combo) {
        s.status->SetLabel(wxT("Combo"));
        s.status->SetForegroundColour(Theme::ColorBrandDeep);
    } else {
        s.status->SetLabel(wxEmptyString);
    }
    s.status->Show(!s.status->GetLabel().empty());
    // B26: la etiqueta la decide el servicio (p.price_plus_tax); la pantalla no calcula impuestos.
    s.tax_gap->Show(p.price_plus_tax);
    s.price_row->Show(s.tax, p.price_plus_tax);
    s.name->SetForegroundColour(out ? Theme::ColorTextMuted : Theme::ColorText);
    s.price->SetForegroundColour(out ? Theme::ColorTextMuted : Theme::ColorBrand);
    s.panel->set_card_background(out ? Theme::ColorSurfaceSubtle : Theme::ColorSurface);
    const bool touch = Theme::is_touch();
    if (touch) {
        ui::style_tile_button(
            s.add, wxT("Agregar"), "add",
            out ? ui::TileTone::Disabled : ui::TileTone::Brand,
            64, 64, 22, 16,
            Theme::get_font_small(out ? wxFONTWEIGHT_MEDIUM : wxFONTWEIGHT_BOLD));
        s.add->SetMinSize(wxSize(add_w_, add_h_));
    } else {
        if (out) {
            ui::style_disabled_button(s.add, 36);
        } else {
            Theme::style_button_primary(s.add, 36);
        }
        s.add->SetMinSize(wxSize(add_w_, add_h_));
    }
    s.add->Enable(!out);
    s.add->SetToolTip(out ? wxString(wxT("Agotado")) : wxString(wxT("Agregar al pedido")));

    // Miniatura: solo la de la tarjeta visible; el marcador se queda si no hay imagen o falla.
    bool loaded = false;
    if (p.has_image) {
        if (const wxBitmap* cached = thumbs_->get(p.id)) {
            s.thumb->SetBitmap(*cached);
            loaded = true;
        }
    }
    if (!loaded) {
        s.thumb->SetBitmap(placeholder_bitmap());
        if (p.has_image && !thumbs_->failed(p.id)) pending_thumbs_.push_back(i);
    }
    s.shown_product_id = p.id;
    s.panel->Show();
    s.panel->Layout();
    s.panel->Refresh();
}

// ------------------------------------------------------------------------------------------------ miniaturas

void VisualCatalogPanel::schedule_thumbnails() {
    if (pending_thumbs_.empty() || thumb_pump_active_) return;
    thumb_pump_active_ = true;
    CallAfter([this]() { process_next_thumbnail(); });
}

void VisualCatalogPanel::process_next_thumbnail() {
    if (destroying_ || IsBeingDeleted()) return;
    if (pending_thumbs_.empty()) {
        thumb_pump_active_ = false;
        return;
    }
    const std::size_t i = pending_thumbs_.front();
    pending_thumbs_.erase(pending_thumbs_.begin());
    if (i < slots_.size() && i < products_.size() && services_.catalog_service) {
        const auto& p = products_[i];
        if (p.has_image && !thumbs_->failed(p.id) && !thumbs_->get(p.id)) {
            bool ok = false;
            auto img_res = services_.catalog_service->get_product_image(p.id);
            if (img_res.is_success() && !img_res.value().thumbnail_blob.empty()) {
                const auto& blob = img_res.value().thumbnail_blob;
                // Una imagen dañada no debe abrir diálogos del registro de wx: solo deja el marcador.
                wxLogNull silence_image_errors;
                wxMemoryInputStream mis(blob.data(), blob.size());
                wxImage img;
                if (img.LoadFile(mis) && img.IsOk() && img.GetWidth() > 0 && img.GetHeight() > 0) {
                    const double k = std::min(static_cast<double>(thumb_px_) / img.GetWidth(),
                                              static_cast<double>(thumb_px_) / img.GetHeight());
                    const int nw = std::max(1, static_cast<int>(img.GetWidth() * k));
                    const int nh = std::max(1, static_cast<int>(img.GetHeight() * k));
                    img.Rescale(nw, nh, wxIMAGE_QUALITY_HIGH);
                    wxBitmap bmp(thumb_px_, thumb_px_);
                    {
                        wxMemoryDC dc(bmp);
                        dc.SetBackground(wxBrush(Theme::ColorSurfaceSubtle));
                        dc.Clear();
                        dc.DrawBitmap(wxBitmap(img), (thumb_px_ - nw) / 2, (thumb_px_ - nh) / 2, true);
                    }
                    thumbs_->put(p.id, bmp);
                    if (slots_[i].shown_product_id == p.id) slots_[i].thumb->SetBitmap(bmp);
                    ok = true;
                }
            }
            if (!ok) thumbs_->mark_failed(p.id);
        }
    }
    if (pending_thumbs_.empty()) {
        thumb_pump_active_ = false;
    } else {
        CallAfter([this]() { process_next_thumbnail(); });
    }
}

// ------------------------------------------------------------------------------------------------ carrito y cobro

void VisualCatalogPanel::refresh_cart() {
    if (!services_.cart_service) return;
    auto res = services_.cart_service->get_cart();
    if (!res.is_success()) return;
    summary_->update(res.value());
}

void VisualCatalogPanel::on_card_add(std::size_t slot) {
    if (slot >= products_.size() || !services_.cart_service) return;
    const auto& p = products_[slot];
    if (p.stock_status == "OUT") return;   // agotado: no se agrega (la regla es del servicio)
    auto res = services_.cart_service->add_item(p.id, 1, "");
    if (!res.is_success()) {
        // El mensaje es el del servicio, tal cual; después se recarga la página para no mostrar «disponible».
        ConfirmActionDialog::show_notice(this, wxT("No se pudo agregar"),
                                         wxString::FromUTF8(res.error_message().c_str()), true);
        if (destroying_) return;
        reload_page();
        refresh_cart();
        return;
    }
    idempotency_key_.clear();
    summary_->update(res.value());
}

void VisualCatalogPanel::on_line_minus(const contracts::CartItemDto& item) {
    if (!services_.cart_service) return;
    auto res = item.quantity <= 1
        ? services_.cart_service->remove_item(item.line_id)
        : services_.cart_service->update_quantity(item.line_id, item.quantity - 1);
    if (!res.is_success()) {
        ConfirmActionDialog::show_notice(this, wxT("No se pudo quitar"),
                                         wxString::FromUTF8(res.error_message().c_str()), true);
        return;
    }
    idempotency_key_.clear();
    summary_->update(res.value());
}

void VisualCatalogPanel::on_line_plus(const contracts::CartItemDto& item) {
    if (!services_.cart_service) return;
    auto res = services_.cart_service->update_quantity(item.line_id, item.quantity + 1);
    if (!res.is_success()) {
        ConfirmActionDialog::show_notice(this, wxT("No se pudo agregar"),
                                         wxString::FromUTF8(res.error_message().c_str()), true);
        if (destroying_) return;
        reload_page();
        refresh_cart();
        return;
    }
    idempotency_key_.clear();
    summary_->update(res.value());
}

void VisualCatalogPanel::on_line_remove(const contracts::CartItemDto& item) {
    if (!services_.cart_service) return;
    auto res = services_.cart_service->remove_item(item.line_id);
    if (!res.is_success()) {
        ConfirmActionDialog::show_notice(this, wxT("No se pudo quitar"),
                                         wxString::FromUTF8(res.error_message().c_str()), true);
        return;
    }
    idempotency_key_.clear();
    summary_->update(res.value());
}

void VisualCatalogPanel::on_checkout(std::optional<contracts::PaymentMethod> initial_method) {
    const auto outcome = run_checkout(this, services_, idempotency_key_, [this](bool busy) {
        if (summary_) summary_->set_checkout_busy(busy);
    }, initial_method);
    if (destroying_) return;
    if (outcome == CheckoutOutcome::NoShift) {
        summary_->update_shift(services_);
    } else if (outcome == CheckoutOutcome::Sold || outcome == CheckoutOutcome::Conflict || outcome == CheckoutOutcome::Failed) {
        refresh_cart();   // B21: un rechazo puede haber quitado el descuento autorizado
        reload_page();   // las existencias cambiaron con la venta
    }
    focus_search();
}

void VisualCatalogPanel::on_manual_discount() {
    if (!services_.cart_service) return;
    auto cart = services_.cart_service->get_cart();
    if (!cart.is_success() || cart.value().items.empty()) {
        ConfirmActionDialog::show_notice(this, wxString::FromUTF8("Descuento"),
                                         wxString::FromUTF8("Agregue productos antes de aplicar un descuento."), false);
        return;
    }
    {
        ManualDiscountDialog dlg(this, services_.cart_service);
        dlg.ShowModal();
    }
    if (destroying_) return;
    idempotency_key_.clear();
    refresh_cart();
    focus_search();
}

void VisualCatalogPanel::on_cancel_order() {
    if (run_cancel_order(this, services_, idempotency_key_)) {
        refresh_cart();
        reload_page();
    }
    focus_search();
}

void VisualCatalogPanel::focus_search() {
    if (destroying_ || IsBeingDeleted() || !txt_search_) return;
    if (txt_search_->IsShownOnScreen() && txt_search_->IsEnabled()) {
        txt_search_->SetFocus();
    }
}

void VisualCatalogPanel::hide_scan_status() {
    scan_status_timer_.Stop();
    if (!pnl_scan_status_ || !lbl_scan_status_) return;
    if (pnl_scan_status_->IsShown()) {
        lbl_scan_status_->SetLabel(wxEmptyString);
        pnl_scan_status_->Hide();
        Layout();
    }
}

void VisualCatalogPanel::show_scan_status(const wxString& message, bool is_error) {
    if (destroying_ || !pnl_scan_status_ || !lbl_scan_status_) return;
    pnl_scan_status_->SetBackgroundColour(is_error ? Theme::ColorErrorSoft : Theme::ColorSuccessSoft);
    lbl_scan_status_->SetForegroundColour(is_error ? Theme::ColorError : Theme::ColorSuccess);

    int max_w = grid_host_ ? (grid_host_->GetSize().GetWidth() - Theme::px(this, 16)) : Theme::px(this, 320);
    if (max_w < Theme::px(this, 160)) max_w = Theme::px(this, 320);

    lbl_scan_status_->SetMinSize(wxDefaultSize);
    lbl_scan_status_->SetLabel(message);
    lbl_scan_status_->Wrap(max_w);
    lbl_scan_status_->InvalidateBestSize();
    wxClientDC dc(lbl_scan_status_);
    dc.SetFont(lbl_scan_status_->GetFont());
    const wxSize ext = dc.GetMultiLineTextExtent(lbl_scan_status_->GetLabel());
    lbl_scan_status_->SetMinSize(wxSize(-1, ext.GetHeight() + Theme::px(this, 2)));

    pnl_scan_status_->Show();
    pnl_scan_status_->Layout();
    Layout();
    scan_status_timer_.StartOnce(4000);
}

void VisualCatalogPanel::on_search_enter() {
    if (destroying_ || processing_scan_ || !txt_search_) return;
    struct ScanGuard {
        bool& flag;
        explicit ScanGuard(bool& f) : flag(f) { flag = true; }
        ~ScanGuard() { flag = false; }
    } guard(processing_scan_);

    search_timer_.Stop();
    wxString raw = txt_search_->GetValue();
    raw.Trim(true).Trim(false);
    const std::string code = std::string(raw.ToUTF8().data());
    if (code.empty()) {
        query_.clear();
        offset_ = 0;
        reload_page();
        focus_search();
        return;
    }

    if (services_.catalog_service && services_.cart_service) {
        auto exact = services_.catalog_service->get_product_by_sku_or_barcode(code);
        if (exact.is_success()) {
            // Coincidencia exacta: limpiar búsqueda de inmediato para escaneos consecutivos sin pérdidas.
            txt_search_->ChangeValue(wxEmptyString);
            const auto& prod = exact.value();

            if (prod.is_active && prod.stock_tracked && prod.stock_status == "OUT") {
                show_scan_status(wxString::FromUTF8(contracts::format_out_of_stock_scan_message(prod).c_str()), true);
                focus_search();
                return;
            }

            auto add_res = services_.cart_service->add_item(prod.id, 1, "");
            if (!add_res.is_success()) {
                show_scan_status(wxString::FromUTF8(add_res.error_message().c_str()), true);
                focus_search();
                return;
            }

            idempotency_key_.clear();
            summary_->update(add_res.value());
            show_scan_status(
                wxString::Format(wxT("Agregado: %s (x1)"), wxString::FromUTF8(prod.name.c_str())),
                false
            );
            focus_search();
            return;
        }
    }

    // Sin coincidencia exacta: búsqueda normal por texto.
    hide_scan_status();
    query_ = code;
    offset_ = 0;
    reload_page();
    focus_search();
}

} // namespace app::frontend
