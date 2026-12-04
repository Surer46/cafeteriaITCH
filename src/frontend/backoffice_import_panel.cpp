#include "src/frontend/backoffice_import_panel.hpp"
#include "src/frontend/confirm_action_dialog.hpp"
#include "src/frontend/theme.hpp"
#include "src/frontend/ui_helpers.hpp"
#include <wx/dcclient.h>
#include <wx/filedlg.h>
#include <wx/filename.h>
#include <algorithm>
#include <filesystem>
#include <fstream>

namespace app::frontend {

namespace {

wxString from_utf8(const std::string& s) { return wxString::FromUTF8(s.c_str()); }

wxButton* make_button(wxWindow* parent, const wxString& label, bool primary, int height) {
    auto* b = new wxButton(parent, wxID_ANY, label);
    if (primary) Theme::style_button_primary(b, height);
    else Theme::style_button_secondary(b, height);
    const int w = b->GetTextExtent(label).GetWidth() + Theme::px(b, Theme::is_touch() ? 36 : 28);
    b->InvalidateBestSize();
    b->SetMinSize(wxSize(std::max(w, b->GetBestSize().GetWidth()), std::max(Theme::px(b, height), b->GetBestSize().GetHeight())));
    return b;
}

const char* template_file_name(contracts::ImportKind kind) {
    switch (kind) {
        case contracts::ImportKind::Products: return "productos.csv";
        case contracts::ImportKind::Ingredients: return "ingredientes.csv";
        case contracts::ImportKind::Recipes: return "recetas.csv";
        case contracts::ImportKind::ProductTaxes: return "impuestos_productos.csv";
    }
    return "datos.csv";
}

} // namespace

BackofficeImportPanel::BackofficeImportPanel(wxWindow* parent, std::shared_ptr<contracts::IImportService> import_service,
                                             std::shared_ptr<contracts::IAccountService> account_service,
                                             std::shared_ptr<contracts::ITaxService> tax_service)
    : wxPanel(parent, wxID_ANY), import_service_(std::move(import_service)), account_service_(std::move(account_service)),
      tax_service_(std::move(tax_service)) {
    SetBackgroundColour(Theme::ColorBackground);
    allowed_ = import_service_ && account_service_ && account_service_->has_permission("inventory.manage_products");
    build_ui();
    Bind(wxEVT_SIZE, [this](wxSizeEvent& evt) {
        evt.Skip();
        CallAfter([this]() {
            if (!destroying_ && !IsBeingDeleted()) on_resize();
        });
    });
    CallAfter([this]() {
        if (!destroying_ && !IsBeingDeleted()) on_resize();
    });
}

BackofficeImportPanel::~BackofficeImportPanel() {
    destroying_ = true;
    DestroyChildren();
}

void BackofficeImportPanel::build_ui() {
    const bool touch = Theme::is_touch();
    const int ctrl_h = touch ? 48 : 34;
    auto* root = new wxBoxSizer(wxVERTICAL);

    if (!allowed_) {
        auto* msg = new wxStaticText(this, wxID_ANY, wxString::FromUTF8("Sin permiso para importar datos. Pide el permiso al Dueño."));
        msg->SetFont(Theme::get_font_subtitle(wxFONTWEIGHT_BOLD));
        msg->SetForegroundColour(Theme::ColorError);
        root->Add(msg, 0, wxALL, Theme::px(this, 20));
        SetSizer(root);
        return;
    }

    // Todo vive en un área con desplazamiento solo vertical: en pantalla completa y 1200x720 cabe sin barra.
    scroll_ = new wxScrolledWindow(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxVSCROLL | wxBORDER_NONE);
    scroll_->SetBackgroundColour(Theme::ColorBackground);
    scroll_->SetScrollRate(0, Theme::px(this, 12));
    auto* content = new wxBoxSizer(wxVERTICAL);

    // Tarjeta 1: archivos y acciones
    files_card_ = new CardPanel(scroll_);
    auto* files_outer = new wxBoxSizer(wxVERTICAL);
    auto* files_sizer = new wxBoxSizer(wxVERTICAL);
    auto* title = new wxStaticText(files_card_, wxID_ANY, wxString::FromUTF8("Importar datos"));
    title->SetFont(Theme::get_font_subtitle(wxFONTWEIGHT_BOLD));
    title->SetForegroundColour(Theme::ColorBrandDeep);
    files_sizer->Add(title, 0, wxBOTTOM, Theme::px(this, 4));
    help_text_ = wxString::FromUTF8(
        "Llena solo los archivos CSV que necesites. Productos, ingredientes y recetas solo crean registros nuevos: no "
        "actualiza lo que ya existe ni importa combos, promociones, imágenes o cuentas. «Impuestos de productos» cambia "
        "solo impuesto y claves de productos y combos existentes.");
    lbl_help_ = new wxStaticText(files_card_, wxID_ANY, help_text_);
    lbl_help_->SetFont(Theme::get_font_small());
    lbl_help_->SetForegroundColour(Theme::ColorTextSecondary);
    files_sizer->Add(lbl_help_, 0, wxEXPAND | wxBOTTOM, Theme::px(this, 8));

    for (auto& row : files_) build_file_row(row, files_card_, files_sizer, ctrl_h);

    auto* actions = new wxBoxSizer(wxHORIZONTAL);
    btn_validate_ = make_button(files_card_, wxString::FromUTF8("Validar"), true, ctrl_h);
    btn_import_ = make_button(files_card_, wxString::FromUTF8("Importar"), false, ctrl_h);
    btn_import_->Enable(false);
    lbl_summary_ = new wxStaticText(files_card_, wxID_ANY, wxEmptyString);
    lbl_summary_->SetFont(Theme::get_font_body(wxFONTWEIGHT_MEDIUM));
    actions->Add(btn_validate_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, Theme::px(this, 8));
    actions->Add(btn_import_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, Theme::px(this, 12));
    actions->Add(lbl_summary_, 1, wxALIGN_CENTER_VERTICAL);
    files_sizer->Add(actions, 0, wxEXPAND | wxTOP, Theme::px(this, 4));

    lbl_warnings_ = new wxStaticText(files_card_, wxID_ANY, wxEmptyString);
    lbl_warnings_->SetFont(Theme::get_font_small(wxFONTWEIGHT_MEDIUM));
    lbl_warnings_->SetForegroundColour(Theme::ColorAccentText);
    lbl_warnings_->Hide();
    files_sizer->Add(lbl_warnings_, 0, wxEXPAND | wxTOP, Theme::px(this, 8));

    files_outer->Add(files_sizer, 1, wxEXPAND | wxALL, Theme::px(this, 16));
    files_card_->SetSizer(files_outer);
    content->Add(files_card_, 0, wxEXPAND | wxBOTTOM, Theme::px(this, 12));

    // Tarjeta 2: vista previa fila por fila
    preview_card_ = new CardPanel(scroll_);
    auto* preview_outer = new wxBoxSizer(wxVERTICAL);
    auto* preview_sizer = new wxBoxSizer(wxVERTICAL);
    lbl_empty_ = new wxStaticText(preview_card_, wxID_ANY, wxString::FromUTF8("Elige uno o varios archivos y toca «Validar»."),
                                  wxDefaultPosition, wxDefaultSize, wxALIGN_CENTRE_HORIZONTAL);
    lbl_empty_->SetFont(Theme::get_font_body());
    lbl_empty_->SetForegroundColour(Theme::ColorTextSecondary);
    preview_sizer->Add(lbl_empty_, 1, wxEXPAND | wxTOP, Theme::px(this, 8));
    list_ = new wxListCtrl(preview_card_, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxLC_REPORT | wxLC_SINGLE_SEL);
    list_->SetFont(Theme::get_font_body());
    list_->SetBackgroundColour(Theme::ColorSurface);
    list_->AppendColumn(wxString::FromUTF8("Archivo"));
    list_->AppendColumn(wxString::FromUTF8("Fila"));
    list_->AppendColumn(wxString::FromUTF8("Estado"));
    list_->AppendColumn(wxString::FromUTF8("Motivo"));
    if (touch) ui::apply_touch_row_height(list_);
    list_->Hide();
    preview_sizer->Add(list_, 1, wxEXPAND);
    lbl_detail_ = new wxStaticText(preview_card_, wxID_ANY, wxEmptyString);
    lbl_detail_->SetFont(Theme::get_font_small());
    lbl_detail_->SetForegroundColour(Theme::ColorText);
    lbl_detail_->Hide();
    preview_sizer->Add(lbl_detail_, 0, wxEXPAND | wxTOP, Theme::px(this, 8));
    preview_outer->Add(preview_sizer, 1, wxEXPAND | wxALL, Theme::px(this, 16));
    preview_card_->SetSizer(preview_outer);
    preview_card_->SetMinSize(wxSize(-1, Theme::px(this, touch ? 210 : 180)));
    content->Add(preview_card_, 1, wxEXPAND);

    // Ningún texto ni la lista empujan el ancho: el área desplazable solo crece en vertical.
    for (wxStaticText* t : {lbl_help_, lbl_summary_, lbl_warnings_, lbl_empty_, lbl_detail_}) t->SetMinSize(wxSize(Theme::px(this, 10), -1));
    list_->SetMinSize(wxSize(Theme::px(this, 100), Theme::px(this, touch ? 150 : 120)));
    scroll_->SetSizer(content);
    root->Add(scroll_, 1, wxEXPAND);
    SetSizer(root);

    btn_validate_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { if (!destroying_) on_validate(); });
    btn_import_->Bind(wxEVT_BUTTON, [this](wxCommandEvent&) { if (!destroying_) on_import(); });
    list_->Bind(wxEVT_LIST_ITEM_SELECTED, [this](wxListEvent&) { if (!destroying_) update_detail(); });
}

void BackofficeImportPanel::build_file_row(FileRow& row, wxWindow* parent, wxSizer* into, int ctrl_h) {
    const std::size_t index = static_cast<std::size_t>(&row - files_.data());
    row.box = new wxBoxSizer(wxVERTICAL);
    row.row_a = new wxBoxSizer(wxHORIZONTAL);
    row.row_b = new wxBoxSizer(wxHORIZONTAL);
    row.label = new wxStaticText(parent, wxID_ANY, from_utf8(contracts::import_kind_label(row.kind)));
    row.label->SetFont(Theme::get_font_body(wxFONTWEIGHT_BOLD));
    row.label->SetForegroundColour(Theme::ColorText);
    row.field = ui::make_text_field(parent, row.path, ctrl_h, -1, Theme::get_font_body());
    row.path->SetHint(wxString::FromUTF8("Ruta del archivo CSV (opcional)"));
    row.browse = make_button(parent, wxString::FromUTF8("Examinar..."), false, ctrl_h);
    row.save_template = make_button(parent, wxString::FromUTF8("Guardar plantilla"), false, ctrl_h);
    row.box->Add(row.row_a, 0, wxEXPAND);
    row.box->Add(row.row_b, 0, wxEXPAND | wxTOP, Theme::px(this, 6));
    into->Add(row.box, 0, wxEXPAND | wxBOTTOM, Theme::px(this, 8));
    row.path->Bind(wxEVT_TEXT, [this](wxCommandEvent&) { if (!destroying_) on_path_changed(); });
    row.browse->Bind(wxEVT_BUTTON, [this, index](wxCommandEvent&) { if (!destroying_) on_browse(index); });
    row.save_template->Bind(wxEVT_BUTTON, [this, index](wxCommandEvent&) { if (!destroying_) on_save_template(index); });
}

// Etiqueta, campo y botones en una fila; si no caben (con al menos 220 lógicos de campo), los botones bajan.
void BackofficeImportPanel::layout_file_rows(int card_inner_w) {
    int label_w = 0;
    for (const auto& r : files_) label_w = std::max(label_w, r.label->GetBestSize().GetWidth());
    const int gap = Theme::px(this, 8);
    for (auto& r : files_) {
        const int need = label_w + Theme::px(this, 220) + r.browse->GetMinSize().GetWidth() + r.save_template->GetMinSize().GetWidth() + 3 * gap;
        const bool stacked = need > card_inner_w;
        r.row_a->Clear(false);
        r.row_b->Clear(false);
        r.label->SetMinSize(wxSize(label_w, -1));
        r.row_a->Add(r.label, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, gap);
        r.row_a->Add(r.field, 1, wxALIGN_CENTER_VERTICAL);
        wxBoxSizer* target = stacked ? r.row_b : r.row_a;
        if (stacked) target->AddStretchSpacer(1);
        target->Add(r.browse, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, gap);
        target->Add(r.save_template, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, gap);
        r.box->Show(r.row_b, stacked, true);
    }
}

// Envuelve un texto al ancho dado conservando el original (Wrap modifica la etiqueta).
void BackofficeImportPanel::wrap_label(wxStaticText* label, const wxString& text, int width) {
    label->SetLabel(text);
    if (!text.empty()) label->Wrap(width);
    label->InvalidateBestSize();
    label->SetMinSize(wxSize(Theme::px(this, 10), label->GetBestSize().GetHeight()));
}

void BackofficeImportPanel::rewrap_texts(int card_inner_w) {
    const int w = std::max(Theme::px(this, 200), card_inner_w);
    wrap_label(lbl_help_, help_text_, w);
    wrap_label(lbl_warnings_, warnings_text_, w);
    const int used = btn_validate_->GetMinSize().GetWidth() + btn_import_->GetMinSize().GetWidth() + Theme::px(this, 20);
    wrap_label(lbl_summary_, summary_text_, std::max(Theme::px(this, 160), w - used));
    wrap_label(lbl_detail_, detail_text_, w);
}

void BackofficeImportPanel::on_resize() {
    if (!allowed_ || !scroll_) return;
    Layout();
    // Dos pasadas: si aparece la barra vertical, el ancho visible cambia.
    for (int pass = 0; pass < 2; ++pass) {
        const wxSize view = scroll_->GetClientSize();
        if (view.GetWidth() <= 0 || view.GetHeight() <= 0) return;
        const int inner = view.GetWidth() - Theme::px(this, 32);
        layout_file_rows(inner);
        rewrap_texts(inner);
        files_card_->InvalidateBestSize();
        files_card_->Layout();
        const int need_h = scroll_->GetSizer()->GetMinSize().GetHeight();
        scroll_->SetVirtualSize(view.GetWidth(), std::max(view.GetHeight(), need_h));
        scroll_->Layout();
    }
    files_card_->Layout();
    preview_card_->Layout();
    update_columns();
}

contracts::ImportBatchDto BackofficeImportPanel::current_batch() const {
    contracts::ImportBatchDto batch;
    for (const auto& r : files_) {
        wxString v = r.path->GetValue();
        v.Trim().Trim(false);
        // «Copiar como ruta» de Windows pone comillas alrededor
        if (v.length() >= 2 && v.StartsWith(wxT("\"")) && v.EndsWith(wxT("\""))) v = v.Mid(1, v.length() - 2);
        const std::string path(v.ToUTF8().data());
        if (r.kind == contracts::ImportKind::Products) batch.products_path = path;
        else if (r.kind == contracts::ImportKind::Ingredients) batch.ingredients_path = path;
        else if (r.kind == contracts::ImportKind::Recipes) batch.recipes_path = path;
        else batch.product_taxes_path = path;
    }
    return batch;
}

void BackofficeImportPanel::set_summary(const wxString& text, bool is_error) {
    summary_text_ = text;
    lbl_summary_->SetForegroundColour(is_error ? Theme::ColorError : Theme::ColorSuccess);
    lbl_summary_->Refresh();
}

void BackofficeImportPanel::clear_preview(const wxString& empty_message) {
    validated_ok_ = false;
    btn_import_->Enable(false);
    shown_rows_.clear();
    list_->DeleteAllItems();
    list_->Hide();
    lbl_detail_->Hide();
    detail_text_.clear();
    warnings_text_.clear();
    lbl_warnings_->Hide();
    lbl_empty_->SetLabel(empty_message);
    lbl_empty_->Show();
    preview_card_->Layout();
}

void BackofficeImportPanel::on_path_changed() {
    if (validated_ok_ || !shown_rows_.empty()) {
        clear_preview(wxString::FromUTF8("Cambió un archivo: toca «Validar» otra vez."));
    }
    btn_import_->Enable(false);
    if (!summary_text_.empty()) {
        set_summary(wxEmptyString, false);
    }
    on_resize();
}

void BackofficeImportPanel::on_browse(std::size_t index) {
    wxFileDialog dlg(this, wxString::FromUTF8("Elegir archivo CSV"), wxEmptyString, wxEmptyString,
                     wxString::FromUTF8("Archivos CSV (*.csv)|*.csv|Todos los archivos (*.*)|*.*"),
                     wxFD_OPEN | wxFD_FILE_MUST_EXIST);
    if (dlg.ShowModal() != wxID_OK || destroying_) return;
    files_[index].path->SetValue(dlg.GetPath());
}

void BackofficeImportPanel::on_save_template(std::size_t index) {
    auto text = import_service_->get_template(files_[index].kind);
    if (!text.is_success()) {
        ConfirmActionDialog::show_notice(this, wxString::FromUTF8("Guardar plantilla"), from_utf8(text.error_message()), true);
        return;
    }
    wxFileDialog dlg(this, wxString::FromUTF8("Guardar plantilla"), wxEmptyString,
                     wxString::FromUTF8(template_file_name(files_[index].kind)),
                     wxString::FromUTF8("Archivos CSV (*.csv)|*.csv"), wxFD_SAVE | wxFD_OVERWRITE_PROMPT);
    if (dlg.ShowModal() != wxID_OK || destroying_) return;
    const std::string target(dlg.GetPath().ToUTF8().data());
    // Escribir en un temporal junto al destino y renombrar: nunca queda una plantilla a medias.
    namespace fs = std::filesystem;
    const fs::path dest = fs::u8path(target);
    fs::path tmp = dest;
    tmp += ".tmp";
    std::error_code ec;
    bool ok = false;
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (out) {
            out << text.value();
            out.flush();
            ok = static_cast<bool>(out);
        }
    }
    if (ok) {
        fs::rename(tmp, dest, ec);
        ok = !ec;
    }
    if (!ok) {
        fs::remove(tmp, ec);
        ConfirmActionDialog::show_notice(this, wxString::FromUTF8("Guardar plantilla"),
                                         wxString::FromUTF8("No se pudo guardar la plantilla en esa carpeta."), true);
        return;
    }
    set_summary(wxString::FromUTF8("Plantilla guardada: ") + dlg.GetFilename(), false);
    on_resize();
}

void BackofficeImportPanel::show_preview(const contracts::ImportPreviewDto& preview) {
    shown_rows_.clear();
    for (const auto& e : preview.file_errors) {
        // «archivo: motivo»
        const wxString full = from_utf8(e);
        const int cut = full.Find(wxT(": "));
        shown_rows_.push_back({cut == wxNOT_FOUND ? wxString() : full.Left(cut), wxString::FromUTF8("—"),
                               wxString::FromUTF8("Error"), cut == wxNOT_FOUND ? full : full.Mid(cut + 2)});
    }
    for (const auto& r : preview.rows) {
        wxString message = from_utf8(r.message);
        if (!r.label.empty()) message = from_utf8(r.label) + wxString::FromUTF8(": ") + message;
        shown_rows_.push_back({from_utf8(r.file_name), wxString::Format(wxT("%zu"), r.row_number),
                               r.ok ? wxString::FromUTF8("Correcta") : wxString::FromUTF8("Error"), message});
    }

    list_->Freeze();
    list_->DeleteAllItems();
    long first_error = -1;
    for (std::size_t i = 0; i < shown_rows_.size(); ++i) {
        const long at = list_->InsertItem(static_cast<long>(i), shown_rows_[i][0]);
        for (int c = 1; c < 4; ++c) list_->SetItem(at, c, shown_rows_[i][c]);
        if (shown_rows_[i][2] == wxString::FromUTF8("Error")) {
            list_->SetItemBackgroundColour(at, Theme::ColorErrorSoft);
            list_->SetItemTextColour(at, Theme::ColorError);
            if (first_error < 0) first_error = at;
        }
    }
    list_->Thaw();

    warnings_text_.clear();
    for (const auto& w : preview.warnings) {
        if (!warnings_text_.empty()) warnings_text_ += wxT('\n');
        warnings_text_ += wxString::FromUTF8("Aviso: ") + from_utf8(w);
    }
    lbl_warnings_->Show(!warnings_text_.empty());
    const bool has_rows = !shown_rows_.empty();
    list_->Show(has_rows);
    lbl_empty_->Show(!has_rows);
    lbl_detail_->Show(has_rows);
    preview_card_->Layout();
    if (has_rows) {
        const long select = first_error >= 0 ? first_error : 0;
        list_->SetItemState(select, wxLIST_STATE_SELECTED | wxLIST_STATE_FOCUSED, wxLIST_STATE_SELECTED | wxLIST_STATE_FOCUSED);
        list_->EnsureVisible(select);
    }
    update_detail();
}

void BackofficeImportPanel::on_validate() {
    auto res = import_service_->validate_batch(current_batch());
    if (!res.is_success()) {
        clear_preview(wxString::FromUTF8("No se pudo validar."));
        set_summary(from_utf8(res.error_message()), true);
        on_resize();
        return;
    }
    const auto& p = res.value();
    show_preview(p);
    validated_ok_ = p.can_import();
    rows_to_create_ = p.ok_rows;
    btn_import_->Enable(validated_ok_);
    if (!p.file_errors.empty()) {
        set_summary(wxString::Format(wxString::FromUTF8("%zu archivo(s) con error: no se puede importar."), p.file_errors.size()), true);
    } else if (p.error_rows > 0) {
        set_summary(wxString::Format(wxString::FromUTF8(p.ok_rows == 1 ? "%zu fila correcta y %zu con error: no se puede importar."
                                                                      : "%zu filas correctas y %zu con error: no se puede importar."),
                                     p.ok_rows, p.error_rows), true);
    } else {
        set_summary(wxString::Format(wxString::FromUTF8(p.ok_rows == 1 ? "%zu fila correcta: lista para importar."
                                                                      : "%zu filas correctas: listo para importar."),
                                     p.ok_rows), false);
    }
    on_resize();
}

void BackofficeImportPanel::on_import() {
    if (!validated_ok_) return;
    // B25: con precios sin impuesto, los precios del archivo se toman como precios antes de impuesto.
    wxString price_notice;
    if (tax_service_) {
        auto mode = tax_service_->get_price_tax_mode();
        if (mode.is_success() && mode.value() == contracts::PriceTaxMode::Added) {
            price_notice = wxString::FromUTF8("\nLos precios del archivo se toman sin impuesto: el impuesto se sumará al cobrar.");
        }
    }
    const bool confirmed = ConfirmActionDialog::ask_yes_no(
        this,
        wxString::FromUTF8("Importar datos"),
        wxString::Format(wxString::FromUTF8(rows_to_create_ == 1
            ? "Se importará %zu fila. Antes se guarda una copia de seguridad.\n¿Continuar?"
            : "Se importarán %zu filas. Antes se guarda una copia de seguridad.\n¿Continuar?"), rows_to_create_) + price_notice,
        false,
        true);
    if (!confirmed || destroying_) return;
    btn_import_->Enable(false);
    auto res = import_service_->import_batch(current_batch());
    if (!res.is_success()) {
        validated_ok_ = false;
        set_summary(from_utf8(res.error_message()), true);
        on_resize();
        ConfirmActionDialog::show_notice(this, wxString::FromUTF8("No se importó"), from_utf8(res.error_message()), true);
        return;
    }
    const auto& r = res.value();
    wxString done = wxString::Format(
        wxString::FromUTF8("Importados: %zu ingredientes, %zu productos y %zu recetas (%zu con existencia inicial)."),
        r.ingredients_created, r.products_created, r.recipes_created, r.initial_stock_count);
    if (r.products_with_tax > 0 || r.products_with_keys > 0) {
        done += wxString::Format(wxString::FromUTF8(" Productos nuevos con impuesto: %zu; con claves: %zu."),
                                 r.products_with_tax, r.products_with_keys);
    }
    if (r.taxes_changed > 0 || r.taxes_unchanged > 0) {
        done += wxString::Format(wxString::FromUTF8(" Impuestos de productos: %zu cambiados, %zu sin cambios."),
                                 r.taxes_changed, r.taxes_unchanged);
    }
    done += wxString::FromUTF8(" Copia previa: ") + from_utf8(r.backup_file_name);
    clear_preview(wxString::FromUTF8("Importación terminada. Para importar más, elige otros archivos."));
    set_summary(done, false);
    on_resize();
    ConfirmActionDialog::show_notice(this, wxString::FromUTF8("Importación terminada"), done, false);
}

void BackofficeImportPanel::update_columns() {
    if (!list_ || !list_->IsShown()) return;
    wxClientDC dc(list_);
    dc.SetFont(list_->GetFont());
    int file_w = dc.GetTextExtent(wxString::FromUTF8("Archivo")).GetWidth();
    int row_w = dc.GetTextExtent(wxString::FromUTF8("Fila")).GetWidth();
    int state_w = dc.GetTextExtent(wxString::FromUTF8("Correcta")).GetWidth();
    for (const auto& r : shown_rows_) {
        file_w = std::max(file_w, dc.GetTextExtent(r[0]).GetWidth());
        row_w = std::max(row_w, dc.GetTextExtent(r[1]).GetWidth());
    }
    const int pad = 16;
    std::vector<ui::ColumnSpec> specs;
    specs.push_back({wxString::FromUTF8("Archivo"), file_w, std::min(file_w, Theme::px(this, 140)), pad, 0});
    specs.push_back({wxString::FromUTF8("Fila"), row_w, row_w, pad, 0});
    specs.push_back({wxString::FromUTF8("Estado"), state_w, state_w, pad, 0});
    specs.push_back({wxString::FromUTF8("Motivo"), Theme::px(this, 200), 0, pad, 0});
    ui::distribute_list_columns(list_, specs, 3);
}

// El motivo completo de la fila elegida (la columna puede abreviarlo con puntos suspensivos).
void BackofficeImportPanel::update_detail() {
    if (!list_ || !lbl_detail_) return;
    const long sel = list_->GetNextItem(-1, wxLIST_NEXT_ALL, wxLIST_STATE_SELECTED);
    if (sel < 0 || sel >= static_cast<long>(shown_rows_.size())) {
        detail_text_.clear();
        lbl_detail_->Hide();
    } else {
        const auto& r = shown_rows_[static_cast<std::size_t>(sel)];
        detail_text_ = r[0] + wxString::FromUTF8(", fila ") + r[1] + wxString::FromUTF8(" — ") + r[3];
        lbl_detail_->Show();
        wrap_label(lbl_detail_, detail_text_, std::max(Theme::px(this, 200), preview_card_->GetClientSize().GetWidth() - Theme::px(this, 32)));
    }
    preview_card_->Layout();
}

} // namespace app::frontend
