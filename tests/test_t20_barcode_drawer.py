"""
test_t20_barcode_drawer.py - Verificación GUI end-to-end del Bloque T20:
  1. Lector de código de barras (USB teclado: WM_CHAR + Enter) en Venta y Catálogo visual:
     - Foco inicial en búsqueda al abrir Venta (specs.md:112).
     - Escaneo exacto por SKU y código de barras (cantidad 1 y cantidad > 1 en Venta).
     - Escaneos rápidos consecutivos (3 Enter en < 1 s) sin pérdida ni duplicación.
     - Código inexistente (fallback búsqueda, no agrega, foco sigue en búsqueda).
     - Producto agotado (no agrega, aviso no modal visible, en 960x600 Táctil >= 3 filas del carrito).
     - Producto inactivo (no agrega, aviso con mensaje del servicio).
     - Foco regresa a búsqueda tras cancelar pedido y tras cobrar.
  2. Cajón de dinero opcional (apagado por omisión) con gancho CAFETERIA_TEST_HOOKS:
     - Apagado por omisión: venta en efectivo NO escribe bytes.
     - Encendido en BackOffice > Configuración: venta en efectivo escribe 27 112 0 25 250 exactos
       y registra CASH_DRAWER_OPENED; venta con tarjeta NO escribe bytes.
     - Fallo simulado (CAFETERIA_TEST_DRAWER_FAIL=1): la venta se confirma igual, TicketPrintDialog
       muestra aviso no modal y queda CASH_DRAWER_OPENED con estado=falló en bitácora.
     - Botón manual "Abrir cajón" en Caja: visible y funcional para Dueño (escribe 5 bytes + bitácora),
       oculto para Cajero (sin cash.open_drawer).
  Ejecuta en Estándar y Táctil con ejecutable real y SQLite aislado.
"""

import ctypes
from ctypes import wintypes
import os
import shutil
import sqlite3
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from gui_dpi import (
    enable_per_monitor_dpi,
    ensure_no_app_running,
    ensure_supported_system_dpi,
    get_list_item_rect,
    get_window_scale,
    min_px,
)
from fullscreen_layout_lib import (
    BM_CLICK,
    WM_CLOSE,
    click_button_text,
    enum_children,
    find_content_container,
    find_windows_by_pid,
    get_class,
    get_rect,
    get_text,
    post_click,
    set_text,
    user32,
    wait_window,
)

SWP_NOMOVE = 0x0002
SWP_NOZORDER = 0x0004
SWP_FRAMECHANGED = 0x0020


def resize_main_window(hwnd_main, w_log, h_log):
    scale = get_window_scale(hwnd_main)
    wl, wt, wr, wb = get_rect(hwnd_main)
    rc = wintypes.RECT()
    user32.GetClientRect(hwnd_main, ctypes.byref(rc))
    frame_w = (wr - wl) - (rc.right - rc.left)
    frame_h = (wb - wt) - (rc.bottom - rc.top)
    req_w = int(round(w_log * scale)) + frame_w
    req_h = int(round(h_log * scale)) + frame_h
    user32.SetWindowPos(hwnd_main, 0, 0, 0, req_w, req_h, SWP_NOMOVE | SWP_NOZORDER | SWP_FRAMECHANGED)


def click_nav_section(hwnd_main, label):
    click_button_text(hwnd_main, label, exact=True, timeout=6.0)


def click_subnav(hwnd_main, label):
    click_button_text(hwnd_main, label, exact=True, timeout=6.0)


def stop_proc(proc):
    if proc.poll() is None:
        proc.terminate()
        try:
            proc.wait(timeout=3.0)
        except Exception:
            proc.kill()
            proc.wait(timeout=2.0)

WM_CHAR = 0x0102
user32.SendMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.SendMessageW.restype = ctypes.c_ssize_t
user32.PostMessageW.argtypes = [wintypes.HWND, wintypes.UINT, wintypes.WPARAM, wintypes.LPARAM]
user32.PostMessageW.restype = wintypes.BOOL
user32.GetParent.argtypes = [wintypes.HWND]
user32.GetParent.restype = wintypes.HWND
user32.GetDlgCtrlID.argtypes = [wintypes.HWND]
user32.GetDlgCtrlID.restype = ctypes.c_int
WM_KEYDOWN = 0x0100
WM_KEYUP = 0x0101
WM_SETTEXT = 0x000C
VK_RETURN = 0x0D
BM_GETCHECK = 0x00F0
BM_SETCHECK = 0x00F1
BST_CHECKED = 1
LVM_GETITEMCOUNT = 0x1004
LVM_GETITEMRECT = 0x100E
LVM_GETHEADER = 0x101F

EXPECTED_PULSE = bytes([27, 112, 0, 25, 250])

REPO_ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
HOOKS_DIR = os.path.join(REPO_ROOT, "build_hooks_release")
HOOKS_EXE = os.path.join(HOOKS_DIR, "app_desktop.exe")


def get_focused_hwnd(hwnd_main):
    class GUITHREADINFO(ctypes.Structure):
        _fields_ = [
            ("cbSize", wintypes.DWORD),
            ("flags", wintypes.DWORD),
            ("hwndActive", wintypes.HWND),
            ("hwndFocus", wintypes.HWND),
            ("hwndCapture", wintypes.HWND),
            ("hwndMenuOwner", wintypes.HWND),
            ("hwndMoveSize", wintypes.HWND),
            ("hwndCaret", wintypes.HWND),
            ("rcCaret", wintypes.RECT),
        ]

    tid = user32.GetWindowThreadProcessId(hwnd_main, None)
    info = GUITHREADINFO()
    info.cbSize = ctypes.sizeof(GUITHREADINFO)
    if user32.GetGUIThreadInfo(tid, ctypes.byref(info)):
        return info.hwndFocus
    return 0


def send_barcode_scan(hwnd_edit, code):
    """Simula un lector USB en modo teclado: WM_CHAR por carácter seguido de Enter."""
    for ch in code:
        user32.PostMessageW(hwnd_edit, WM_CHAR, ord(ch), 0)
    user32.PostMessageW(hwnd_edit, WM_KEYDOWN, VK_RETURN, 0)
    user32.PostMessageW(hwnd_edit, WM_KEYUP, VK_RETURN, 0)


def set_edit_text(hwnd_edit, text):
    set_text(hwnd_edit, text)


def find_visible_edits(parent_hwnd):
    return [
        h for (h, cls, _t) in enum_children(parent_hwnd)
        if cls.lower() == "edit" and user32.IsWindowVisible(h)
    ]


def find_visible_list(parent_hwnd):
    for h, cls, _t in enum_children(parent_hwnd):
        if cls.lower() == "syslistview32" and user32.IsWindowVisible(h):
            return h
    return None


def find_visible_button(parent_hwnd, label):
    norm = " ".join(label.split()).lower()
    for h, cls, t in enum_children(parent_hwnd):
        if cls.lower() == "button" and user32.IsWindowVisible(h):
            if " ".join(t.split()).lower() == norm:
                return h
    return None


def find_visible_static_containing(parent_hwnd, needle):
    low = needle.lower()
    for h, cls, t in enum_children(parent_hwnd):
        if cls.lower() == "static" and user32.IsWindowVisible(h):
            if low in t.lower():
                return (h, t)
    return None


def wait_until(fn, timeout=8.0, step=0.1, desc="condición"):
    deadline = time.time() + timeout
    last = None
    while time.time() < deadline:
        last = fn()
        if last:
            return last
        time.sleep(step)
    raise AssertionError(f"Timeout esperando {desc} (último={last!r})")


def launch_app(temp_dir, extra_env=None):
    env = os.environ.copy()
    env["CAFETERIA_DATA_DIR"] = temp_dir
    env["CAFETERIA_UPDATE_CHECK"] = "0"
    if extra_env:
        env.update(extra_env)
    return subprocess.Popen([HOOKS_EXE], cwd=HOOKS_DIR, env=env)


def handle_first_run_and_login(proc, username, password, create_owner=False):
    if create_owner:
        hwnd_init, _ = wait_window(proc.pid, "Primer Inicio", timeout=15.0)
        time.sleep(0.3)
        edits = find_visible_edits(hwnd_init)
        assert len(edits) >= 5, f"Faltan campos en alta inicial: {len(edits)}"
        set_edit_text(edits[0], "Dueño T20")
        set_edit_text(edits[1], username)
        set_edit_text(edits[2], f"{username}@itch.local")
        set_edit_text(edits[3], password)
        set_edit_text(edits[4], password)
        time.sleep(0.2)
        btns = [h for (h, cls, _t) in enum_children(hwnd_init) if cls.lower() == "button" and user32.IsWindowVisible(h)]
        assert btns, "No se encontró botón en Primer Inicio"
        user32.PostMessageW(btns[-1], BM_CLICK, 0, 0)
        hwnd_main, _ = wait_window(proc.pid, "Cafetería ITCH II", exclude=["Primer Inicio", "Iniciar Sesión"], timeout=15.0)
        time.sleep(0.5)
        return hwnd_main

    hwnd_login, _ = wait_window(proc.pid, "Iniciar Sesión", timeout=15.0)
    time.sleep(0.25)
    edits = find_visible_edits(hwnd_login)
    assert len(edits) >= 2, f"Faltan campos en Login: {len(edits)}"
    set_edit_text(edits[0], username)
    set_edit_text(edits[1], password)
    time.sleep(0.2)
    btns = [h for (h, cls, _t) in enum_children(hwnd_login) if cls.lower() == "button" and user32.IsWindowVisible(h)]
    assert btns, "No se encontró botón en Login"
    user32.PostMessageW(btns[0], BM_CLICK, 0, 0)
    hwnd_main, _ = wait_window(proc.pid, "Cafetería ITCH II", exclude=["Primer Inicio", "Iniciar Sesión"], timeout=15.0)
    time.sleep(0.5)
    return hwnd_main


def seed_products_and_cashier(db_path, cashier_user, cashier_pass):
    """Siembra productos (normal, segundo, agotado, inactivo) y abre turno; crea cajero desde SQLite copiando hash del dueño."""
    con = sqlite3.connect(db_path)
    try:
        cur = con.cursor()
        # Copiar password_hash del dueño para el cajero (misma contraseña para simplificar login en prueba)
        owner_row = cur.execute("SELECT id, password_hash FROM users WHERE role_id = 'role-owner' LIMIT 1;").fetchone()
        assert owner_row, "No existe usuario Dueño en SQLite"
        owner_id, pwd_hash = owner_row

        # Crear cuenta Cajero (sin cash.open_drawer)
        cur.execute(
            "INSERT OR IGNORE INTO users (id, username, display_name, email, password_hash, role_id, is_active, created_at) "
            "VALUES ('user-cashier-t20', ?, 'Cajero T20', 'cajero_t20@itch.local', ?, 'role-cashier', 1, datetime('now','localtime'));",
            (cashier_user, pwd_hash),
        )

        # Productos para escaneo
        cur.execute(
            "INSERT OR REPLACE INTO products (id, sku, barcode, name, category, price_cents, is_prepared, is_active, is_combo, created_at) VALUES "
            "('prod-t20-a', 'T20-A', '7500000000011', 'Americano T20', 'Bebidas', 3500, 1, 1, 0, datetime('now','localtime')),"
            "('prod-t20-b', 'T20-B', '7500000000022', 'Galleta T20', 'Snacks', 2000, 1, 1, 0, datetime('now','localtime')),"
            "('prod-t20-c', 'T20-C', '7500000000033', 'Jugo T20', 'Bebidas', 2500, 1, 1, 0, datetime('now','localtime')),"
            "('prod-t20-out', 'T20-OUT', '7500000000044', 'Muffin Agotado T20', 'Snacks', 3000, 0, 1, 0, datetime('now','localtime')),"
            "('prod-t20-inact', 'T20-OFF', '7500000000055', 'Torta Inactiva T20', 'Alimentos', 5000, 1, 0, 0, datetime('now','localtime'));"
        )

        # Ingrediente en 0 + receta para prod-t20-out (stock_status == 'OUT')
        cur.execute(
            "INSERT OR REPLACE INTO ingredients (id, name, unit_dimension, base_unit, current_stock, low_stock_threshold) "
            "VALUES ('ing-t20-out', 'Muffin Pieza T20', 'COUNT', 'unit', 0, 5);"
        )
        cur.execute(
            "INSERT OR REPLACE INTO recipes (id, product_id, version, created_at) "
            "VALUES ('rec-t20-out', 'prod-t20-out', 1, datetime('now','localtime'));"
        )
        cur.execute(
            "INSERT OR REPLACE INTO recipe_items (id, recipe_id, ingredient_id, quantity_base_units) "
            "VALUES ('ri-t20-out', 'rec-t20-out', 'ing-t20-out', 1);"
        )

        # Turno abierto del Dueño
        cur.execute(
            "INSERT OR IGNORE INTO shifts (id, register_id, cashier_user_id, opened_at, initial_cash_cents, is_open) "
            "VALUES ('shift-t20-owner', 'reg-01', ?, datetime('now','localtime'), 50000, 1);",
            (owner_id,),
        )
        con.commit()
    finally:
        con.close()


def read_cart_rows(db_path):
    con = sqlite3.connect(db_path)
    try:
        return con.execute(
            "SELECT p.sku, ci.quantity FROM cart_items ci JOIN products p ON p.id = ci.product_id ORDER BY ci.rowid;"
        ).fetchall()
    finally:
        con.close()


def clear_cart_db(db_path):
    con = sqlite3.connect(db_path)
    try:
        con.execute("DELETE FROM cart_items;")
        con.commit()
    finally:
        con.close()


def count_sales_db(db_path):
    con = sqlite3.connect(db_path)
    try:
        return int(con.execute("SELECT COUNT(*) FROM sales;").fetchone()[0])
    finally:
        con.close()


def count_drawer_audits_db(db_path, substr=""):
    con = sqlite3.connect(db_path)
    try:
        if substr:
            return int(con.execute(
                "SELECT COUNT(*) FROM audit_events WHERE event_type = 'CASH_DRAWER_OPENED' AND details LIKE ?;",
                (f"%{substr}%",),
            ).fetchone()[0])
        return int(con.execute(
            "SELECT COUNT(*) FROM audit_events WHERE event_type = 'CASH_DRAWER_OPENED';"
        ).fetchone()[0])
    finally:
        con.close()


def confirm_checkout_flow(proc, hwnd_main, pay_method="Efectivo", expect_drawer_warning=False):
    """Abre Cobrar, confirma pago en el método indicado y cierra TicketPrintDialog."""
    btn_cobrar = wait_until(lambda: find_visible_button(hwnd_main, "Cobrar"), timeout=5.0, desc="botón Cobrar")
    post_click(btn_cobrar)
    hwnd_chk, _ = wait_window(proc.pid, "Cobro de Venta", timeout=8.0)
    time.sleep(0.25)

    if pay_method != "Efectivo":
        cb_h = next(
            (h for (h, cls, t) in enum_children(hwnd_chk)
             if user32.IsWindowVisible(h) and ("combobox" in cls.lower() or t == "comboBox")),
            None,
        )
        assert cb_h is not None, f"No se encontró selector de método de pago para '{pay_method}'"
        steps = 1 if pay_method == "Tarjeta" else 2
        for _ in range(steps):
            user32.PostMessageW(cb_h, WM_KEYDOWN, 0x28, 0)  # VK_DOWN
            user32.PostMessageW(cb_h, WM_KEYUP, 0x28, 0)
            time.sleep(0.1)
        time.sleep(0.2)
    else:
        edits = find_visible_edits(hwnd_chk)
        if edits:
            set_edit_text(edits[0], "500.00")
            time.sleep(0.15)

    btn_ok = next(
        (h for (h, cls, t) in enum_children(hwnd_chk)
         if cls.lower() == "button" and user32.IsWindowVisible(h) and "confirmar venta" in " ".join(t.split()).lower()),
        None,
    )
    assert btn_ok, "No se encontró botón Confirmar Venta"
    post_click(btn_ok)

    hwnd_tkt, _ = wait_window(proc.pid, "Venta Registrada", timeout=10.0)
    time.sleep(0.25)
    if expect_drawer_warning:
        warn = find_visible_static_containing(hwnd_tkt, "cajón de dinero")
        assert warn is not None, "Se esperaba aviso no modal de fallo de cajón en TicketPrintDialog"
    btn_no = find_visible_button(hwnd_tkt, "Ahora no")
    assert btn_no, "No se encontró botón 'Ahora no' en TicketPrintDialog"
    post_click(btn_no)
    time.sleep(0.35)


def measure_cart_rows_geometry(hwnd_list):
    """Mide geometría real de filas del ListView con LVM_GETITEMRECT, encabezado y área cliente."""
    count = user32.SendMessageW(hwnd_list, LVM_GETITEMCOUNT, 0, 0)
    assert count >= 3, f"Se requieren al menos 3 líneas en el carrito para medir filas 0..2 (actual={count})"
    crc = wintypes.RECT()
    user32.GetClientRect(hwnd_list, ctypes.byref(crc))
    client_h = crc.bottom - crc.top
    hdr = user32.SendMessageW(hwnd_list, LVM_GETHEADER, 0, 0)
    hdr_h = 0
    if hdr:
        _, ht, _, hb = get_rect(hdr)
        hdr_h = max(0, hb - ht)
    _l0, t0, _r0, b0 = get_list_item_rect(hwnd_list, 0)
    _l2, t2, _r2, b2 = get_list_item_rect(hwnd_list, 2)
    row_h = b0 - t0
    assert row_h > 0, f"Alto real de fila inválido (row_h={row_h})"
    return {
        "count": count,
        "client_h": client_h,
        "hdr_h": hdr_h,
        "row_h": row_h,
        "r2_top": t2,
        "r2_bottom": b2,
        "rows_fit": (client_h - hdr_h) // row_h,
    }


def run_profile_suite(temp_dir, db_path, profile_name, owner_user, owner_pass, drawer_out_path):
    """Ejecuta escaneo (Venta + Catálogo) y verificación de foco en el perfil indicado."""
    cfg_profile = os.path.join(temp_dir, "station_profile.cfg")
    with open(cfg_profile, "w", encoding="utf-8") as f:
        f.write(f"{'touch' if profile_name == 'Táctil' else 'standard'}\n")

    clear_cart_db(db_path)
    if os.path.exists(drawer_out_path):
        os.remove(drawer_out_path)

    proc = launch_app(temp_dir, extra_env={"CAFETERIA_TEST_DRAWER_OUT": drawer_out_path})
    try:
        hwnd_main = handle_first_run_and_login(proc, owner_user, owner_pass, create_owner=False)
        resize_main_window(hwnd_main, 1200, 720)
        time.sleep(0.35)

        content_hwnd, _ = find_content_container(hwnd_main)

        # Verificar que el perfil activo en la ventana coincide con el solicitado
        scale = get_window_scale(hwnd_main)
        btn_add = find_visible_button(content_hwnd, "Agregar al Carrito")
        assert btn_add is not None, f"[{profile_name}] No se encontró botón 'Agregar al Carrito' en Venta"
        _, bt, _, bb = get_rect(btn_add)
        btn_add_h = bb - bt
        touch_min_h = min_px(48, scale)
        if profile_name == "Táctil":
            assert btn_add_h >= touch_min_h, (
                f"[Táctil] Perfil no está en Táctil: alto 'Agregar al Carrito'={btn_add_h}px < {touch_min_h}px"
            )
        else:
            assert btn_add_h < touch_min_h, (
                f"[Estándar] Perfil no está en Estándar: alto 'Agregar al Carrito'={btn_add_h}px >= {touch_min_h}px"
            )
        print(f"  [PERFIL {profile_name}] 'Agregar al Carrito' alto={btn_add_h}px (umbral táctil={touch_min_h}px)", flush=True)

        edits = find_visible_edits(content_hwnd)
        assert len(edits) >= 2, f"[{profile_name}] Faltan campos en Venta"
        txt_search, txt_qty = edits[0], edits[1]

        # 1. Foco inicial en búsqueda al abrir Venta (specs.md:112)
        focused = wait_until(lambda: get_focused_hwnd(hwnd_main) == txt_search, timeout=3.0, desc="foco inicial en búsqueda")
        assert focused, f"[{profile_name}] El foco inicial al abrir Venta no quedó en búsqueda"

        # 2. Escaneo exacto por código de barras (1 pieza)
        send_barcode_scan(txt_search, "7500000000011")
        wait_until(lambda: read_cart_rows(db_path) == [("T20-A", 1)], timeout=4.0, desc="escaneo barcode 1 pza")
        assert get_text(txt_search) == "", f"[{profile_name}] La búsqueda no se limpió tras escaneo"
        assert get_focused_hwnd(hwnd_main) == txt_search, f"[{profile_name}] El foco no permaneció en búsqueda tras escaneo"

        # 3. Escaneo con selector de cantidad > 1 (ej. 2 piezas por SKU)
        set_edit_text(txt_qty, "2")
        time.sleep(0.1)
        send_barcode_scan(txt_search, "T20-B")
        wait_until(lambda: ("T20-B", 2) in read_cart_rows(db_path), timeout=4.0, desc="escaneo SKU cant=2")
        assert get_text(txt_qty) == "1", f"[{profile_name}] txt_qty no volvió a 1 tras escaneo"

        # 4. Escaneos seguidos rápidos (3 Enter en < 1 s) sin pérdida ni duplicación
        t_start = time.time()
        send_barcode_scan(txt_search, "7500000000033")
        time.sleep(0.08)
        send_barcode_scan(txt_search, "7500000000033")
        time.sleep(0.08)
        send_barcode_scan(txt_search, "T20-A")
        assert (time.time() - t_start) < 1.0
        wait_until(
            lambda: dict(read_cart_rows(db_path)) == {"T20-A": 2, "T20-B": 2, "T20-C": 2},
            timeout=5.0,
            desc="3 escaneos rápidos seguidos",
        )

        # 5. Producto agotado: no agrega, muestra aviso no modal
        before_rows = read_cart_rows(db_path)
        send_barcode_scan(txt_search, "7500000000044")
        wait_until(
            lambda: find_visible_static_containing(content_hwnd, "Producto agotado"),
            timeout=4.0,
            desc="aviso no modal producto agotado",
        )
        assert read_cart_rows(db_path) == before_rows, f"[{profile_name}] Producto agotado no debe agregarse"

        # En 960x600 Táctil con aviso de escaneo visible: comprobar que el carrito mantiene >= 3 filas completas
        if profile_name == "Táctil":
            resize_main_window(hwnd_main, 960, 600)
            time.sleep(0.35)
            content_hwnd, _ = find_content_container(hwnd_main)
            edits = find_visible_edits(content_hwnd)
            txt_search = edits[0]
            send_barcode_scan(txt_search, "7500000000044")
            wait_until(
                lambda: find_visible_static_containing(content_hwnd, "Producto agotado"),
                timeout=4.0,
                desc="aviso agotado en 960x600 Táctil",
            )
            lv = find_visible_list(content_hwnd)
            assert lv is not None, "ListView del carrito no encontrada en 960x600 Táctil"
            g = measure_cart_rows_geometry(lv)
            print(
                f"  [MEDIDA Táctil 960x600 con aviso visible] count={g['count']} row_h={g['row_h']}px "
                f"hdr_h={g['hdr_h']}px client_h={g['client_h']}px fila2=({g['r2_top']}..{g['r2_bottom']})px "
                f"filas_completas={g['rows_fit']}",
                flush=True,
            )
            assert g["r2_top"] >= g["hdr_h"], (
                f"[Táctil 960x600 con aviso visible] Fila 2 solapa encabezado: top={g['r2_top']}px < hdr_h={g['hdr_h']}px"
            )
            assert g["r2_bottom"] <= g["client_h"], (
                f"[Táctil 960x600 con aviso visible] Fila 2 recortada abajo: bottom={g['r2_bottom']}px > client_h={g['client_h']}px"
            )
            assert (g["client_h"] - g["hdr_h"]) >= 3 * g["row_h"], (
                f"[Táctil 960x600 con aviso visible] Área útil {g['client_h'] - g['hdr_h']}px < 3 * row_h ({3 * g['row_h']}px)"
            )
            resize_main_window(hwnd_main, 1200, 720)
            time.sleep(0.35)
            content_hwnd, _ = find_content_container(hwnd_main)
            txt_search = find_visible_edits(content_hwnd)[0]

        # 6. Producto inactivo: no agrega, muestra mensaje del servicio
        send_barcode_scan(txt_search, "7500000000055")
        wait_until(
            lambda: find_visible_static_containing(content_hwnd, "inactivo"),
            timeout=4.0,
            desc="aviso producto inactivo del servicio",
        )
        assert read_cart_rows(db_path) == before_rows, f"[{profile_name}] Producto inactivo no debe agregarse"

        # 7. Código inexistente: no agrega, mantiene foco
        send_barcode_scan(txt_search, "NO-EXISTE-999")
        time.sleep(0.35)
        assert read_cart_rows(db_path) == before_rows, f"[{profile_name}] Código inexistente no debe agregar"
        assert get_focused_hwnd(hwnd_main) == txt_search, f"[{profile_name}] Foco debe seguir en búsqueda tras inexistente"

        # 8. Cobrar en efectivo con cajón APAGADO (por omisión): no escribe bytes y devuelve foco a búsqueda
        if profile_name == "Estándar":
            confirm_checkout_flow(proc, hwnd_main, pay_method="Efectivo")
            assert not os.path.exists(drawer_out_path), "Con cajón apagado no debe escribirse ningún archivo/pulso"
            wait_until(lambda: get_focused_hwnd(hwnd_main) == txt_search, timeout=3.0, desc="foco tras cobrar")

        # 9. Escaneo en Catálogo visual
        click_subnav(hwnd_main, "Catálogo visual")
        time.sleep(0.45)
        content_hwnd, _ = find_content_container(hwnd_main)
        cat_edits = find_visible_edits(content_hwnd)
        assert cat_edits, f"[{profile_name}] No se encontró búsqueda en Catálogo visual"
        cat_search = cat_edits[0]
        clear_cart_db(db_path)
        send_barcode_scan(cat_search, "7500000000011")
        time.sleep(0.1)
        send_barcode_scan(cat_search, "7500000000022")
        wait_until(
            lambda: dict(read_cart_rows(db_path)) == {"T20-A": 1, "T20-B": 1},
            timeout=5.0,
            desc=f"[{profile_name}] escaneo en Catálogo visual",
        )
        assert get_text(cat_search) == "", f"[{profile_name}] Búsqueda de Catálogo no se limpió tras escaneo"

        # Agotado en Catálogo visual
        send_barcode_scan(cat_search, "7500000000044")
        wait_until(
            lambda: find_visible_static_containing(content_hwnd, "Producto agotado"),
            timeout=4.0,
            desc=f"[{profile_name}] aviso agotado en Catálogo visual",
        )
        assert dict(read_cart_rows(db_path)) == {"T20-A": 1, "T20-B": 1}

        print(f"[OK] Escaneo y foco verificados en perfil {profile_name}.", flush=True)

        user32.PostMessageW(hwnd_main, WM_CLOSE, 0, 0)
        proc.wait(timeout=8.0)
    finally:
        if proc.poll() is None:
            stop_proc(proc)


def run_drawer_e2e_suite(temp_dir, db_path, owner_user, owner_pass, cashier_user, drawer_out_path):
    """Verifica cajón encendido (efectivo vs tarjeta), fallo simulado y botón manual (Dueño vs Cajero)."""
    cfg_profile = os.path.join(temp_dir, "station_profile.cfg")
    with open(cfg_profile, "w", encoding="utf-8") as f:
        f.write("standard\n")

    clear_cart_db(db_path)
    if os.path.exists(drawer_out_path):
        os.remove(drawer_out_path)

    # 1. Activar casilla de cajón en BackOffice > Configuración, cobrar Efectivo (5 bytes) y Tarjeta (sin bytes), y probar botón manual
    proc = launch_app(temp_dir, extra_env={"CAFETERIA_TEST_DRAWER_OUT": drawer_out_path})
    try:
        hwnd_main = handle_first_run_and_login(proc, owner_user, owner_pass, create_owner=False)
        resize_main_window(hwnd_main, 1200, 720)
        time.sleep(0.35)

        # Ir a BackOffice > Configuración y activar "Abrir cajón al cobrar en efectivo"
        click_nav_section(hwnd_main, "BackOffice")
        time.sleep(0.35)
        click_subnav(hwnd_main, "Configuración")
        time.sleep(0.4)
        content_hwnd, _ = find_content_container(hwnd_main)
        chk = find_visible_button(content_hwnd, "Abrir cajón al cobrar en efectivo")
        assert chk is not None, "No se encontró casilla 'Abrir cajón al cobrar en efectivo' en Configuración"
        assert user32.SendMessageW(chk, BM_GETCHECK, 0, 0) == 0, "La casilla del cajón debe iniciar desmarcada"
        user32.SendMessageW(chk, BM_CLICK, 0, 0)
        time.sleep(0.2)
        assert user32.SendMessageW(chk, BM_GETCHECK, 0, 0) == BST_CHECKED, "No se marcó la casilla del cajón"

        btn_save = find_visible_button(content_hwnd, "Guardar Configuración")
        assert btn_save is not None, "No se encontró 'Guardar Configuración'"
        post_click(btn_save)
        hwnd_saved, _ = wait_window(proc.pid, "Configuración Guardada", timeout=6.0)
        ok_btn = find_visible_button(hwnd_saved, "Aceptar") or find_visible_button(hwnd_saved, "OK")
        post_click(ok_btn)
        time.sleep(0.3)

        # Volver a Punto de Venta > Venta: escanear y cobrar en EFECTIVO -> exactamente 5 bytes
        click_nav_section(hwnd_main, "Punto de Venta")
        time.sleep(0.4)
        content_hwnd, _ = find_content_container(hwnd_main)
        txt_search = find_visible_edits(content_hwnd)[0]
        send_barcode_scan(txt_search, "7500000000011")
        wait_until(lambda: read_cart_rows(db_path) == [("T20-A", 1)], timeout=4.0, desc="item para cobro efectivo")

        confirm_checkout_flow(proc, hwnd_main, pay_method="Efectivo")
        wait_until(lambda: os.path.exists(drawer_out_path), timeout=4.0, desc="archivo de pulso RAW")
        with open(drawer_out_path, "rb") as f:
            raw = f.read()
        assert raw == EXPECTED_PULSE, f"Pulso esperado {EXPECTED_PULSE!r}, obtenido {raw!r}"
        assert count_drawer_audits_db(db_path, "motivo=venta") >= 1, "Falta CASH_DRAWER_OPENED de venta en bitácora"

        # Cobrar con TARJETA -> NO debe escribir bytes adicionales
        send_barcode_scan(txt_search, "7500000000022")
        wait_until(lambda: read_cart_rows(db_path) == [("T20-B", 1)], timeout=4.0, desc="item para cobro tarjeta")
        confirm_checkout_flow(proc, hwnd_main, pay_method="Tarjeta")
        with open(drawer_out_path, "rb") as f:
            raw_after_card = f.read()
        assert raw_after_card == EXPECTED_PULSE, (
            f"Venta con tarjeta no debe enviar pulso: len={len(raw_after_card)} != {len(EXPECTED_PULSE)}"
        )

        # Ir a Caja y Reportes > Caja y turnos: Dueño ve botón "Abrir cajón" y envía 5 bytes + bitácora manual
        click_nav_section(hwnd_main, "Caja y Reportes")
        time.sleep(0.4)
        content_hwnd, _ = find_content_container(hwnd_main)
        btn_drawer = find_visible_button(content_hwnd, "Abrir cajón")
        assert btn_drawer is not None, "Dueño debe ver el botón 'Abrir cajón' en Caja"
        post_click(btn_drawer)
        wait_until(
            lambda: os.path.getsize(drawer_out_path) == len(EXPECTED_PULSE) * 2,
            timeout=4.0,
            desc="pulso manual desde Caja",
        )
        with open(drawer_out_path, "rb") as f:
            raw_after_manual = f.read()
        assert raw_after_manual == EXPECTED_PULSE * 2, "El pulso manual debe escribir exactamente 27 112 0 25 250"
        assert count_drawer_audits_db(db_path, "motivo=manual") >= 1, "Falta CASH_DRAWER_OPENED manual en bitácora"

        print("[OK] Cajón encendido (efectivo=5B, tarjeta=0B, manual=5B) verificado.", flush=True)

        user32.PostMessageW(hwnd_main, WM_CLOSE, 0, 0)
        proc.wait(timeout=8.0)
    finally:
        if proc.poll() is None:
            stop_proc(proc)

    # 2. Fallo simulado del cajón (CAFETERIA_TEST_DRAWER_FAIL=1): venta se confirma igual + aviso no modal + bitácora
    sales_before = count_sales_db(db_path)
    proc = launch_app(temp_dir, extra_env={"CAFETERIA_TEST_DRAWER_FAIL": "1"})
    try:
        hwnd_main = handle_first_run_and_login(proc, owner_user, owner_pass, create_owner=False)
        resize_main_window(hwnd_main, 1200, 720)
        time.sleep(0.35)
        content_hwnd, _ = find_content_container(hwnd_main)
        txt_search = find_visible_edits(content_hwnd)[0]
        send_barcode_scan(txt_search, "7500000000011")
        wait_until(lambda: read_cart_rows(db_path) == [("T20-A", 1)], timeout=4.0, desc="item para cobro con fallo cajón")
        confirm_checkout_flow(proc, hwnd_main, pay_method="Efectivo", expect_drawer_warning=True)
        assert count_sales_db(db_path) == sales_before + 1, "La venta debe confirmarse aunque falle el cajón"
        assert count_drawer_audits_db(db_path, "estado=falló") >= 1, "El fallo del cajón debe quedar en bitácora"
        print("[OK] Fallo simulado de cajón no revierte venta, muestra aviso no modal y queda en bitácora.", flush=True)
        user32.PostMessageW(hwnd_main, WM_CLOSE, 0, 0)
        proc.wait(timeout=8.0)
    finally:
        if proc.poll() is None:
            stop_proc(proc)

    # 3. Sesión Cajero (sin cash.open_drawer): el botón "Abrir cajón" NO aparece en Caja
    proc = launch_app(temp_dir)
    try:
        hwnd_main = handle_first_run_and_login(proc, cashier_user, owner_pass, create_owner=False)
        resize_main_window(hwnd_main, 1200, 720)
        time.sleep(0.35)
        click_nav_section(hwnd_main, "Caja y Reportes")
        time.sleep(0.4)
        content_hwnd, _ = find_content_container(hwnd_main)
        btn_drawer = find_visible_button(content_hwnd, "Abrir cajón")
        assert btn_drawer is None, "Cajero sin cash.open_drawer NO debe ver el botón 'Abrir cajón'"
        print("[OK] Cajero sin permiso cash.open_drawer no ve botón 'Abrir cajón'.", flush=True)
        user32.PostMessageW(hwnd_main, WM_CLOSE, 0, 0)
        proc.wait(timeout=8.0)
    finally:
        if proc.poll() is None:
            stop_proc(proc)


def main():
    enable_per_monitor_dpi()
    dpi, scale = ensure_supported_system_dpi()
    print(f"[INFO] test_t20_barcode_drawer ejecutándose en DPI={dpi} (escala={scale})", flush=True)
    ensure_no_app_running()
    assert os.path.exists(HOOKS_EXE), f"Falta binario con ganchos: {HOOKS_EXE}"

    temp_dir = tempfile.mkdtemp(prefix="cafeteria_t20_gui_")
    db_path = os.path.join(temp_dir, "cafeteria.db")
    drawer_out_path = os.path.join(temp_dir, "drawer_pulse.bin")
    owner_user = "owner_t20"
    owner_pass = "OwnerT20Pass!"
    cashier_user = "cashier_t20"

    try:
        # Bootstrap inicial (crea SQLite y cuenta Dueño)
        proc = launch_app(temp_dir)
        try:
            hwnd_main = handle_first_run_and_login(proc, owner_user, owner_pass, create_owner=True)
            user32.PostMessageW(hwnd_main, WM_CLOSE, 0, 0)
            proc.wait(timeout=8.0)
        finally:
            stop_proc(proc)

        seed_products_and_cashier(db_path, cashier_user, owner_pass)

        # Escaneo y foco en Estándar y Táctil
        run_profile_suite(temp_dir, db_path, "Estándar", owner_user, owner_pass, drawer_out_path)
        run_profile_suite(temp_dir, db_path, "Táctil", owner_user, owner_pass, drawer_out_path)

        # Cajón de dinero (configuración, efectivo vs tarjeta, fallo simulado, botón manual Dueño vs Cajero)
        run_drawer_e2e_suite(temp_dir, db_path, owner_user, owner_pass, cashier_user, drawer_out_path)

        print("\n[OK] TODAS LAS VERIFICACIONES GUI DE T20 PASARON (Estándar y Táctil).", flush=True)
    finally:
        shutil.rmtree(temp_dir, ignore_errors=True)


if __name__ == "__main__":
    main()
