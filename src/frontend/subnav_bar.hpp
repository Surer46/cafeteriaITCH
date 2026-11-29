#ifndef APP_FRONTEND_SUBNAV_BAR_HPP
#define APP_FRONTEND_SUBNAV_BAR_HPP

#include <wx/wx.h>
#include <wx/scrolwin.h>
#include <functional>
#include <vector>
#include <string>
#include "src/frontend/sidebar_panel.hpp"

namespace app::frontend {

class SubnavBar : public wxPanel {
public:
    using OnSubsectionChangedCallback = std::function<void(const std::string& sub_name)>;

    SubnavBar(wxWindow* parent, OnSubsectionChangedCallback callback);

    void set_section(SectionId section, bool can_view_dev_server = false, bool can_use_visual_catalog = true,
                     bool can_import_data = false);
    std::string active_subsection() const { return current_subsection_; }

private:
    struct SubnavItem {
        wxButton* button{nullptr};
        std::string name;
        wxString touch_label;
        std::string icon_name;
    };

    void rebuild_buttons();
    void update_button_styles();
    void on_button_clicked(const std::string& name);
    void update_scroll_controls();
    void scroll_by_step(int direction);
    void ensure_active_visible();

    OnSubsectionChangedCallback callback_;
    SectionId current_section_{SectionId::PointOfSale};
    bool can_view_dev_server_{false};
    bool can_use_visual_catalog_{true};
    bool can_import_data_{false};
    std::string current_subsection_;
    wxScrolledWindow* scroll_{nullptr};
    wxPanel* track_{nullptr};
    wxButton* btn_prev_{nullptr};
    wxButton* btn_next_{nullptr};
    wxBoxSizer* buttons_sizer_{nullptr};
    int content_width_px_{0};
    bool updating_scroll_{false};
    std::vector<SubnavItem> items_;
};

} // namespace app::frontend

#endif // APP_FRONTEND_SUBNAV_BAR_HPP
