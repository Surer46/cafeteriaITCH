#ifndef APP_FRONTEND_THEME_HPP
#define APP_FRONTEND_THEME_HPP

#include <wx/wx.h>
#include <wx/bmpbndl.h>
#include <wx/iconbndl.h>
#include <string>
#include <map>
#include <tuple>
#include <vector>

namespace app::frontend {

enum class UiProfile {
    Standard,
    Touch
};

class Theme {
public:
    // Paleta oficial según frontend/design-system.md
    static const wxColour ColorBackground;     // #F1F5F9 - Fondo general
    static const wxColour ColorSurface;        // #FFFFFF - Tarjetas, formularios y cuenta
    static const wxColour ColorSurfaceSubtle;  // #F8FAFC - Cabeceras de tabla y grupos
    static const wxColour ColorBorder;         // #CBD5E1 - Separadores/bordes de superficie
    static const wxColour ColorBorderSubtle;   // #E2E8F0 - Bordes suaves interiores
    static const wxColour ColorText;           // #1F2937 - Contenido principal
    static const wxColour ColorTextSecondary;  // #475569 - Etiquetas secundarias
    static const wxColour ColorTextMuted;      // #94A3B8 - Texto atenuado/placeholders
    static const wxColour ColorBrand;          // #B91C1C - Acción de marca y selección
    static const wxColour ColorBrandDeep;      // #991B1B - Sidebar y hover de marca
    static const wxColour ColorBrandSoft;      // #FEF2F2 - Fondo de selección contextual
    static const wxColour ColorAccent;         // #FACC15 - Acento puntual/indicador
    static const wxColour ColorAccentText;     // #78350F - Texto sobre acento
    static const wxColour ColorSuccess;        // #166534 - Cobrar / estado positivo
    static const wxColour ColorSuccessSoft;    // #DCFCE7 - Fondo suave para badges positivos
    static const wxColour ColorError;          // #B91C1C - Error / destructivo
    static const wxColour ColorErrorSoft;      // #FEE2E2 - Fondo suave para errores
    static const wxColour ColorFocus;          // #1D4ED8 - Contorno de foco visible

    // Gestión del ciclo de vida y rutas de recursos locales
    static void init(const std::string& assets_dir = "");
    static void cleanup();
    static std::string get_assets_dir();

    // Coordinación de perfiles (FE-08 + FE-09)
    static UiProfile get_profile();
    static void set_profile(UiProfile profile);
    static bool is_touch();

    // Persistencia de configuración por puesto (FE-08)
    static void set_data_dir(const std::string& data_dir);
    static std::string get_data_dir();
    static void load_station_profile();
    static void save_station_profile(UiProfile profile);

    // Persistencia de pantalla completa por puesto (T5)
    static bool get_fullscreen();
    static void set_fullscreen(bool fullscreen);
    static void load_station_fullscreen();
    static void save_station_fullscreen(bool fullscreen);

    // B29: conversión de unidades lógicas a píxeles físicos para `win`.
    // En Estándar, y en Táctil con Windows al 125 % o más, equivale exactamente a `win->FromDIP(v)`.
    // En Táctil con una escala menor (por ejemplo 100 %), se multiplica además por
    // max(1,0; 1,25 / escala de la ventana), para que Táctil se vea como al 125 %.
    // `win` nulo devuelve las unidades lógicas sin cambio. `wxDefaultCoord` (-1) se conserva.
    static double touch_factor(const wxWindow* win);
    static int px(const wxWindow* win, int logical);
    static wxSize px(const wxWindow* win, const wxSize& logical);
    static wxPoint px(const wxWindow* win, const wxPoint& logical);

    // Escala de referencia (1,0 = 96 DPI) para fuentes e iconos, que no reciben ventana.
    // La fija la ventana principal al crearse y cuando cambia su DPI; antes se usa la del monitor principal.
    static void set_reference_scale(double scale);
    static double touch_font_factor();

    // Métricas dinámicas por perfil (en píxeles escalados para `win` con Theme::px)
    static int get_spacing_xs(const wxWindow* win);
    static int get_spacing_sm(const wxWindow* win);
    static int get_spacing_md(const wxWindow* win);
    static int get_spacing_lg(const wxWindow* win);
    static int get_spacing_xl(const wxWindow* win);

    static int get_card_radius(const wxWindow* win);
    static int get_button_radius(const wxWindow* win);
    static int get_control_radius(const wxWindow* win);
    static int get_button_height(const wxWindow* win);
    static int get_primary_button_height(const wxWindow* win);
    static int get_touch_target_min(const wxWindow* win);

    // Fuentes locales (Roboto con fallback al sistema)
    static wxFont get_font(int size_pt, wxFontWeight weight = wxFONTWEIGHT_NORMAL, bool italic = false);
    static wxFont get_font_small(wxFontWeight weight = wxFONTWEIGHT_NORMAL);
    static wxFont get_font_body(wxFontWeight weight = wxFONTWEIGHT_NORMAL);
    static wxFont get_font_subtitle(wxFontWeight weight = wxFONTWEIGHT_BOLD);
    static wxFont get_font_title(wxFontWeight weight = wxFONTWEIGHT_BOLD);
    static wxFont get_font_hero(wxFontWeight weight = wxFONTWEIGHT_BOLD);

    // Iconos locales (Material Symbols SVG; size en unidades lógicas a 100%)
    static wxBitmapBundle get_icon(const std::string& icon_name, const wxSize& size = wxSize(20, 20),
                                   const wxColour& tint_color = wxNullColour);

    // Icono de la aplicación (multi-resolución desde recurso APP_ICON o assets/icono/cafeteria.ico)
    static wxIconBundle get_app_icon_bundle();
    static void apply_app_icon(wxTopLevelWindow* window);

    // Estilos de botones estándar (min_height en unidades lógicas a 100%)
    static void style_button_primary(wxButton* btn, int min_height = -1);
    static void style_button_success(wxButton* btn, int min_height = -1);
    static void style_button_secondary(wxButton* btn, int min_height = -1);
    static void style_button_destructive(wxButton* btn, int min_height = -1);
    static void style_button_brand(wxButton* btn, int min_height = -1);

    // Configuración uniforme de icono, posición y márgenes interiores (size en unidades lógicas a 100%)
    static void setup_button_icon(wxButton* btn, const std::string& icon_name, const wxSize& size, const wxColour& tint = wxNullColour);

    // Asegura que un botón con ancho mínimo fijo nunca quede más estrecho que su contenido actual.
    static void ensure_button_min_size(wxButton* btn, int min_width_logical = -1, int min_height_logical = -1);

private:
    static std::string assets_dir_;
    static std::string data_dir_;
    static UiProfile current_profile_;
    static bool current_fullscreen_;
    static bool fonts_registered_;
    static double reference_scale_;
    static std::vector<std::string> registered_font_paths_;

    // Caché de iconos: (name, width, height, hex_color) -> wxBitmapBundle
    using IconKey = std::tuple<std::string, int, int, unsigned long>;
    static std::map<IconKey, wxBitmapBundle> icon_cache_;
};

// =============================================================================
// Componentes visuales reutilizables ligeros
// =============================================================================

// Tarjeta con esquinas redondeadas y borde sutil sin blur ni sombras pesadas
class CardPanel : public wxPanel {
public:
    CardPanel(wxWindow* parent, wxWindowID id = wxID_ANY,
              const wxPoint& pos = wxDefaultPosition,
              const wxSize& size = wxDefaultSize,
              long style = wxTAB_TRAVERSAL);

    void set_corner_radius(int radius);
    void set_card_background(const wxColour& bg);
    void set_card_border(const wxColour& border_col, int border_width = 1);

private:
    void on_paint(wxPaintEvent& evt);

    int corner_radius_{14};
    wxColour bg_colour_{Theme::ColorSurface};
    wxColour border_colour_{Theme::ColorBorder};
    int border_width_{1};
};

// Badge de estado tipo píldora (e.g. "Abierta" / "Cerrada")
class StatusBadge : public wxPanel {
public:
    StatusBadge(wxWindow* parent, const wxString& text, bool is_open = true);

    void set_status(const wxString& text, bool is_open);

protected:
    wxSize DoGetBestSize() const override;

private:
    void on_paint(wxPaintEvent& evt);

    wxString text_;
    bool is_open_{true};
};

} // namespace app::frontend

#endif // APP_FRONTEND_THEME_HPP
