#!/usr/bin/env python3
"""
test_t18_visual_catalog.py - Prueba GUI del bloque T18: Punto de Venta > Catálogo visual.

Ejecutable real, SQLite aislado (CAFETERIA_DATA_DIR), CAFETERIA_UPDATE_CHECK=0, en Release y Debug y en los perfiles
Estándar y Táctil. Verifica:
 1. Caso de specs 271: dos platillos (uno con imagen y otro sin) y una bebida desde tarjetas, un solo carrito, total
    correcto y un solo ticket.
 2. El carrito se conserva al cambiar entre Venta y Catálogo visual, y quitar una pieza desde el catálogo se refleja en
    Venta (las líneas del carrito del catálogo traen «−» y «×»).
 3. Un producto agotado se ve como «Agotado», su botón Agregar está deshabilitado y no se agrega; «Poco» se marca.
 4. Sin el permiso pos.visual_catalog la subsección no aparece.
 5. Paginación con controles reales (Anterior / Siguiente / Página N) y filtro por categoría.
 6. Los seis estados (pantalla completa, 1200x720 y 960x600; Estándar y Táctil): sin barra horizontal ni texto cortado;
    en pantalla completa, sin barra vertical de página y sin franjas (medición de fullscreen_layout_lib, solo lectura).
 7. Con 8 líneas en el carrito (960x600 Táctil) Cobrar y Cancelar pedido siguen visibles.
Las capturas quedan en qa_visual/t18/ (o en T18_QA_DIR).
"""

import ctypes
from ctypes import wintypes
import io
import os
import re
import sqlite3
import subprocess
import sys
import tempfile
import time

sys.stdout.reconfigure(encoding="utf-8", errors="replace")

from gui_dpi import (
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

QA_DIR = os.environ.get("T18_QA_DIR") or os.path.join(REPO_ROOT, "qa_visual", "t18")
WM_GETTEXT = 0x000D
WM_GETTEXTLENGTH = 0x000E
BM_CLICK = 0x00F5

OWNER_USER, OWNER_PASS = "dueno_t18", "ClaveT18!2026"
NOVC_USER = "sinvc_t18"


# ----------------------------------------------------------------------------------------------- utilidades

def get_edit_text(hwnd):
    ln = send_msg(hwnd, WM_GETTEXTLENGTH, 0, 0)
    if ln <= 0:
        return ""
    buf = ctypes.create_unicode_buffer(ln + 2)
    send_msg(hwnd, WM_GETTEXT, ln + 2, ctypes.addressof(buf))
    return buf.value


def visible(hwnd):
    return [(h, c, t) for (h, c, t) in enum_children(hwnd) if user32.IsWindowVisible(h)]


def statics_of(hwnd):
    return [t for (h, c, t) in visible(hwnd) if c.lower() == "static" and t]


def buttons_list(hwnd, text):
    target = " ".join(text.split())
    return [h for (h, c, t) in visible(hwnd) if c.lower() == "button" and " ".join(t.split()) == target]


def find_button(hwnd, text):
    lst = buttons_list(hwnd, text)
    assert lst, f"No hay botón visible «{text}»"
    return lst[0]


def db_one(db_path, sql, args=()):
    con = sqlite3.connect(db_path)
    try:
        row = con.execute(sql, args).fetchone()
        return row[0] if row else None
    finally:
        con.close()


def db_rows(db_path, sql, args=()):
    con = sqlite3.connect(db_path)
    try:
        return con.execute(sql, args).fetchall()
    finally:
        con.close()


def wait_messagebox_and_read(pid, title_sub, btn_pref="Aceptar", timeout=8.0):
    hwnd_dlg, _ = wait_for_window(pid, title_sub, timeout=timeout)
    time.sleep(0.15)
    children = enum_children(hwnd_dlg)
    statics = [t for (_h, c, t) in children if c.lower() == "static" and user32.IsWindowVisible(_h) and t]
    btns = [(h, t) for (h, c, t) in children if c.lower() == "button" and user32.IsWindowVisible(h)]
    target = next((h for (h, t) in btns if btn_pref in t), None)
    if target is None and btn_pref == "Sí":
        target = next((h for (h, t) in btns if "Yes" in t), None)
    if target is None and btns:
        target = btns[0][0]
    post_click_button(target)
    time.sleep(0.35)
    return "\n".join(statics)


def login_window(exe_path, work_dir, env, username, password, w=1200, h=720):
    proc = subprocess.Popen([exe_path], cwd=work_dir, env=env)
    hwnd_login, _ = wait_for_window(proc.pid, "Iniciar Sesión", timeout=12.0)
    edits = sorted([(hh, get_rect(hh)) for (hh, c, _t) in enum_children(hwnd_login) if c.lower() == "edit" and user32.IsWindowVisible(hh)],
                   key=lambda x: x[1][1])
    set_edit_text(edits[0][0], username)
    set_edit_text(edits[1][0], password)
    btn = next(hh for (hh, c, t) in enum_children(hwnd_login) if c.lower() == "button" and "Iniciar Sesión" in t)
    click_button(btn)
    hwnd_main, _ = wait_for_window(proc.pid, "Cafetería ITCH II", exclude=("Primer Inicio", "Iniciar Sesión"), timeout=15.0)
    set_client_logical_size(hwnd_main, w, h, x_log=16, y_log=16)
    time.sleep(0.35)
    return proc, hwnd_main


def set_profile_touch(hwnd_main, want_touch):
    btns = [(h, t) for (h, c, t) in enum_children(hwnd_main) if c.lower() == "button" and user32.IsWindowVisible(h)]
    is_touch = any(t == "Estándar" for (_h, t) in btns)
    if is_touch == want_touch:
        return
    toggle = next(h for (h, t) in btns if "Touch" in t or "Estándar" in t)
    click_button(toggle)
    time.sleep(0.5)


def choose_method(pid, hwnd_chk, method_label):
    idx_map = {"Efectivo": 0, "Tarjeta": 1, "Transferencia": 2}
    cb_h = next(h for (h, c, t) in enum_children(hwnd_chk) if user32.IsWindowVisible(h) and ("combobox" in c.lower() or t == "comboBox"))
    known = {w for (w, _t) in find_windows_by_pid(pid)}
    crc = get_rect(cb_h)
    lp_open = (((crc[3] - crc[1]) // 2) << 16) | (max(4, (crc[2] - crc[0]) - 12) & 0xFFFF)
    user32.PostMessageW(cb_h, 0x0201, 1, lp_open)
    time.sleep(0.05)
    user32.PostMessageW(cb_h, 0x0202, 0, lp_open)
    popup_h = None
    for _ in range(40):
        for (w, _t) in find_windows_by_pid(pid):
            if w not in known:
                popup_h = w
                break
        if popup_h is not None:
            break
        time.sleep(0.05)
    assert popup_h is not None, "El desplegable de método de pago no abrió"
    time.sleep(0.18)
    target = next((h for (h, _c, _t) in enum_children(popup_h) if user32.IsWindowVisible(h)), popup_h)
    trc = wintypes.RECT()
    user32.GetClientRect(target, ctypes.byref(trc))
    tw = max(10, trc.right - trc.left)
    th = max(30, trc.bottom - trc.top)
    lparam = (int((idx_map[method_label] + 0.5) * th / 3.0) << 16) | ((tw // 2) & 0xFFFF)
    user32.PostMessageW(target, 0x0200, 0, lparam)
    time.sleep(0.05)
    user32.PostMessageW(target, 0x0201, 1, lparam)
    time.sleep(0.05)
    user32.PostMessageW(target, 0x0202, 0, lparam)
    for _ in range(30):
        if not user32.IsWindowVisible(popup_h):
            break
        time.sleep(0.05)
    time.sleep(0.25)


def finish_sale(pid, hwnd_chk):
    btn = next(h for (h, c, t) in enum_children(hwnd_chk) if c.lower() == "button" and t.startswith("Confirmar Venta") and user32.IsWindowVisible(h))
    post_click_button(btn)
    hwnd_tkt, _ = wait_for_window(pid, "Venta Registrada", timeout=8.0)
    time.sleep(0.2)
    click_button(next(h for (h, c, t) in enum_children(hwnd_tkt) if c.lower() == "button" and "Ahora no" in t))
    time.sleep(0.4)


def cart_total(hwnd):
    """Importe de «TOTAL:» en la tarjeta de la cuenta (el renglón de TOTAL: es el único con el rótulo)."""
    vis = visible(hwnd)
    cap = [h for (h, c, t) in vis if c.lower() == "static" and t == "TOTAL:"]
    assert cap, "No se ve «TOTAL:»"
    cr = get_rect(cap[0])
    cy = (cr[1] + cr[3]) // 2
    for (h, c, t) in vis:
        if c.lower() == "static" and t.startswith("$"):
            r = get_rect(h)
            if r[0] >= cr[2] and abs((r[1] + r[3]) // 2 - cy) < 30:
                return t
    raise AssertionError("No se encontró el importe de TOTAL:")


def cart_lines_text(hwnd):
    """Textos «N ×   $importe» de las líneas del carrito del catálogo."""
    return [t for t in statics_of(hwnd) if re.match(r"^\d+ ×\s+\$", t)]


def count_text(hwnd):
    for t in statics_of(hwnd):
        m = re.match(r"^(\d+) artículos en carrito$", t)
        if m:
            return int(m.group(1))
    raise AssertionError("No se ve el conteo de artículos")


def search_field(hwnd):
    edits = [h for (h, c, _t) in visible(hwnd) if c.lower() == "edit"]
    assert edits, "No hay campo de búsqueda visible"
    return edits[0]


def search_for(hwnd, text):
    set_edit_text(search_field(hwnd), text)
    time.sleep(0.7)   # debounce de 220 ms + consulta + dibujo


def add_from_card(hwnd, text):
    """Busca el producto y toca «Agregar» de la única tarjeta visible (la que lleva el nombre)."""
    search_for(hwnd, text)
    adds = buttons_list(hwnd, "Agregar")
    assert len(adds) == 1, f"Con la búsqueda «{text}» debía quedar una tarjeta, hay {len(adds)}"
    click_button(adds[0])
    time.sleep(0.3)


def assert_no_hscroll(hwnd, name):
    for (h, c, _t) in enum_children(hwnd):
        if user32.IsWindowVisible(h):
            assert (user32.GetWindowLongW(h, GWL_STYLE) & WS_HSCROLL) == 0, f"Barra horizontal en {name} ({c})"
    content, _rc = find_content_container(hwnd)
    has_h, _has_v = detect_panel_scrollbars(content)
    assert not has_h, f"Barra horizontal de panel en {name}"


def assert_state_ok(hwnd, name, shot, expect_cards=True):
    content, _rc = find_content_container(hwnd)
    clipped = detect_clipped_static_texts(content)
    assert clipped in (None, "", "-", []), f"Texto cortado en {name}: {clipped}"
    assert_no_hscroll(hwnd, name)
    # Los botones táctiles miden al menos 48 lógicos en Táctil
    scale = get_window_scale(hwnd) or 1.0
    adds = buttons_list(hwnd, "Agregar")
    if expect_cards:
        assert adds, f"{name}: no hay tarjetas con botón Agregar"
    os.makedirs(QA_DIR, exist_ok=True)
    capture_window_img(hwnd, os.path.join(QA_DIR, shot))
    cols = len({get_rect(a)[0] for a in adds})
    rows = len({get_rect(a)[1] for a in adds})
    print(f"  [MEDIDA] {name}: {len(adds)} tarjetas ({cols} col x {rows} filas), escala {scale:.2f}", flush=True)
    return adds


def assert_cards(hwnd, touch, name):
    """Cada tarjeta: botón Agregar >= 48 (Táctil) o 36 (Estándar) lógicos; tarjetas con relleno interior de 16."""
    scale = get_window_scale(hwnd) or 1.0
    min_btn = round((48 if touch else 36) * scale) - 1
    adds0 = buttons_list(hwnd, "Agregar")
    if adds0:
        # Aritmética de la tarjeta (en lógicos): alto de la tarjeta, de cada texto, de la imagen y del botón
        par0 = user32.GetParent(adds0[0])
        pr0 = get_rect(par0)
        parts = []
        for (h, c, t) in enum_children(par0):
            if user32.IsWindowVisible(h):
                r = get_rect(h)
                parts.append(f"{c}{'«' + t.replace(chr(10), '/')[:14] + '»' if t else ''}={round((r[3]-r[1])/scale)}")
        print(f"  [TARJETA] {name}: {round((pr0[2]-pr0[0])/scale)}x{round((pr0[3]-pr0[1])/scale)} lógicos; alturas: {', '.join(parts)}", flush=True)
    for a in buttons_list(hwnd, "Agregar"):
        r = get_rect(a)
        assert r[3] - r[1] >= min_btn, f"{name}: botón Agregar de {r[3]-r[1]}px < {min_btn}px"
        # tarjeta = padre directo
        parent = user32.GetParent(a)
        pr = get_rect(parent)
        pad_r = pr[2] - r[2]
        assert pad_r >= round(16 * scale) - 2, f"{name}: botón Agregar a {pad_r}px del borde derecho de la tarjeta (< 16 lógicos)"
        for (h, c, t) in enum_children(parent):
            if user32.IsWindowVisible(h) and c.lower() == "static" and t:
                tr = get_rect(h)
                assert tr[1] - pr[1] >= round(6 * scale), f"{name}: texto «{t}» a {tr[1]-pr[1]}px del borde superior (< 6 lógicos)"
                assert pr[3] - tr[3] >= round(6 * scale), f"{name}: texto «{t}» a {pr[3]-tr[3]}px del borde inferior (< 6 lógicos)"
                assert tr[0] - pr[0] >= round(6 * scale), f"{name}: texto «{t}» a {tr[0]-pr[0]}px del borde izquierdo (< 6 lógicos)"


def card_info(hwnd, product_name_prefix):
    """Devuelve (botón Agregar, textos de la tarjeta) de la tarjeta cuyo nombre empieza con el prefijo."""
    for a in buttons_list(hwnd, "Agregar"):
        parent = user32.GetParent(a)
        texts = [t for (h, c, t) in enum_children(parent) if user32.IsWindowVisible(h) and c.lower() == "static" and t]
        if any(t.replace("\n", " ").startswith(product_name_prefix) for t in texts):
            return a, texts
    raise AssertionError(f"No hay tarjeta visible para «{product_name_prefix}»")


# ----------------------------------------------------------------------------------------------- sembrado

def seed(db_path, now_str):
    import zlib, struct

    def png(w, h, rgb):
        raw = b"".join(b"\x00" + bytes(rgb) * w for _ in range(h))

        def chunk(tag, data):
            c = struct.pack(">I", len(data)) + tag + data
            return c + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
        return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
                + chunk(b"IDAT", zlib.compress(raw)) + chunk(b"IEND", b""))

    con = sqlite3.connect(db_path)
    try:
        cur = con.cursor()
        cur.executemany(
            "INSERT INTO ingredients (id, name, unit_dimension, base_unit, current_stock, low_stock_threshold) VALUES (?, ?, 'MASS', 'mg', ?, ?)",
            [("ing-ok", "Harina T18", 1000000, 0), ("ing-low", "Queso T18", 300, 500), ("ing-out", "Fruta T18", 0, 0)])
        prods = [
            # id, sku, nombre, categoría, precio, preparado, ingrediente
            ("p-plat-a", "T18-PA", "Platillo T18 A", "Platillos", 8000, 1, "ing-ok"),
            ("p-plat-b", "T18-PB", "Platillo T18 B", "Platillos", 9000, 1, "ing-ok"),
            ("p-plat-c", "T18-PC", "Platillo T18 C falla", "Platillos", 9500, 1, "ing-ok"),
            ("p-beb", "T18-BE", "Bebida T18", "Bebidas", 3000, 1, "ing-ok"),
            ("p-poco", "T18-PO", "Sandwich Poco T18", "Postres", 4000, 1, "ing-low"),
            ("p-agot", "T18-AG", "Pastel Agotado T18", "Postres", 5000, 1, "ing-out"),
            ("p-libre", "T18-LI", "Galleta Libre T18", "Postres", 2000, 0, None),
        ]
        for i in range(1, 25):
            prods.append((f"p-rel-{i:02d}", f"T18-R{i:02d}", f"Relleno T18 {i:02d}", "Relleno", 1000, 0, None))
        for pid, sku, name, cat, price, prepared, ing in prods:
            cur.execute(
                "INSERT INTO products (id, sku, barcode, name, category, price_cents, is_prepared, is_active, is_combo, created_at) "
                "VALUES (?, ?, NULL, ?, ?, ?, ?, 1, 0, ?)", (pid, sku, name, cat, price, prepared, now_str))
            if ing:
                cur.execute("INSERT INTO recipes (id, product_id, version, created_at) VALUES (?, ?, 1, ?)", (f"rcp-{pid}", pid, now_str))
                cur.execute("INSERT INTO recipe_items (recipe_id, ingredient_id, quantity_base_units) VALUES (?, ?, 100)", (f"rcp-{pid}", ing))
        # Producto dado de baja: no debe aparecer
        cur.execute("INSERT INTO products (id, sku, barcode, name, category, price_cents, is_prepared, is_active, is_combo, created_at) "
                    "VALUES ('p-baja', 'T18-BA', NULL, 'Producto Baja T18', 'Platillos', 1000, 0, 0, 0, ?)", (now_str,))
        # Imágenes: A y Bebida con imagen válida; C con datos corruptos (marcador, sigue vendiéndose)
        good_a, good_b = png(64, 64, (200, 60, 40)), png(64, 64, (40, 90, 200))
        for pid, blob in (("p-plat-a", good_a), ("p-beb", good_b), ("p-plat-c", b"no-es-una-imagen")):
            cur.execute("INSERT INTO product_images (id, product_id, mime_type, image_blob, thumbnail_blob) VALUES (?, ?, 'image/png', ?, ?)",
                        (f"img-{pid}", pid, blob, blob))
        # Cajero sin pos.visual_catalog: rol propio con solo pos.sell
        cur.execute("INSERT INTO roles (id, name, description, is_system) VALUES ('role-t18-novc', 'Sin catalogo T18', 'Prueba', 0)")
        cur.execute("INSERT INTO role_permissions (role_id, permission_id) VALUES ('role-t18-novc', 'pos.sell')")
        cur.execute("INSERT INTO users (id, username, display_name, email, password_hash, role_id, is_active, created_at) "
                    "SELECT 'user-novc-t18', ?, 'Sin catalogo T18', 'novc@t18.local', password_hash, 'role-t18-novc', 1, created_at "
                    "FROM users WHERE username = ? LIMIT 1", (NOVC_USER, OWNER_USER))
        con.commit()
    finally:
        con.close()


# ----------------------------------------------------------------------------------------------- escenarios

def scenario_profile(proc, hwnd_main, db_path, label, touch, first_profile):
    prof = "Táctil" if touch else "Estándar"
    tag = f"{label.lower()}_{'tactil' if touch else 'estandar'}"
    pid = proc.pid
    print(f"\n--- Perfil {prof} ---", flush=True)
    set_profile_touch(hwnd_main, touch)
    set_client_logical_size(hwnd_main, 1200, 720, x_log=16, y_log=16)
    time.sleep(0.4)

    click_sidebar_section(hwnd_main, "Punto de Venta")
    time.sleep(0.3)
    # Al entrar a Punto de Venta se abre Venta (lista), que sigue siendo la predeterminada
    assert find_button(hwnd_main, "Cobrar") and buttons_list(hwnd_main, "Agregar al Carrito"), "Venta (lista) debe ser la predeterminada"
    click_subnav(hwnd_main, "Catálogo visual")
    time.sleep(0.8)

    # --- 1200x720
    adds = assert_state_ok(hwnd_main, f"Catálogo {prof} 1200x720", f"{tag}_1200x720.png")
    assert_cards(hwnd_main, touch, f"Catálogo {prof} 1200x720")
    base_cards = len(adds)

    # Sin productos de baja, y los combos/productos activos aparecen: búsqueda por nombre
    search_for(hwnd_main, "Baja T18")
    assert not buttons_list(hwnd_main, "Agregar"), "Un producto dado de baja no debe aparecer en el catálogo"
    assert any("No hay productos que coincidan" in t for t in statics_of(hwnd_main)), "Falta el aviso de sin coincidencias"
    set_edit_text(search_field(hwnd_main), "")
    time.sleep(0.7)

    # --- Paginación con controles reales
    next_btn = find_button(hwnd_main, "Siguiente")
    assert user32.IsWindowEnabled(next_btn), "Con 30 productos activos debe haber página siguiente"
    assert not user32.IsWindowEnabled(find_button(hwnd_main, "Anterior")), "En la primera página «Anterior» está deshabilitado"
    assert any(t == "Página 1" for t in statics_of(hwnd_main))
    click_button(next_btn)
    time.sleep(0.5)
    assert any(t == "Página 2" for t in statics_of(hwnd_main)), "Debe mostrar «Página 2»"
    assert user32.IsWindowEnabled(find_button(hwnd_main, "Anterior"))
    click_button(find_button(hwnd_main, "Anterior"))
    time.sleep(0.5)
    assert any(t == "Página 1" for t in statics_of(hwnd_main))

    # --- Filtro por categoría
    chip_bebidas = find_button(hwnd_main, "Bebidas")
    click_button(chip_bebidas)
    time.sleep(0.6)
    texts = [t.replace("\n", " ") for (h, c, t) in visible(hwnd_main) if c.lower() == "static" and t]
    assert any(t.startswith("Bebida T18") for t in texts), "El filtro «Bebidas» debe mostrar Bebida T18"
    assert not any(t.startswith("Platillo T18") for t in texts), "El filtro «Bebidas» no debe mostrar platillos"
    click_button(find_button(hwnd_main, "Todas"))
    time.sleep(0.6)

    # --- Estados de existencia
    search_for(hwnd_main, "Agotado T18")
    btn_ag, texts_ag = card_info(hwnd_main, "Pastel Agotado")
    assert "Agotado" in texts_ag, f"La tarjeta agotada debe decir «Agotado»: {texts_ag}"
    assert not user32.IsWindowEnabled(btn_ag), "El botón Agregar de un agotado debe estar deshabilitado"
    user32.PostMessageW(btn_ag, BM_CLICK, 0, 0)
    time.sleep(0.3)
    assert count_text(hwnd_main) == 0, "Un producto agotado no se agrega"
    search_for(hwnd_main, "Poco T18")
    btn_po, texts_po = card_info(hwnd_main, "Sandwich Poco")
    assert "Poco" in texts_po, f"La tarjeta con poca existencia debe decir «Poco»: {texts_po}"
    assert user32.IsWindowEnabled(btn_po)
    search_for(hwnd_main, "Libre T18")
    btn_li, texts_li = card_info(hwnd_main, "Galleta Libre")
    assert "Agotado" not in texts_li and "Poco" not in texts_li, "Sin control de existencia se vende normal"
    assert user32.IsWindowEnabled(btn_li)

    # --- Caso de specs 271: dos platillos (con y sin imagen) y una bebida, un solo carrito
    add_from_card(hwnd_main, "Platillo T18 A")
    add_from_card(hwnd_main, "Platillo T18 B")
    add_from_card(hwnd_main, "Bebida T18")
    assert count_text(hwnd_main) == 3, f"3 artículos en el carrito, hay {count_text(hwnd_main)}"
    assert cart_total(hwnd_main) == "$200.00", f"Total esperado $200.00, hay {cart_total(hwnd_main)}"
    assert len(cart_lines_text(hwnd_main)) == 3, "La lista de líneas del carrito debe tener 3 líneas"
    # Imagen que falla: el producto sigue vendiéndose con el marcador
    search_for(hwnd_main, "falla")
    btn_fail, _t = card_info(hwnd_main, "Platillo T18 C")
    assert user32.IsWindowEnabled(btn_fail), "Una imagen que falla no impide vender"

    # --- El carrito se conserva al cambiar a Venta y volver
    click_subnav(hwnd_main, "Venta")
    time.sleep(0.6)
    lists = [h for (h, c, _t) in visible(hwnd_main) if c.lower() == "syslistview32"]
    assert lists and send_msg(lists[0], LVM_GETITEMCOUNT, 0, 0) == 3, "Venta debe ver las 3 líneas del mismo carrito"
    assert cart_total(hwnd_main) == "$200.00", "Venta debe ver el mismo total"
    click_subnav(hwnd_main, "Catálogo visual")
    time.sleep(0.8)
    assert count_text(hwnd_main) == 3 and cart_total(hwnd_main) == "$200.00", "El carrito se conserva al volver al catálogo"

    # --- Quitar una pieza desde el catálogo se refleja en Venta
    add_from_card(hwnd_main, "Platillo T18 A")                     # Platillo A: cantidad 2
    assert count_text(hwnd_main) == 4 and cart_total(hwnd_main) == "$280.00", f"Con A dos veces: {cart_total(hwnd_main)}"
    minus = sorted(buttons_list(hwnd_main, "−"), key=lambda h: get_rect(h)[1])
    assert len(minus) >= 1, "Faltan los botones «−» de las líneas"
    scale = get_window_scale(hwnd_main) or 1.0
    for b in minus + buttons_list(hwnd_main, "×"):
        r = get_rect(b)
        need = round((48 if touch else 36) * scale) - 1
        assert r[3] - r[1] >= need and r[2] - r[0] >= need, f"Botón de línea de {r[2]-r[0]}x{r[3]-r[1]}px < {need}px"
    click_button(minus[0])                                          # la primera línea es Platillo A
    time.sleep(0.4)
    assert count_text(hwnd_main) == 3 and cart_total(hwnd_main) == "$200.00", f"Tras quitar una pieza: {cart_total(hwnd_main)}"
    click_subnav(hwnd_main, "Venta")
    time.sleep(0.6)
    lists = [h for (h, c, _t) in visible(hwnd_main) if c.lower() == "syslistview32"]
    assert send_msg(lists[0], LVM_GETITEMCOUNT, 0, 0) == 3 and cart_total(hwnd_main) == "$200.00", "Venta refleja la pieza quitada"
    click_subnav(hwnd_main, "Catálogo visual")
    time.sleep(0.8)

    # --- Cobrar desde el catálogo: un solo ticket
    sales_before = db_one(db_path, "SELECT COUNT(*) FROM sales")
    post_click_button(find_button(hwnd_main, "Cobrar"))
    hwnd_chk, _ = wait_for_window(pid, "Cobro de Venta", timeout=8.0)
    time.sleep(0.3)
    choose_method(pid, hwnd_chk, "Transferencia")
    finish_sale(pid, hwnd_chk)
    assert db_one(db_path, "SELECT COUNT(*) FROM sales") == sales_before + 1, "Debe haber exactamente una venta nueva"
    row = db_rows(db_path, "SELECT total_cents, rowid FROM sales ORDER BY created_at DESC, rowid DESC LIMIT 1")[0]
    assert row[0] == 20000, f"La venta debe sumar $200.00, suma {row[0]}"
    qty = db_one(db_path, "SELECT SUM(quantity) FROM sale_items WHERE sale_id = (SELECT id FROM sales ORDER BY created_at DESC, rowid DESC LIMIT 1)")
    assert qty == 3, f"La venta debe llevar 3 piezas, lleva {qty}"
    assert count_text(hwnd_main) == 0, "Tras el cobro el carrito queda vacío"

    # --- 960x600: estado y 8 líneas con Cobrar y Cancelar visibles
    set_client_logical_size(hwnd_main, 960, 600, x_log=16, y_log=16)
    time.sleep(0.6)
    set_edit_text(search_field(hwnd_main), "")
    time.sleep(0.7)
    assert_state_ok(hwnd_main, f"Catálogo {prof} 960x600", f"{tag}_960x600.png")
    assert_cards(hwnd_main, touch, f"Catálogo {prof} 960x600")
    for i in range(1, 9):
        add_from_card(hwnd_main, f"Relleno T18 {i:02d}")
    assert count_text(hwnd_main) == 8, f"8 líneas en el carrito, hay {count_text(hwnd_main)}"
    set_edit_text(search_field(hwnd_main), "")
    time.sleep(0.7)
    main_rc = get_rect(hwnd_main)
    for name in ("Cobrar", "Cancelar pedido"):
        r = get_rect(find_button(hwnd_main, name))
        assert r[0] >= main_rc[0] and r[2] <= main_rc[2] and r[1] >= main_rc[1] and r[3] <= main_rc[3], \
            f"«{name}» sale de la ventana con 8 líneas: {r} vs {main_rc}"
        assert r[3] - r[1] > 20, f"«{name}» aplastado: {r}"
    # Con 8 líneas la lista de líneas muestra al menos una línea completa (con sus botones − y ×) y se desplaza por dentro
    first_minus = min(buttons_list(hwnd_main, "−"), key=lambda h: get_rect(h)[1])
    scroll_rc = get_rect(user32.GetParent(user32.GetParent(first_minus)))
    mr = get_rect(first_minus)
    assert mr[1] >= scroll_rc[1] and mr[3] <= scroll_rc[3], f"La primera línea del carrito no se ve completa: {mr} vs {scroll_rc}"
    print(f"  [MEDIDA] {prof} 960x600 con 8 líneas: área de líneas {(scroll_rc[3]-scroll_rc[1])}px alto, "
          f"Cobrar {get_rect(find_button(hwnd_main, 'Cobrar'))[3]-get_rect(find_button(hwnd_main, 'Cobrar'))[1]}px", flush=True)
    # La tarjeta de la cuenta no debe cortar sus textos con 8 líneas
    assert_state_ok(hwnd_main, f"Catálogo {prof} 960x600 con 8 líneas", f"{tag}_960x600_8lineas.png")
    # Cancelar pedido vacía el carrito (mismo flujo que Venta)
    post_click_button(find_button(hwnd_main, "Cancelar pedido"))
    wait_messagebox_and_read(pid, "Confirmar Cancelación", "Sí")
    time.sleep(0.6)
    assert count_text(hwnd_main) == 0, "Cancelar pedido vacía el carrito"
    set_client_logical_size(hwnd_main, 1200, 720, x_log=16, y_log=16)
    time.sleep(0.4)
    click_subnav(hwnd_main, "Venta")
    time.sleep(0.3)


def fullscreen_pass(exe_path, work_dir, data_dir, profile_cfg, profile_label, username, password, qa_tag):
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
        set_text(edits[0], username)
        set_text(edits[1], password)
        time.sleep(0.2)
        post_click(btns[0])
        hwnd_main, _ = wait_window(proc.pid, "Cafetería ITCH II", exclude=["Primer Inicio", "Iniciar Sesión"], timeout=12.0)
        time.sleep(0.6)
        style = user32.GetWindowLongW(hwnd_main, LIB_GWL_STYLE)
        assert (style & WS_CAPTION) == 0, f"[{profile_label}] La ventana no arrancó en pantalla completa"
        scale = get_window_scale(hwnd_main)
        click_sidebar_section(hwnd_main, "Punto de Venta")
        click_subnav(hwnd_main, "Catálogo visual")
        time.sleep(0.9)
        os.makedirs(QA_DIR, exist_ok=True)
        results = []
        for stage, adds_n in (("vacio", 0), ("con_3_lineas", 3)):
            if adds_n:
                for name in ("Platillo T18 A", "Platillo T18 B", "Bebida T18"):
                    add_from_card(hwnd_main, name)
                set_edit_text(search_field(hwnd_main), "")
                time.sleep(0.8)
            img, w_rc = capture_window_img(hwnd_main, os.path.join(QA_DIR, f"{qa_tag}_pantalla_completa_{stage}.png"))
            m = measure_view(hwnd_main, img, w_rc, profile_label, f"catalogo_{stage}", scale)
            print(f"  [FULLSCREEN {profile_label:8s}] {stage:13s} cumple={m['cumple']} vscroll={m['vscroll']} hscroll={m['hscroll']} "
                  f"content={m['content_w']}x{m['content_h']} union={m['union_w_pct']:.1f}%x{m['union_h_pct']:.1f}% "
                  f"gapH={m['max_h_gap']}px({m['max_h_gap_pct']:.1f}%) gapV={m['max_v_gap']}px({m['max_v_gap_pct']:.1f}%) txt={m['texto_cortado']}",
                  flush=True)
            assert m["vscroll"] == "NO", f"[{profile_label}] barra vertical de página en pantalla completa ({stage})"
            assert m["hscroll"] == "NO", f"[{profile_label}] barra horizontal en pantalla completa ({stage})"
            assert m["texto_cortado"] in ("-", "", None), f"[{profile_label}] texto cortado en pantalla completa ({stage}): {m['texto_cortado']}"
            assert m["cumple"] == "SI", f"[{profile_label}] franjas/aprovechamiento de pantalla completa fuera del umbral ({stage}): {m}"
            results.append(m)
            assert_cards(hwnd_main, profile_cfg == "touch", f"Catálogo {profile_label} pantalla completa")
        user32.PostMessageW(hwnd_main, WM_CLOSE, 0, 0)
        proc.wait(timeout=8.0)
        return results
    finally:
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=3.0)
            except Exception:
                proc.kill()
                proc.wait(timeout=2.0)


def run_suite(label, exe_path):
    print(f"\n=== Ejecutando prueba T18 en {label}: {exe_path} ===", flush=True)
    assert os.path.exists(exe_path), f"No existe ejecutable: {exe_path}"
    work_dir = os.path.dirname(exe_path)
    with tempfile.TemporaryDirectory(prefix=f"cafeteria_t18_{label.lower()}_", ignore_cleanup_errors=True) as data_dir:
        db_path = os.path.join(data_dir, "cafeteria.db")
        env = os.environ.copy()
        env["PATH"] = work_dir + ";" + env.get("PATH", "")
        env["CAFETERIA_DATA_DIR"] = data_dir
        env["CAFETERIA_UPDATE_CHECK"] = "0"
        procs = []
        now_str = time.strftime("%Y-%m-%d %H:%M:%S")
        try:
            # 1. Alta del Dueño
            p1 = subprocess.Popen([exe_path], cwd=work_dir, env=env)
            procs.append(p1)
            hwnd_init, _ = wait_for_window(p1.pid, "Primer Inicio", timeout=12.0)
            init_edits = sorted([(h, get_rect(h)) for (h, c, _t) in enum_children(hwnd_init) if c.lower() == "edit" and user32.IsWindowVisible(h)],
                                key=lambda x: x[1][1])
            for (h, _r), text in zip(init_edits, ["Dueno T18", OWNER_USER, "dueno@t18.local", OWNER_PASS, OWNER_PASS]):
                set_edit_text(h, text)
            btn_init = next(h for (h, c, _t) in enum_children(hwnd_init) if c.lower() == "button" and user32.IsWindowVisible(h))
            click_button(btn_init)
            hwnd_m1, _ = wait_for_window(p1.pid, "Cafetería ITCH II", exclude=("Primer Inicio",), timeout=15.0)
            user32.PostMessageW(hwnd_m1, WM_CLOSE, 0, 0)
            p1.wait(timeout=8)

            # 2. Sembrado
            seed(db_path, now_str)

            # 3. Dueño: turno abierto y escenarios en los dos perfiles
            p2, hwnd_main = login_window(exe_path, work_dir, env, OWNER_USER, OWNER_PASS)
            procs.append(p2)
            set_profile_touch(hwnd_main, False)
            click_sidebar_section(hwnd_main, "Caja y Reportes")
            click_subnav(hwnd_main, "Caja y turnos")
            time.sleep(0.4)
            open_edit = [h for (h, c, _t) in visible(hwnd_main) if c.lower() == "edit"][0]
            set_edit_text(open_edit, "500.00")
            btn_open = next(h for (h, c, t) in visible(hwnd_main) if c.lower() == "button" and "Abrir Turno de Caja" in t)
            post_click_button(btn_open)
            wait_messagebox_and_read(p2.pid, "Turno Abierto", "Aceptar")

            for touch in (False, True):
                scenario_profile(p2, hwnd_main, db_path, label, touch, first_profile=not touch)
            assert db_one(db_path, "SELECT COUNT(*) FROM sales") == 2, "Una venta por perfil (dos en total)"
            user32.PostMessageW(hwnd_main, WM_CLOSE, 0, 0)
            try:
                p2.wait(timeout=8)
            except subprocess.TimeoutExpired:
                print("  [DIAG] ventanas tras WM_CLOSE:", [(hex(w), t) for (w, t) in find_windows_by_pid(p2.pid)], flush=True)
                raise

            # 4. Sin pos.visual_catalog la subsección no aparece
            p3, hwnd_nv = login_window(exe_path, work_dir, env, NOVC_USER, OWNER_PASS)
            procs.append(p3)
            click_sidebar_section(hwnd_nv, "Punto de Venta")
            time.sleep(0.5)
            subs = [t for (h, c, t) in visible(hwnd_nv) if c.lower() == "button"]
            assert "Venta" in subs, f"Debe verse «Venta»: {subs}"
            assert "Catálogo visual" not in subs, f"Sin pos.visual_catalog no debe verse «Catálogo visual»: {subs}"
            print("  Sin pos.visual_catalog: la subsección «Catálogo visual» no aparece.", flush=True)
            user32.PostMessageW(hwnd_nv, WM_CLOSE, 0, 0)
            p3.wait(timeout=8)

            # 5. Pantalla completa, Estándar y Táctil
            for cfg, plabel in (("standard", "Estandar"), ("touch", "Tactil")):
                fullscreen_pass(exe_path, work_dir, data_dir, cfg, plabel, OWNER_USER, OWNER_PASS, f"{label.lower()}_{cfg}")
        finally:
            for p in procs:
                if p.poll() is None:
                    p.terminate()
                    try:
                        p.wait(timeout=3.0)
                    except Exception:
                        p.kill()


def main():
    dpi, scale = ensure_supported_system_dpi()
    print(f"Sistema verificado con {format_dpi_info(dpi)}", flush=True)
    ensure_no_app_running()
    run_suite("Release", RELEASE_EXE)
    if "--release-only" in sys.argv:
        print("\n[EXITO] Prueba T18 superada en Release (sin Debug por --release-only).", flush=True)
        return
    ensure_no_app_running()
    run_suite("Debug", DEBUG_EXE)
    print("\n[EXITO TOTAL] Prueba T18 superada en Release y Debug.", flush=True)


if __name__ == "__main__":
    main()
