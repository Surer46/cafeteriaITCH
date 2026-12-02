#ifndef APP_FRONTEND_BACKOFFICE_IMPORT_PANEL_HPP
#define APP_FRONTEND_BACKOFFICE_IMPORT_PANEL_HPP

#include <wx/wx.h>
#include <wx/listctrl.h>
#include <wx/scrolwin.h>
#include <array>
#include <memory>
#include <string>
#include <vector>
#include "app/contracts/account_service.hpp"
#include "app/contracts/import_service.hpp"
#include "app/contracts/tax_service.hpp"

namespace app::frontend {

class CardPanel;

// B20: BackOffice > Importar datos. Elige hasta cuatro archivos CSV (productos, ingredientes, recetas e impuestos de
// productos), los valida (vista previa fila por fila, sin escribir nada) y los importa todo o nada. La interfaz no lee ni calcula nada de los
// archivos: todo lo hace el servicio de importación.
class BackofficeImportPanel final : public wxPanel {
public:
    BackofficeImportPanel(wxWindow* parent, std::shared_ptr<contracts::IImportService> import_service,
                          std::shared_ptr<contracts::IAccountService> account_service,
                          std::shared_ptr<contracts::ITaxService> tax_service = nullptr);
    ~BackofficeImportPanel() override;

private:
    struct FileRow {
        contracts::ImportKind kind;
        wxStaticText* label{nullptr};
        wxTextCtrl* path{nullptr};
        wxWindow* field{nullptr};
        wxButton* browse{nullptr};
        wxButton* save_template{nullptr};
        wxBoxSizer* box{nullptr};
        wxBoxSizer* row_a{nullptr};
        wxBoxSizer* row_b{nullptr};
    };

    void build_ui();
    void build_file_row(FileRow& row, wxWindow* parent, wxSizer* into, int ctrl_h);
    void layout_file_rows(int card_inner_w);
    void wrap_label(wxStaticText* label, const wxString& text, int width);
    void on_resize();
    void on_path_changed();
    void on_browse(std::size_t index);
    void on_save_template(std::size_t index);
    void on_validate();
    void on_import();
    contracts::ImportBatchDto current_batch() const;
    void show_preview(const contracts::ImportPreviewDto& preview);
    void clear_preview(const wxString& empty_message);
    void set_summary(const wxString& text, bool is_error);
    void rewrap_texts(int card_inner_w);
    void update_columns();
    void update_detail();

    std::shared_ptr<contracts::IImportService> import_service_;
    std::shared_ptr<contracts::IAccountService> account_service_;
    std::shared_ptr<contracts::ITaxService> tax_service_;   // B25: solo para avisar del modo de precios
    bool destroying_{false};
    bool allowed_{false};
    bool validated_ok_{false};
    std::size_t rows_to_create_{0};

    wxScrolledWindow* scroll_{nullptr};
    CardPanel* files_card_{nullptr};
    CardPanel* preview_card_{nullptr};
    std::array<FileRow, 4> files_{{{contracts::ImportKind::Products}, {contracts::ImportKind::Ingredients}, {contracts::ImportKind::Recipes},
                                   {contracts::ImportKind::ProductTaxes}}};
    wxStaticText* lbl_help_{nullptr};
    wxString help_text_;
    wxButton* btn_validate_{nullptr};
    wxButton* btn_import_{nullptr};
    wxStaticText* lbl_summary_{nullptr};
    wxString summary_text_;
    wxStaticText* lbl_warnings_{nullptr};
    wxString warnings_text_;
    wxStaticText* lbl_empty_{nullptr};
    wxListCtrl* list_{nullptr};
    wxStaticText* lbl_detail_{nullptr};
    wxString detail_text_;
    std::vector<std::array<wxString, 4>> shown_rows_;
};

} // namespace app::frontend

#endif // APP_FRONTEND_BACKOFFICE_IMPORT_PANEL_HPP
