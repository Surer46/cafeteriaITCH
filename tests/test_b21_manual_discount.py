#!/usr/bin/env python3
"""
test_b21_manual_discount.py - Prueba GUI del bloque B21: descuento manual autorizado en el cobro.

Ejecutable real, SQLite aislado (CAFETERIA_DATA_DIR), CAFETERIA_UPDATE_CHECK=0, en Release y Debug y en los perfiles
Estándar y Táctil. Verifica:
 1. El Dueño aplica directo (sin segunda cuenta) desde «Descuento» del Catálogo y desde «Más acciones» de Venta,
    por porcentaje y por monto (en Táctil con el teclado numérico), lo ve en la cuenta y lo quita.
 2. El ticket y el diálogo de cobro muestran «Descuento autorizado»; con total $0.00 y tarjeta se dice que no hay cargo.
 3. El cajero necesita autorización: una contraseña equivocada no aplica nada; la correcta sí. Agregar un producto
    quita el descuento con aviso. La venta guarda quién aplicó y quién autorizó; la contraseña no queda en la base.
 4. Medidas: botón «Descuento» en la fila de paginación en los seis estados, diálogos dentro de 960x600 y, con 8 líneas,
    descuento y aviso, Cobrar y Cancelar pedido visibles en Venta y Catálogo.
 5. (B21b) Con una promoción activa y 8 líneas, el Catálogo a 960x600 conserva una línea completa: solo promoción,
    promoción más descuento autorizado y promoción con el aviso; a 1200x720 la cuenta se ve completa.
Lo que depende de verificar una contraseña se espera por su resultado (hasta 10 s), no por un tiempo fijo.
Las capturas quedan en qa_visual/b21/ (o en B21_QA_DIR).
"""

import os
import sqlite3
import subprocess
import sys
import tempfile
import time
import ctypes
from ctypes import wintypes

sys.stdout.reconfigure(encoding="utf-8", errors="replace")

from gui_dpi import (
    touch_factor,
    REPO_ROOT,
    RELEASE_EXE,
    DEBUG_EXE,
    user32,
    WM_CLOSE,
    WS_HSCROLL,
    GWL_STYLE,
    LVM_GETITEMCOUNT,
    ensure_supported_system_dpi,
    ensure_no_app_running,
    format_dpi_info,
    send_msg,
    get_rect,
    set_client_logical_size,
    find_windows_by_pid,
    wait_for_window,
    enum_children,
    set_edit_text,
    click_button,
    post_click_button,
    click_sidebar_section,
    click_subnav,
    get_window_scale,
    min_px,
)
from fullscreen_layout_lib import (
    capture_window_img,
    detect_clipped_static_texts,
    detect_panel_scrollbars,
    find_content_container,
    measure_view,
    wait_window,
    set_text,
    post_click,
    GWL_STYLE as LIB_GWL_STYLE,
    WS_CAPTION,
)
from test_t18_visual_catalog import (
    visible,
    statics_of,
    buttons_list,
    find_button,
    db_one,
    db_rows,
    wait_messagebox_and_read,
    login_window,
    set_profile_touch,
    choose_method,
    cart_total,
    count_text,
    search_field,
    add_from_card,
    get_edit_text,
)

QA_DIR = os.environ.get("B21_QA_DIR") or os.path.join(REPO_ROOT, "qa_visual", "b21")

OWNER_USER, OWNER_PASS = "dueno_b21", "ClaveB21!2026"
CASHIER_USER = "cajero_b21"
WRONG_PASS = "NoEsLaClave!77"
REMOVED_TEXT = "El descuento autorizado se quitó porque cambió el pedido. Vuelve a aplicarlo."
VK_DOWN, VK_RETURN = 0x28, 0x0D
AUTH_LIMIT_S = 10.0   # verificar el hash puede tardar (sobre todo en Debug)


# ----------------------------------------------------------------------------------------------- utilidades

def norm(t):
    return " ".join(t.split())


def all_text(hwnd):
    return norm(" ".join(statics_of(hwnd)))


def wait_closed(pid, title_sub, timeout=8.0):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if not find_windows_by_pid(pid, title_sub):
            time.sleep(0.35)
            return
        time.sleep(0.1)
    raise AssertionError(f"La ventana «{title_sub}» no se cerró")


def wait_result(check, desc, timeout=AUTH_LIMIT_S):
    t0 = time.time()
    while True:
        if check():
            return
        assert time.time() - t0 < timeout, f"Sin resultado en {timeout:.0f} s: {desc}"
        time.sleep(0.1)


def sorted_edits(hwnd):
    return sorted([h for (h, c, _t) in visible(hwnd) if c.lower() == "edit"], key=lambda h: get_rect(h)[1])


def close_empty_cart_box(pid, timeout=8.0):
    """Aviso de carrito vacío (cuadro nativo, su texto no es legible por Win32): título exacto «Descuento» (el globo
    del botón no tiene ese título), y no se abre el diálogo de descuento."""
    t0 = time.time()
    while time.time() - t0 < timeout:
        box = next((w for (w, t) in find_windows_by_pid(pid) if t == "Descuento"), None)
        if box:
            time.sleep(0.2)
            assert not find_windows_by_pid(pid, "Descuento a la cuenta"), "Sin productos no se abre el diálogo"
            post_click_button(next(h for (h, c, _t) in enum_children(box) if c.lower() == "button"))
            time.sleep(0.4)
            assert not any(t == "Descuento" for (_w, t) in find_windows_by_pid(pid)), "El aviso no se cerró"
            return
        time.sleep(0.1)
    raise AssertionError("No apareció el aviso de carrito vacío")


# Prototipos propios (instancias aparte para no alterar los argtypes compartidos de gui_dpi).
_u32 = ctypes.WinDLL("user32", use_last_error=True)
_g32 = ctypes.WinDLL("gdi32", use_last_error=True)
_u32.GetClassNameW.argtypes = [wintypes.HWND, wintypes.LPWSTR, ctypes.c_int]
_u32.GetClassNameW.restype = ctypes.c_int
_u32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
_u32.SendMessageW.restype = ctypes.c_ssize_t
_u32.GetDC.argtypes = [wintypes.HWND]
_u32.GetDC.restype = wintypes.HDC
_u32.ReleaseDC.argtypes = [wintypes.HWND, wintypes.HDC]
_u32.ReleaseDC.restype = ctypes.c_int
_g32.SelectObject.argtypes = [wintypes.HDC, wintypes.HGDIOBJ]
_g32.SelectObject.restype = wintypes.HGDIOBJ
_g32.GetTextMetricsW.argtypes = [wintypes.HDC, ctypes.c_void_p]
_g32.GetTextMetricsW.restype = wintypes.BOOL
_g32.GetObjectW.argtypes = [wintypes.HGDIOBJ, ctypes.c_int, ctypes.c_void_p]
_g32.GetObjectW.restype = ctypes.c_int
_g32.CreateFontIndirectW.argtypes = [ctypes.c_void_p]
_g32.CreateFontIndirectW.restype = wintypes.HFONT
_g32.DeleteObject.argtypes = [wintypes.HGDIOBJ]
_g32.DeleteObject.restype = wintypes.BOOL
_WM_GETFONT = 0x0031


class _LOGFONTW(ctypes.Structure):
    _fields_ = [(n, wintypes.LONG) for n in ("lfHeight", "lfWidth", "lfEscapement", "lfOrientation", "lfWeight")] + [
        (n, wintypes.BYTE) for n in ("lfItalic", "lfUnderline", "lfStrikeOut", "lfCharSet", "lfOutPrecision",
                                     "lfClipPrecision", "lfQuality", "lfPitchAndFamily")] + [
        ("lfFaceName", wintypes.WCHAR * 32)]


class _TEXTMETRICW(ctypes.Structure):
    _fields_ = [(n, wintypes.LONG) for n in (
        "tmHeight", "tmAscent", "tmDescent", "tmInternalLeading", "tmExternalLeading",
        "tmAveCharWidth", "tmMaxCharWidth", "tmWeight", "tmOverhang",
        "tmDigitizedAspectX", "tmDigitizedAspectY")] + [
        ("tmFirstChar", wintypes.WCHAR), ("tmLastChar", wintypes.WCHAR),
        ("tmDefaultChar", wintypes.WCHAR), ("tmBreakChar", wintypes.WCHAR),
        ("tmItalic", wintypes.BYTE), ("tmUnderlined", wintypes.BYTE),
        ("tmStruckOut", wintypes.BYTE), ("tmPitchAndFamily", wintypes.BYTE),
        ("tmCharSet", wintypes.BYTE)]


def _class_of(hwnd):
    buf = ctypes.create_unicode_buffer(128)
    _u32.GetClassNameW(hwnd, buf, 128)
    return buf.value


def _edit_text_height(hwnd):
    """tmHeight de la fuente que usa el propio Edit (WM_GETFONT).

    El HFONT pertenece al proceso de la aplicación y SelectObject no lo acepta desde este proceso:
    se lee su LOGFONT con GetObjectW, se recrea igual aquí y se mide en un DC del control.
    lfHeight ya viene en píxeles, así que tmHeight no depende del DPI del DC.
    """
    font = _u32.SendMessageW(hwnd, _WM_GETFONT, 0, 0)
    assert font, f"El Edit {hwnd:#x} no devolvió fuente con WM_GETFONT"
    lf = _LOGFONTW()
    assert _g32.GetObjectW(font, ctypes.sizeof(lf), ctypes.byref(lf)) == ctypes.sizeof(lf),         f"GetObjectW no pudo leer la fuente del Edit {hwnd:#x}"
    local_font = _g32.CreateFontIndirectW(ctypes.byref(lf))
    assert local_font, f"CreateFontIndirectW falló para la fuente del Edit {hwnd:#x}"
    try:
        hdc = _u32.GetDC(hwnd)
        assert hdc, f"GetDC falló para el Edit {hwnd:#x}"
        try:
            old = _g32.SelectObject(hdc, local_font)
            assert old, f"SelectObject falló para la fuente del Edit {hwnd:#x}"
            try:
                tm = _TEXTMETRICW()
                assert _g32.GetTextMetricsW(hdc, ctypes.byref(tm)), f"GetTextMetrics falló para el Edit {hwnd:#x}"
                return tm.tmHeight
            finally:
                _g32.SelectObject(hdc, old)
        finally:
            _u32.ReleaseDC(hwnd, hdc)
    finally:
        _g32.DeleteObject(local_font)


def assert_inside(hwnd_main, hwnd, name):
    m, r = get_rect(hwnd_main), get_rect(hwnd)
    assert r[0] >= m[0] and r[1] >= m[1] and r[2] <= m[2] and r[3] <= m[3], f"{name} sale de la ventana: {r} vs {m}"
    min_side = min_px(20, get_window_scale(hwnd_main) or 1.0)
    alto, ancho = r[3] - r[1], r[2] - r[0]
    # Un Edit de una línea con su alto natural mide lo mismo que la altura de su letra (tmHeight de su
    # propia fuente); se exige que no sea más bajo que eso. Botones y demás controles siguen con el
    # mínimo fijo por escala.
    if _class_of(hwnd).lower() == "edit":
        min_alto = _edit_text_height(hwnd)
        print(f"  [MEDIDA] {name}: Edit alto {alto} px, mínimo {min_alto} px (tmHeight)", flush=True)
    else:
        min_alto = min_side
    assert alto >= min_alto, f"{name} aplastado: alto {alto} px < mínimo {min_alto} px ({r})"
    assert ancho >= min_side, f"{name} aplastado: ancho {ancho} px < mínimo {min_side} px ({r})"


def _app_is_touch(hwnd):
    """Perfil de la app dueña del diálogo: Táctil si su ventana principal muestra el botón «Estándar»."""
    root, seen = hwnd, set()
    while root and root not in seen:
        seen.add(root)
        owner = user32.GetWindow(root, 4)   # GW_OWNER
        if not owner:
            break
        root = owner
    return any(c.lower() == "button" and t == "Estándar" and user32.IsWindowVisible(h)
               for (h, c, t) in enum_children(root))


def assert_dialog_ok(hwnd, name, shot):
    """El diálogo cabe en 960x600 lógicos, sin texto cortado, sin barras y con sus controles dentro.

    En Táctil con Windows al 100 % el lógico de la app mide 1,25 px por unidad (Theme::px, B29a); el
    diálogo se mide en esas unidades, igual que la ventana mínima (960x600 x 1,25 = 1200x750 px). Al 125 %
    o más, y en Estándar, el factor es 1,0 y la medida no cambia.
    """
    scale = get_window_scale(hwnd) or 1.0
    unit = scale * (touch_factor(scale) if _app_is_touch(hwnd) else 1.0)
    l, t, r, b = get_rect(hwnd)
    wl, hl = (r - l) / unit, (b - t) / unit
    assert wl <= 960 and hl <= 600, f"{name} mide {wl:.0f}x{hl:.0f} lógicos (> 960x600)"
    clipped = detect_clipped_static_texts(hwnd)
    assert clipped in (None, "", "-", []), f"Texto cortado en {name}: {clipped}"
    for (h, c, txt) in enum_children(hwnd):
        if user32.IsWindowVisible(h):
            assert (user32.GetWindowLongW(h, GWL_STYLE) & WS_HSCROLL) == 0, f"Barra horizontal en {name} ({c})"
            if c.lower() in ("button", "edit"):
                assert_inside(hwnd, h, f"{name}: control «{txt}»")
    os.makedirs(QA_DIR, exist_ok=True)
    capture_window_img(hwnd, os.path.join(QA_DIR, shot))
    print(f"  [MEDIDA] {name}: {wl:.0f}x{hl:.0f} lógicos ({r - l}x{b - t} px)", flush=True)


def assert_view_ok(hwnd, name, shot):
    content, _rc = find_content_container(hwnd)
    clipped = detect_clipped_static_texts(content)
    assert clipped in (None, "", "-", []), f"Texto cortado en {name}: {clipped}"
    for (h, c, _t) in enum_children(hwnd):
        if user32.IsWindowVisible(h):
            assert (user32.GetWindowLongW(h, GWL_STYLE) & WS_HSCROLL) == 0, f"Barra horizontal en {name} ({c})"
    has_h, _has_v = detect_panel_scrollbars(content)
    assert not has_h, f"Barra horizontal de panel en {name}"
    os.makedirs(QA_DIR, exist_ok=True)
    capture_window_img(hwnd, os.path.join(QA_DIR, shot))


def assert_nav_row(hwnd, touch, name):
    """Fila de paginación: Anterior, Descuento, «Página N» y Siguiente completos, en orden y sin encimarse."""
    scale = get_window_scale(hwnd) or 1.0
    prev_b, disc, next_b = (find_button(hwnd, t) for t in ("Anterior", "Descuento", "Siguiente"))
    page = [h for (h, c, t) in visible(hwnd) if c.lower() == "static" and t.startswith("Página ")]
    assert page, f"{name}: no se ve «Página N»"
    items = [("Anterior", prev_b), ("Descuento", disc), ("Página", page[0]), ("Siguiente", next_b)]
    for label, h in items:
        assert_inside(hwnd, h, f"{name}: {label}")
    for (la, a), (lb, b) in zip(items, items[1:]):
        assert get_rect(a)[2] <= get_rect(b)[0], f"{name}: «{la}» se encima con «{lb}»: {get_rect(a)} {get_rect(b)}"
    r = get_rect(disc)
    need = round((48 if touch else 36) * scale) - 1
    assert r[3] - r[1] >= need, f"{name}: «Descuento» de {r[3] - r[1]}px de alto < {need}px"
    gaps = [get_rect(b)[0] - get_rect(a)[2] for (_la, a), (_lb, b) in zip(items, items[1:])]
    print(f"  [MEDIDA] {name}: fila de paginación, «Descuento» {r[2] - r[0]}x{r[3] - r[1]}px, huecos {gaps}px", flush=True)


def open_discount_catalog(pid, hwnd_main):
    post_click_button(find_button(hwnd_main, "Descuento"))
    hwnd, _ = wait_for_window(pid, "Descuento a la cuenta", timeout=8.0)
    time.sleep(0.35)
    return hwnd


def open_discount_venta(pid, hwnd_main):
    btn = next(h for (h, c, t) in visible(hwnd_main) if c.lower() == "button" and "Más acciones" in norm(t))
    user32.SetForegroundWindow(hwnd_main)
    time.sleep(0.2)
    post_click_button(btn)
    menu = 0
    for _ in range(40):
        menu = user32.FindWindowW("#32768", None)
        if menu and user32.IsWindowVisible(menu):
            break
        time.sleep(0.05)
    assert menu, "No se abrió el menú «Más acciones»"
    time.sleep(0.3)
    for vk in (VK_DOWN, VK_DOWN, VK_DOWN, VK_RETURN):   # tercera opción: «Descuento...»
        user32.PostMessageW(menu, 0x0100, vk, 0)
        time.sleep(0.05)
        user32.PostMessageW(menu, 0x0101, vk, 0)
        time.sleep(0.2)
    hwnd, _ = wait_for_window(pid, "Descuento a la cuenta", timeout=8.0)
    time.sleep(0.35)
    return hwnd


def fill_discount(hwnd, touch, percent, value, reason):
    click_button(find_button(hwnd, "Porcentaje (%)" if percent else "Monto ($)"))
    time.sleep(0.2)
    value_edit, reason_edit = sorted_edits(hwnd)[:2]
    if touch:
        click_button(find_button(hwnd, "Limpiar"))
        time.sleep(0.1)
        for key in value:
            click_button(find_button(hwnd, key))
            time.sleep(0.1)
    else:
        set_edit_text(value_edit, value)
    assert get_edit_text(value_edit) == value, f"El campo del valor dice «{get_edit_text(value_edit)}», esperaba «{value}»"
    set_edit_text(reason_edit, reason)
    time.sleep(0.3)


def apply_discount(pid, hwnd):
    post_click_button(find_button(hwnd, "Aplicar"))
    time.sleep(0.5)


def authorize(pid, username, password):
    hwnd, _ = wait_for_window(pid, "Autorizar descuento", timeout=8.0)
    time.sleep(0.3)
    user_edit, pass_edit = sorted_edits(hwnd)[:2]
    set_edit_text(user_edit, username)
    set_edit_text(pass_edit, password)
    time.sleep(0.15)
    post_click_button(find_button(hwnd, "Autorizar"))
    return hwnd, pass_edit


def authorize_rejected(pid, username, password, message):
    hwnd, pass_edit = authorize(pid, username, password)
    wait_result(lambda: message in all_text(hwnd), f"el mensaje «{message}»")
    return hwnd, pass_edit


def authorize_accepted(pid, db_path, username, password):
    """Autoriza y espera el resultado: los dos diálogos cerrados y el descuento guardado en el carrito."""
    authorize(pid, username, password)
    wait_closed(pid, "Autorizar descuento", AUTH_LIMIT_S)
    wait_closed(pid, "Descuento a la cuenta", AUTH_LIMIT_S)
    wait_result(lambda: db_one(db_path, "SELECT COUNT(*) FROM carts WHERE manual_kind <> ''") == 1,
                "el descuento en el carrito")


def manual_line(hwnd):
    """Importe del renglón «Autorizado:» de la cuenta, o None si no se ve."""
    vis = visible(hwnd)
    cap = [h for (h, c, t) in vis if c.lower() == "static" and t == "Autorizado:"]
    if not cap:
        return None
    cr = get_rect(cap[0])
    cy = (cr[1] + cr[3]) // 2
    for (h, c, t) in vis:
        if c.lower() == "static" and t.startswith("-$"):
            r = get_rect(h)
            if r[0] >= cr[2] and abs((r[1] + r[3]) // 2 - cy) < 20:
                return t
    raise AssertionError("«Autorizado:» sin importe")


def cancel_order(pid, hwnd_main):
    post_click_button(find_button(hwnd_main, "Cancelar pedido"))
    wait_messagebox_and_read(pid, "Confirmar Cancelación", "Sí")
    time.sleep(0.6)


def checkout(pid, hwnd_main, method):
    post_click_button(find_button(hwnd_main, "Cobrar"))
    hwnd_chk, _ = wait_for_window(pid, "Cobro de Venta", timeout=8.0)
    time.sleep(0.35)
    choose_method(pid, hwnd_chk, method)
    time.sleep(0.3)
    return hwnd_chk


def confirm_checkout(pid, hwnd_chk):
    btn = next(h for (h, c, t) in visible(hwnd_chk) if c.lower() == "button" and t.startswith("Confirmar Venta"))
    post_click_button(btn)
    hwnd_tkt, _ = wait_for_window(pid, "Venta Registrada", timeout=8.0)
    time.sleep(0.25)
    text = "\n".join(get_edit_text(h) for (h, c, _t) in enum_children(hwnd_tkt) if c.lower() == "edit")
    click_button(next(h for (h, c, t) in enum_children(hwnd_tkt) if c.lower() == "button" and "Ahora no" in t))
    time.sleep(0.5)
    return text


def last_sale(db_path, columns):
    return db_rows(db_path, f"SELECT {columns} FROM sales ORDER BY created_at DESC, rowid DESC LIMIT 1")[0]


def go_catalog(hwnd_main):
    click_sidebar_section(hwnd_main, "Punto de Venta")
    time.sleep(0.3)
    click_subnav(hwnd_main, "Catálogo visual")
    time.sleep(0.8)


def go_venta(hwnd_main):
    click_subnav(hwnd_main, "Venta")
    time.sleep(0.6)


def add_products(hwnd_main, *names):
    for name in names:
        add_from_card(hwnd_main, name)
    set_edit_text(search_field(hwnd_main), "")
    time.sleep(0.7)


# ----------------------------------------------------------------------------------------------- sembrado

def seed(db_path, now_str):
    con = sqlite3.connect(db_path)
    try:
        cur = con.cursor()
        prods = [("p-plat", "B21-PL", "Platillo B21", "Platillos", 8000), ("p-beb", "B21-BE", "Bebida B21", "Bebidas", 3000),
                 ("p-pan", "B21-PA", "Pan B21", "Postres", 1850)]
        for i in range(1, 25):
            prods.append((f"p-rel-{i:02d}", f"B21-R{i:02d}", f"Relleno B21 {i:02d}", "Relleno", 1000))
        for pid, sku, name, cat, price in prods:
            cur.execute("INSERT INTO products (id, sku, barcode, name, category, price_cents, is_prepared, is_active, is_combo, created_at) "
                        "VALUES (?, ?, NULL, ?, ?, ?, 0, 1, 0, ?)", (pid, sku, name, cat, price, now_str))
        cur.execute("INSERT INTO users (id, username, display_name, email, password_hash, role_id, is_active, created_at) "
                    "SELECT 'user-cajero-b21', ?, 'Cajero B21', 'cajero@b21.local', password_hash, 'role-cashier', 1, created_at "
                    "FROM users WHERE username = ? LIMIT 1", (CASHIER_USER, OWNER_USER))
        cur.execute("INSERT INTO payment_settings (id, card_surcharge_bp, card_surcharge_fixed_cents, updated_at, updated_by) "
                    "SELECT 1, 406, 400, ?, id FROM users WHERE username = ? "
                    "ON CONFLICT(id) DO UPDATE SET card_surcharge_bp = 406, card_surcharge_fixed_cents = 400", (now_str, OWNER_USER))
        con.commit()
    finally:
        con.close()


# ----------------------------------------------------------------------------------------------- escenarios

def scenario_owner(pid, hwnd_main, db_path, label, touch):
    prof = "Táctil" if touch else "Estándar"
    tag = f"{label.lower()}_{'tactil' if touch else 'estandar'}"
    print(f"\n--- Dueño, perfil {prof} ---", flush=True)
    set_profile_touch(hwnd_main, touch)
    set_client_logical_size(hwnd_main, 1200, 720, x_log=16, y_log=16)
    time.sleep(0.4)
    go_catalog(hwnd_main)
    assert_nav_row(hwnd_main, touch, f"{prof} 1200x720")

    # Sin productos, «Descuento» solo avisa
    post_click_button(find_button(hwnd_main, "Descuento"))
    close_empty_cart_box(pid)

    add_products(hwnd_main, "Platillo B21", "Bebida B21")
    assert cart_total(hwnd_main) == "$110.00"
    # Porcentaje desde el Catálogo: el Dueño aplica sin segunda cuenta
    dlg = open_discount_catalog(pid, hwnd_main)
    fill_discount(dlg, touch, True, "10", "Cliente frecuente")
    assert "Descuento: $11.00" in all_text(dlg) and "Total: $99.00" in all_text(dlg), f"Vista previa: {all_text(dlg)}"
    assert_dialog_ok(dlg, f"Diálogo de descuento {prof}", f"{tag}_dialogo.png")
    apply_discount(pid, dlg)
    assert not find_windows_by_pid(pid, "Autorizar descuento"), "El Dueño no debe pedir autorización"
    wait_closed(pid, "Descuento a la cuenta")
    assert cart_total(hwnd_main) == "$99.00" and manual_line(hwnd_main) == "-$11.00", f"Cuenta: {cart_total(hwnd_main)}"
    assert_view_ok(hwnd_main, f"Catálogo {prof} con descuento", f"{tag}_catalogo_descuento.png")
    go_venta(hwnd_main)
    assert cart_total(hwnd_main) == "$99.00" and manual_line(hwnd_main) == "-$11.00", "Venta ve el mismo descuento"

    # Quitar desde Venta (Más acciones)
    dlg = open_discount_venta(pid, hwnd_main)
    post_click_button(find_button(dlg, "Quitar descuento"))
    wait_closed(pid, "Descuento a la cuenta")
    assert cart_total(hwnd_main) == "$110.00" and manual_line(hwnd_main) is None, "El descuento se quita sin autorización"
    assert db_one(db_path, "SELECT COUNT(*) FROM carts WHERE manual_kind <> ''") == 0

    # Monto desde Venta; motivo obligatorio y monto mayor que el total
    dlg = open_discount_venta(pid, hwnd_main)
    fill_discount(dlg, touch, False, "10", "")
    apply_discount(pid, dlg)
    assert "motivo" in all_text(dlg).lower(), f"Falta el aviso de motivo: {all_text(dlg)}"
    assert db_one(db_path, "SELECT COUNT(*) FROM carts WHERE manual_kind <> ''") == 0
    fill_discount(dlg, touch, False, "500", "Prueba B21")
    assert "mayor" in all_text(dlg).lower(), f"Falta el aviso de monto mayor: {all_text(dlg)}"
    assert_dialog_ok(dlg, f"Diálogo de descuento con error {prof}", f"{tag}_dialogo_error.png")
    fill_discount(dlg, touch, False, "10", "Prueba B21")
    apply_discount(pid, dlg)
    wait_closed(pid, "Descuento a la cuenta")
    assert cart_total(hwnd_main) == "$100.00" and manual_line(hwnd_main) == "-$10.00"
    assert_view_ok(hwnd_main, f"Venta {prof} con descuento", f"{tag}_venta_descuento.png")

    # Cobro: desglose y ticket
    before = db_one(db_path, "SELECT COUNT(*) FROM sales")
    chk = checkout(pid, hwnd_main, "Transferencia")
    assert "Descuento autorizado" in all_text(chk) and "-$10.00" in all_text(chk), f"Desglose del cobro: {all_text(chk)}"
    assert_dialog_ok(chk, f"Cobro con descuento {prof}", f"{tag}_cobro.png")
    ticket = confirm_checkout(pid, chk)
    assert "Descuento autorizado:" in ticket and "$10.00" in ticket and "Motivo: Prueba B21" in ticket, f"Ticket:\n{ticket}"
    assert ticket.index("Descuento autorizado:") < ticket.index("TOTAL:"), "El descuento va antes del total"
    assert db_one(db_path, "SELECT COUNT(*) FROM sales") == before + 1
    row = last_sale(db_path, "total_cents, discount_cents, manual_discount_cents, manual_discount_reason, "
                             "manual_discount_applied_by = manual_discount_authorized_by")
    assert row == (10000, 1000, 1000, "Prueba B21", 1), f"Venta guardada: {row}"
    assert cart_total(hwnd_main) == "$0.00" and manual_line(hwnd_main) is None, "La venta limpia el descuento"

    # 100 % con tarjeta: total $0.00 y sin cargo
    go_catalog(hwnd_main)
    add_products(hwnd_main, "Pan B21")
    dlg = open_discount_catalog(pid, hwnd_main)
    fill_discount(dlg, touch, True, "100", "Cortesía de la casa")
    apply_discount(pid, dlg)
    wait_closed(pid, "Descuento a la cuenta")
    assert cart_total(hwnd_main) == "$0.00" and manual_line(hwnd_main) == "-$18.50"
    chk = checkout(pid, hwnd_main, "Tarjeta")
    assert "Sin cargo por tarjeta: el total es $0.00" in all_text(chk), f"Cobro en cero: {all_text(chk)}"
    assert_dialog_ok(chk, f"Cobro en cero con tarjeta {prof}", f"{tag}_cobro_cero.png")
    post_click_button(find_button(chk, "Cancelar"))
    wait_closed(pid, "Cobro de Venta")
    cancel_order(pid, hwnd_main)
    assert db_one(db_path, "SELECT COUNT(*) FROM carts WHERE manual_kind <> ''") == 0, "Cancelar pedido quita el descuento"
    go_venta(hwnd_main)


def scenario_cashier(pid, hwnd_main, db_path, label, touch):
    prof = "Táctil" if touch else "Estándar"
    tag = f"{label.lower()}_{'tactil' if touch else 'estandar'}_cajero"
    print(f"\n--- Cajero, perfil {prof} ---", flush=True)
    set_profile_touch(hwnd_main, touch)
    set_client_logical_size(hwnd_main, 1200, 720, x_log=16, y_log=16)
    time.sleep(0.4)
    go_catalog(hwnd_main)
    add_products(hwnd_main, "Platillo B21")

    dlg = open_discount_catalog(pid, hwnd_main)
    fill_discount(dlg, touch, False, "5", "Pedido demorado")
    apply_discount(pid, dlg)
    # Contraseña equivocada: no se aplica y el diálogo sigue abierto
    auth, pass_edit = authorize_rejected(pid, OWNER_USER, WRONG_PASS, "Usuario o contraseña incorrectos")
    assert find_windows_by_pid(pid, "Autorizar descuento"), "Con contraseña equivocada el diálogo no se cierra"
    assert "Usuario o contraseña incorrectos" in all_text(auth), f"Mensaje: {all_text(auth)}"
    assert send_msg(pass_edit, 0x000E, 0, 0) == 0, "La contraseña se borra tras cada intento"
    assert db_one(db_path, "SELECT COUNT(*) FROM carts WHERE manual_kind <> ''") == 0, "Nada aplicado"
    assert_dialog_ok(auth, f"Autorización {prof}", f"{tag}_autorizacion.png")
    # La correcta sí
    authorize_accepted(pid, db_path, OWNER_USER, OWNER_PASS)
    assert cart_total(hwnd_main) == "$75.00" and manual_line(hwnd_main) == "-$5.00", f"Con autorización: {cart_total(hwnd_main)}"

    # Agregar un producto quita el descuento autorizado por otra cuenta, con aviso visible
    add_products(hwnd_main, "Bebida B21")
    assert cart_total(hwnd_main) == "$110.00" and manual_line(hwnd_main) is None, f"Debe quitarse: {cart_total(hwnd_main)}"
    assert REMOVED_TEXT in all_text(hwnd_main), f"Falta el aviso: {all_text(hwnd_main)}"
    assert_view_ok(hwnd_main, f"Catálogo {prof} con aviso", f"{tag}_aviso_catalogo.png")
    go_venta(hwnd_main)
    assert REMOVED_TEXT in all_text(hwnd_main), "El aviso también se ve en Venta"
    assert_view_ok(hwnd_main, f"Venta {prof} con aviso", f"{tag}_aviso_venta.png")

    # Volver a autorizar y cobrar
    dlg = open_discount_venta(pid, hwnd_main)
    fill_discount(dlg, touch, True, "10", "Pedido demorado")
    apply_discount(pid, dlg)
    authorize_accepted(pid, db_path, OWNER_USER, OWNER_PASS)
    assert cart_total(hwnd_main) == "$99.00" and REMOVED_TEXT not in all_text(hwnd_main)
    chk = checkout(pid, hwnd_main, "Transferencia")
    ticket = confirm_checkout(pid, chk)
    assert "Descuento autorizado:" in ticket and "$11.00" in ticket and "Motivo: Pedido demorado" in ticket, f"Ticket:\n{ticket}"
    row = db_rows(db_path, "SELECT a.username, z.username, s.manual_discount_cents, s.total_cents FROM sales s "
                           "JOIN users a ON a.id = s.manual_discount_applied_by JOIN users z ON z.id = s.manual_discount_authorized_by "
                           "ORDER BY s.created_at DESC, s.rowid DESC LIMIT 1")[0]
    assert row == (CASHIER_USER, OWNER_USER, 1100, 9900), f"Venta del cajero: {row}"
    for table_sql in ("SELECT COUNT(*) FROM audit_events WHERE details LIKE ?",
                      "SELECT COUNT(*) FROM carts WHERE manual_reason LIKE ?",
                      "SELECT COUNT(*) FROM sales WHERE manual_discount_reason LIKE ?"):
        for secret in (WRONG_PASS, OWNER_PASS):
            assert db_one(db_path, table_sql, (f"%{secret}%",)) == 0, "La contraseña no debe quedar guardada"
    assert db_one(db_path, "SELECT COUNT(*) FROM audit_events WHERE event_type = 'SALE_MANUAL_DISCOUNT_AUTH_FAILED'") >= 1

    # 960x600 con 8 líneas: primero con descuento y luego con el aviso
    set_client_logical_size(hwnd_main, 960, 600, x_log=16, y_log=16)
    time.sleep(0.6)
    go_catalog(hwnd_main)
    assert_nav_row(hwnd_main, touch, f"{prof} 960x600")
    add_products(hwnd_main, *[f"Relleno B21 {i:02d}" for i in range(1, 9)])
    for state in ("descuento", "aviso"):
        if state == "descuento":
            dlg = open_discount_catalog(pid, hwnd_main)
            fill_discount(dlg, touch, False, "5", "Pedido demorado")
            assert_dialog_ok(dlg, f"Diálogo {prof} en 960x600", f"{tag}_dialogo_960.png")
            apply_discount(pid, dlg)
            authorize_accepted(pid, db_path, OWNER_USER, OWNER_PASS)
            assert manual_line(hwnd_main) == "-$5.00" and cart_total(hwnd_main) == "$75.00"
        else:
            add_products(hwnd_main, "Relleno B21 09")
            assert manual_line(hwnd_main) is None and REMOVED_TEXT in all_text(hwnd_main)
        for view in ("Catálogo visual", "Venta"):
            if view == "Venta":
                go_venta(hwnd_main)
            name = f"{view} {prof} 960x600 con 8 líneas y {state}"
            for b in ("Cobrar", "Cancelar pedido"):
                assert_inside(hwnd_main, find_button(hwnd_main, b), f"{name}: «{b}»")
            assert_view_ok(hwnd_main, name, f"{tag}_960_{'catalogo' if view != 'Venta' else 'venta'}_{state}.png")
            if view == "Venta":
                lv = next(h for (h, c, _t) in visible(hwnd_main) if c.lower() == "syslistview32")
                print(f"  [MEDIDA] {name}: lista de {get_rect(lv)[3] - get_rect(lv)[1]}px de alto, "
                      f"{send_msg(lv, LVM_GETITEMCOUNT, 0, 0)} líneas", flush=True)
            else:
                first_minus = min(buttons_list(hwnd_main, "−"), key=lambda h: get_rect(h)[1])
                area = get_rect(user32.GetParent(user32.GetParent(first_minus)))
                mr = get_rect(first_minus)
                print(f"  [MEDIDA] {name}: área de líneas {area[3] - area[1]}px, botón «−» {mr[3] - mr[1]}px", flush=True)
                assert mr[1] >= area[1] and mr[3] <= area[3], f"{name}: la primera línea del carrito no se ve completa"
        go_catalog(hwnd_main)
    cancel_order(pid, hwnd_main)
    set_client_logical_size(hwnd_main, 1200, 720, x_log=16, y_log=16)
    time.sleep(0.4)
    go_venta(hwnd_main)


def seed_promotion(db_path, now_str):
    """Promoción real: 10 % en la categoría «Relleno» (solo la usan las mediciones de B21b)."""
    con = sqlite3.connect(db_path, timeout=5)
    try:
        con.execute("INSERT INTO promotions (id, name, kind, percent_bp, scope_kind, priority, is_active, created_at, updated_at) "
                    "VALUES ('promo-b21b', 'Relleno 10 B21', 'PERCENT', 1000, 'CATEGORY', 1, 1, ?, ?)", (now_str, now_str))
        con.execute("INSERT INTO promotion_targets (promotion_id, category) VALUES ('promo-b21b', 'Relleno')")
        con.commit()
    finally:
        con.close()


def measure_catalog_lines(hwnd_main, name, shot, failures):
    """Alto de la lista de líneas del Catálogo y si la primera línea (su botón «−») se ve completa."""
    for b in ("Cobrar", "Cancelar pedido"):
        assert_inside(hwnd_main, find_button(hwnd_main, b), f"{name}: «{b}»")
        card = user32.GetParent(find_button(hwnd_main, b))
        assert_inside(card, find_button(hwnd_main, b), f"{name}: «{b}» dentro de la cuenta")
    assert_view_ok(hwnd_main, name, shot)
    first_minus = min(buttons_list(hwnd_main, "−"), key=lambda h: get_rect(h)[1])
    row = user32.GetParent(first_minus)
    area, rr, mr = get_rect(user32.GetParent(row)), get_rect(row), get_rect(first_minus)
    full = mr[1] >= area[1] and mr[3] <= area[3]
    panel = get_rect(user32.GetParent(card))
    print(f"  [MEDIDA B21b] {name}: panel {round((panel[3] - panel[1]) / (get_window_scale(hwnd_main) or 1.0))} lógicos, "
          f"área de líneas {area[3] - area[1]}px, línea {rr[3] - rr[1]}px, botón «−» "
          f"{mr[3] - mr[1]}px, le sobran {area[3] - mr[3]}px, completa={'SI' if full else 'NO'}", flush=True)
    if not full:
        failures.append(f"{name}: área {area[3] - area[1]}px, el «−» termina {mr[3] - area[3]}px por debajo")


def scenario_promotion(pid, hwnd_main, db_path, label, touch, failures):
    prof = "Táctil" if touch else "Estándar"
    tag = f"{label.lower()}_{'tactil' if touch else 'estandar'}_promo"
    print(f"\n--- Promoción activa, perfil {prof} ---", flush=True)
    set_profile_touch(hwnd_main, touch)
    set_client_logical_size(hwnd_main, 960, 600, x_log=16, y_log=16)
    time.sleep(0.6)
    go_catalog(hwnd_main)
    add_products(hwnd_main, *[f"Relleno B21 {i:02d}" for i in range(1, 9)])
    assert cart_total(hwnd_main) == "$72.00", f"Con la promoción: {cart_total(hwnd_main)}"
    assert "Descuento:" in statics_of(hwnd_main) and "-$8.00" in statics_of(hwnd_main), f"Promoción: {all_text(hwnd_main)}"
    measure_catalog_lines(hwnd_main, f"{prof} 960x600 solo promoción", f"{tag}_960.png", failures)

    # Altura normal: la cuenta se ve completa
    set_client_logical_size(hwnd_main, 1200, 720, x_log=16, y_log=16)
    time.sleep(0.6)
    shown = statics_of(hwnd_main)
    for text in ("8 artículos en carrito", "Subtotal:", "$80.00", "Descuento:", "-$8.00"):
        assert text in shown, f"{prof} 1200x720 con promoción: falta «{text}»: {all_text(hwnd_main)}"
    set_client_logical_size(hwnd_main, 960, 600, x_log=16, y_log=16)
    time.sleep(0.6)

    dlg = open_discount_catalog(pid, hwnd_main)
    fill_discount(dlg, touch, False, "5", "Pedido demorado")
    apply_discount(pid, dlg)
    authorize_accepted(pid, db_path, OWNER_USER, OWNER_PASS)
    assert cart_total(hwnd_main) == "$67.00", f"Promoción y descuento: {cart_total(hwnd_main)}"
    shown = statics_of(hwnd_main)
    if touch:   # con poca altura (solo Táctil a 960x600) los dos descuentos van en un renglón
        assert "Desc. y autorizado:" in shown and any("-$8.00" in t and "-$5.00" in t for t in shown), f"Renglón fusionado: {all_text(hwnd_main)}"
    else:
        for text in ("Descuento:", "-$8.00", "Autorizado:", "-$5.00"):
            assert text in shown, f"Dos renglones de descuento: falta «{text}»: {all_text(hwnd_main)}"
    measure_catalog_lines(hwnd_main, f"{prof} 960x600 promoción y descuento", f"{tag}_960_descuento.png", failures)

    add_products(hwnd_main, "Relleno B21 09")
    assert cart_total(hwnd_main) == "$81.00" and REMOVED_TEXT in all_text(hwnd_main), f"Promoción y aviso: {cart_total(hwnd_main)}"
    measure_catalog_lines(hwnd_main, f"{prof} 960x600 promoción y aviso", f"{tag}_960_aviso.png", failures)
    set_client_logical_size(hwnd_main, 1200, 720, x_log=16, y_log=16)
    time.sleep(0.6)
    shown = statics_of(hwnd_main)
    for text in ("9 artículos en carrito", "Subtotal:", "$90.00", "Descuento:", "-$9.00"):
        assert text in shown, f"{prof} 1200x720 con promoción y aviso: falta «{text}»: {all_text(hwnd_main)}"
    assert REMOVED_TEXT in all_text(hwnd_main), "A 1200x720 el aviso sigue visible"

    cancel_order(pid, hwnd_main)
    set_client_logical_size(hwnd_main, 1200, 720, x_log=16, y_log=16)
    time.sleep(0.4)
    go_venta(hwnd_main)


def fullscreen_pass(exe_path, work_dir, data_dir, profile_cfg, profile_label, tag):
    with open(os.path.join(data_dir, "station_fullscreen.cfg"), "w", encoding="utf-8") as f:
        f.write("fullscreen\n")
    with open(os.path.join(data_dir, "station_profile.cfg"), "w", encoding="utf-8") as f:
        f.write(f"{profile_cfg}\n")
    env = os.environ.copy()
    env["PATH"] = work_dir + ";" + env.get("PATH", "")
    env["CAFETERIA_DATA_DIR"] = data_dir
    env["CAFETERIA_UPDATE_CHECK"] = "0"
    proc = subprocess.Popen([exe_path], cwd=work_dir, env=env)
    try:
        hwnd_login, _ = wait_window(proc.pid, "Iniciar Sesión", timeout=12.0)
        ctrls = enum_children(hwnd_login)
        edits = [h for (h, c, _t) in ctrls if c.lower() == "edit"]
        btns = [h for (h, c, _t) in ctrls if c.lower() == "button"]
        set_text(edits[0], OWNER_USER)
        set_text(edits[1], OWNER_PASS)
        time.sleep(0.2)
        post_click(btns[0])
        hwnd_main, _ = wait_window(proc.pid, "Cafetería ITCH II", exclude=["Primer Inicio", "Iniciar Sesión"], timeout=12.0)
        time.sleep(0.6)
        assert (user32.GetWindowLongW(hwnd_main, LIB_GWL_STYLE) & WS_CAPTION) == 0, "No arrancó en pantalla completa"
        scale = get_window_scale(hwnd_main)
        go_catalog(hwnd_main)
        add_products(hwnd_main, "Platillo B21", "Bebida B21", "Pan B21")
        dlg = open_discount_catalog(proc.pid, hwnd_main)
        fill_discount(dlg, profile_cfg == "touch", True, "10", "Cliente frecuente")
        apply_discount(proc.pid, dlg)
        wait_closed(proc.pid, "Descuento a la cuenta")
        assert manual_line(hwnd_main) == "-$12.85", f"{manual_line(hwnd_main)}"
        assert_nav_row(hwnd_main, profile_cfg == "touch", f"{profile_label} pantalla completa")
        os.makedirs(QA_DIR, exist_ok=True)
        img, w_rc = capture_window_img(hwnd_main, os.path.join(QA_DIR, f"{tag}_pantalla_completa.png"))
        m = measure_view(hwnd_main, img, w_rc, profile_label, "catalogo_descuento", scale)
        print(f"  [FULLSCREEN {profile_label}] cumple={m['cumple']} vscroll={m['vscroll']} hscroll={m['hscroll']} "
              f"gapH={m['max_h_gap']}px gapV={m['max_v_gap']}px txt={m['texto_cortado']}", flush=True)
        assert m["vscroll"] == "NO" and m["hscroll"] == "NO" and m["texto_cortado"] in ("-", "", None) and m["cumple"] == "SI", f"{m}"
        cancel_order(proc.pid, hwnd_main)
        user32.PostMessageW(hwnd_main, WM_CLOSE, 0, 0)
        proc.wait(timeout=8.0)
    finally:
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=3.0)
            except Exception:
                proc.kill()
                proc.wait(timeout=2.0)


def run_suite(label, exe_path):
    print(f"\n=== Ejecutando prueba B21 en {label}: {exe_path} ===", flush=True)
    assert os.path.exists(exe_path), f"No existe ejecutable: {exe_path}"
    work_dir = os.path.dirname(exe_path)
    with tempfile.TemporaryDirectory(prefix=f"cafeteria_b21_{label.lower()}_", ignore_cleanup_errors=True) as data_dir:
        db_path = os.path.join(data_dir, "cafeteria.db")
        env = os.environ.copy()
        env["PATH"] = work_dir + ";" + env.get("PATH", "")
        env["CAFETERIA_DATA_DIR"] = data_dir
        env["CAFETERIA_UPDATE_CHECK"] = "0"
        procs = []
        now_str = time.strftime("%Y-%m-%d %H:%M:%S")
        try:
            p1 = subprocess.Popen([exe_path], cwd=work_dir, env=env)
            procs.append(p1)
            hwnd_init, _ = wait_for_window(p1.pid, "Primer Inicio", timeout=12.0)
            for h, text in zip(sorted_edits(hwnd_init), ["Dueno B21", OWNER_USER, "dueno@b21.local", OWNER_PASS, OWNER_PASS]):
                set_edit_text(h, text)
            click_button(next(h for (h, c, _t) in visible(hwnd_init) if c.lower() == "button"))
            hwnd_m1, _ = wait_for_window(p1.pid, "Cafetería ITCH II", exclude=("Primer Inicio",), timeout=15.0)
            user32.PostMessageW(hwnd_m1, WM_CLOSE, 0, 0)
            p1.wait(timeout=8)

            seed(db_path, now_str)

            p2, hwnd_main = login_window(exe_path, work_dir, env, OWNER_USER, OWNER_PASS)
            procs.append(p2)
            set_profile_touch(hwnd_main, False)
            click_sidebar_section(hwnd_main, "Caja y Reportes")
            click_subnav(hwnd_main, "Caja y turnos")
            time.sleep(0.4)
            set_edit_text(sorted_edits(hwnd_main)[0], "500.00")
            post_click_button(next(h for (h, c, t) in visible(hwnd_main) if c.lower() == "button" and "Abrir Turno de Caja" in t))
            wait_messagebox_and_read(p2.pid, "Turno Abierto", "Aceptar")
            for touch in (False, True):
                scenario_owner(p2.pid, hwnd_main, db_path, label, touch)
            user32.PostMessageW(hwnd_main, WM_CLOSE, 0, 0)
            p2.wait(timeout=8)

            p3, hwnd_cashier = login_window(exe_path, work_dir, env, CASHIER_USER, OWNER_PASS)
            procs.append(p3)
            for touch in (False, True):
                scenario_cashier(p3.pid, hwnd_cashier, db_path, label, touch)
            seed_promotion(db_path, now_str)
            short = []   # se miden los seis casos y al final se exige que todos cumplan
            for touch in (False, True):
                scenario_promotion(p3.pid, hwnd_cashier, db_path, label, touch, short)
            assert not short, "Sin una línea completa en el Catálogo:\n" + "\n".join(short)
            user32.PostMessageW(hwnd_cashier, WM_CLOSE, 0, 0)
            p3.wait(timeout=8)

            for cfg, plabel in (("standard", "Estandar"), ("touch", "Tactil")):
                fullscreen_pass(exe_path, work_dir, data_dir, cfg, plabel, f"{label.lower()}_{cfg}")
        finally:
            for p in procs:
                if p.poll() is None:
                    p.terminate()
                    try:
                        p.wait(timeout=3.0)
                    except Exception:
                        p.kill()


def main():
    dpi, _scale = ensure_supported_system_dpi()
    print(f"Sistema verificado con {format_dpi_info(dpi)}", flush=True)
    ensure_no_app_running()
    run_suite("Release", RELEASE_EXE)
    if "--release-only" in sys.argv:
        print("\n[EXITO] Prueba B21 superada en Release (sin Debug por --release-only).", flush=True)
        return
    ensure_no_app_running()
    run_suite("Debug", DEBUG_EXE)
    print("\n[EXITO TOTAL] Prueba B21 superada en Release y Debug.", flush=True)


if __name__ == "__main__":
    main()
