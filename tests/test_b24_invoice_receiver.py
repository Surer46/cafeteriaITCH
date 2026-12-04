#!/usr/bin/env python3
"""
test_b24_invoice_receiver.py - Prueba GUI del bloque B24: datos del cliente que pide la factura (receptor).

Ejecutable real, SQLite aislado (CAFETERIA_DATA_DIR), CAFETERIA_UPDATE_CHECK=0, en Release y Debug y en los perfiles
Estándar y Táctil. Verifica, desde Historial de tickets > «Datos para facturar» de una venta:
 1. Sin datos: «Cliente: sin datos»; «Datos del cliente...» abre el diálogo sin «Quitar datos».
 2. Un dato incompleto y un correo mal escrito muestran el motivo sin cerrar ni guardar; corregidos, se guardan, la vista
    previa muestra el bloque «Cliente» y la bitácora no lleva los datos.
 3. Un nombre largo se recorta con puntos suspensivos sin mover ni encoger «Datos del cliente...».
 4. CSV y JSON llevan el receptor; el comprobante a imprimir también.
 5. Los seis estados (pantalla completa, 1200x720 y 960x600): los dos diálogos caben, sin barra horizontal, texto
    cortado ni controles encimados, con botones de al menos 48 (Táctil) o 34 lógicos.
 6. «Quitar datos» pide confirmación; al quitar, la exportación vuelve a salir sin receptor.
 7. El Cajero captura y corrige, pero no ve «Quitar datos».
Las capturas quedan en qa_visual/b24/ (o en B24_QA_DIR). No se imprime nada real.
"""

import ctypes
from ctypes import wintypes
import json
import os
import sqlite3
import subprocess
import sys
import tempfile
import time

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
    ensure_supported_system_dpi,
    ensure_no_app_running,
    format_dpi_info,
    get_rect,
    set_client_logical_size,
    find_windows_by_pid,
    wait_for_window,
    enum_children,
    set_edit_text,
    click_button,
    post_click_button,
    get_text,
    measure_text_extent,
    get_window_scale,
    min_px,
    assert_window_has_icons,
)
from fullscreen_layout_lib import (
    select_list_row,
    capture_window_img,
    detect_clipped_static_texts,
    GWL_STYLE as LIB_GWL_STYLE,
    WS_CAPTION,
)
from test_t18_visual_catalog import (
    visible,
    find_button,
    buttons_list,
    db_one,
    db_rows,
    wait_messagebox_and_read,
    login_window,
    set_profile_touch,
    get_edit_text,
)
import test_b21_manual_discount as b21
import test_b22_taxes_invoice_data as b22
from test_b19_shopping_list import login, close_proc, make_env

QA_DIR = os.environ.get("B24_QA_DIR") or os.path.join(REPO_ROOT, "qa_visual", "b24")
b21.QA_DIR = QA_DIR

OWNER_USER, OWNER_PASS = "dueno_b24", "ClaveB24!2026"
CASHIER_USER = "cajero_b24"
DATA_TITLE = "Datos para facturar"
CLIENT_TITLE = "Datos del cliente"
CLIENT_BUTTON = "Datos del cliente..."
LONG_NAME = "Comercializadora y Distribuidora La Peña & Hijos del Norte de Chihuahua, Sociedad Anónima de Capital Variable"
# identificador (nombre), identificador, razón social, código postal, régimen, uso, correo
CLIENT = ["RFC", "PEPJ800101AB1", LONG_NAME, "31000", "601 General", "Gastos en general", "facturas@peña.com.mx"]
SS_ELLIPSISMASK = 0x0000C000


def make_cashier(db_path):
    con = sqlite3.connect(db_path, timeout=10)
    try:
        con.execute("INSERT INTO users (id, username, display_name, email, password_hash, role_id, is_active, created_at) "
                    "SELECT 'user-b24-c', ?, 'Cajero B24', 'c@b24.local', password_hash, 'role-cashier', 1, created_at "
                    "FROM users WHERE username = ?", (CASHIER_USER, OWNER_USER))
        con.commit()
    finally:
        con.close()


def open_history(pid, hwnd):
    b22.goto(hwnd, "Punto de Venta", "Venta")
    more = next(h for (h, c, t) in visible(hwnd) if c.lower() == "button" and "Más acciones" in b22.norm(t))
    user32.SetForegroundWindow(hwnd)
    time.sleep(0.2)
    post_click_button(more)
    menu = 0
    for _ in range(40):
        menu = user32.FindWindowW("#32768", None)
        if menu and user32.IsWindowVisible(menu):
            break
        time.sleep(0.05)
    assert menu, "No se abrió «Más acciones»"
    time.sleep(0.3)
    for vk in (0x28, 0x0D):   # primera opción: historial
        user32.PostMessageW(menu, 0x0100, vk, 0)
        time.sleep(0.05)
        user32.PostMessageW(menu, 0x0101, vk, 0)
        time.sleep(0.25)
    history, _ = wait_for_window(pid, "Historial de Tickets", timeout=8.0)
    time.sleep(0.5)
    return history


def open_data(pid, hwnd):
    """Historial, primera venta, «Datos para facturar». Devuelve (historial, diálogo, folio)."""
    history = open_history(pid, hwnd)
    select_list_row(b22.lists_of(history)[0], 0, settle=0.4)
    post_click_button(find_button(history, DATA_TITLE))
    data = b22.dialog(pid, DATA_TITLE)
    folio = next(t for (_h, c, t) in visible(data) if c.lower() == "static" and t.startswith("Venta ")).split(" ", 1)[1]
    return history, data, folio


def close_data(pid, history, data):
    click_button(find_button(data, "Cerrar"))
    b22.closed(pid, DATA_TITLE)
    user32.PostMessageW(history, WM_CLOSE, 0, 0)
    b22.closed(pid, "Historial de Tickets")


def open_client(pid, data):
    post_click_button(find_button(data, CLIENT_BUTTON))
    client = b22.dialog(pid, CLIENT_TITLE)
    assert_window_has_icons(client, CLIENT_TITLE)
    return client


def preview_of(data):
    return get_edit_text(b22.edits_in_order(data)[0]).replace("\r\n", "\n")


def client_label(data):
    items = [h for (h, c, t) in visible(data) if c.lower() == "static" and t.startswith("Cliente: ")]
    assert len(items) == 1, f"Debe haber una línea «Cliente: », hay {len(items)}"
    return items[0]


def fill(client, values):
    edits = b22.edits_in_order(client)
    assert len(edits) == 7, f"El diálogo del cliente tiene 7 campos, hay {len(edits)}"
    for h, value in zip(edits, values):
        set_edit_text(h, value)
    time.sleep(0.2)
    return edits


def work_area(hwnd):
    class MONITORINFO(ctypes.Structure):
        _fields_ = [("cbSize", wintypes.DWORD), ("rcMonitor", wintypes.RECT), ("rcWork", wintypes.RECT), ("dwFlags", wintypes.DWORD)]
    info = MONITORINFO()
    info.cbSize = ctypes.sizeof(info)
    monitor = user32.MonitorFromWindow(hwnd, 2)
    assert user32.GetMonitorInfoW(monitor, ctypes.byref(info))
    m = info.rcMonitor
    return (m.left, m.top, m.right, m.bottom)


def overlap(a, b):
    return a[0] < b[2] and b[0] < a[2] and a[1] < b[3] and b[1] < a[3]


def measure_dialog(hwnd, touch, name, shot):
    """Cabe en pantalla y en 960x600 lógicos; sin barra horizontal, texto cortado ni controles encimados; botones altos."""
    scale = get_window_scale(hwnd) or 1.0
    left, top, right, bottom = get_rect(hwnd)
    screen = work_area(hwnd)
    assert left >= screen[0] and top >= screen[1] and right <= screen[2] and bottom <= screen[3], f"{name}: fuera de la pantalla"
    # B29a: en Táctil las unidades lógicas de la app llevan el factor Táctil (1,25 al 100 %, 1 al 125 %).
    unit = scale * (touch_factor(scale) if touch else 1.0)
    wl, hl = (right - left) / unit, (bottom - top) / unit
    assert wl <= 960 and hl <= 600, f"{name} mide {wl:.0f}x{hl:.0f} lógicos (> 960x600)"
    need = min_px(48 if touch else 34, scale)
    boxes = []
    for (h, c, t) in enum_children(hwnd):
        if not user32.IsWindowVisible(h):
            continue
        assert (user32.GetWindowLongW(h, GWL_STYLE) & WS_HSCROLL) == 0, f"{name}: barra horizontal ({c})"
        kind = c.lower()
        if kind not in ("button", "static", "edit"):
            continue
        # un campo de una línea va dentro de su marco; se compara el marco
        box = user32.GetParent(h) if kind == "edit" and user32.GetParent(h) != hwnd else h
        r = get_rect(box)
        assert r[0] >= left and r[1] >= top and r[2] <= right and r[3] <= bottom, f"{name}: «{t}» fuera del diálogo: {r}"
        if kind == "button":
            assert r[3] - r[1] >= need, f"{name}: botón «{t}» de {r[3] - r[1]}px < {need}px"
            needed = measure_text_extent(h, t.replace("&&", "&"))[0]
            assert r[2] - r[0] >= needed, f"{name}: «{t}» no cabe en {r[2] - r[0]}px ({needed}px)"
        if kind == "static" and not t.strip():
            continue
        boxes.append((f"{kind} «{t[:30]}»", r))
    for i, (n1, a) in enumerate(boxes):
        for n2, b in boxes[i + 1:]:
            assert not overlap(a, b), f"{name}: {n1} {a} se encima con {n2} {b}"
    clipped = detect_clipped_static_texts(hwnd)
    if clipped not in (None, "", "-", []):
        # solo la línea del cliente puede ser más larga que su sitio: se recorta con puntos suspensivos
        others = [part for part in clipped.split("; ") if not part.startswith('"Cliente: ')]
        assert not others, f"Texto cortado en {name}: {others}"
    os.makedirs(QA_DIR, exist_ok=True)
    capture_window_img(hwnd, os.path.join(QA_DIR, shot))
    return wl, hl


def assert_ellipsis(data, name):
    """La línea del cliente es de un solo renglón, termina antes del botón y marca lo que no cabe."""
    label, button = client_label(data), find_button(data, CLIENT_BUTTON)
    lr, br = get_rect(label), get_rect(button)
    text = get_text(label)
    needed, line_h = measure_text_extent(label, text.replace("&&", "&"))
    assert lr[2] <= br[0], f"{name}: la línea del cliente {lr} alcanza al botón {br}"
    assert lr[3] - lr[1] < 2 * line_h, f"{name}: la línea del cliente ocupa más de un renglón ({lr[3] - lr[1]}px)"
    assert needed > lr[2] - lr[0], f"{name}: el nombre de prueba debía no caber ({needed}px en {lr[2] - lr[0]}px)"
    style = user32.GetWindowLongW(label, GWL_STYLE)
    assert (style & SS_ELLIPSISMASK) or "..." in text or "…" in text, f"{name}: sin puntos suspensivos: {style:#x} {text!r}"


def measure_state(pid, hwnd, touch, tag, state):
    prof = "Táctil" if touch else "Estándar"
    history, data, _folio = open_data(pid, hwnd)
    dw, dh = measure_dialog(data, touch, f"{DATA_TITLE} {prof} {state}", f"{tag}_{state.replace(' ', '_')}_datos.png")
    assert_ellipsis(data, f"{prof} {state}")
    preview = get_rect(b22.edits_in_order(data)[0])
    scale = get_window_scale(data) or 1.0
    preview_h = (preview[3] - preview[1]) / scale
    assert preview_h >= 150, f"{prof} {state}: vista previa de {preview_h:.0f} lógicos"
    button = get_rect(find_button(data, CLIENT_BUTTON))
    client = open_client(pid, data)
    assert buttons_list(client, "Quitar datos"), f"{prof} {state}: el Dueño ve «Quitar datos»"
    cw, ch = measure_dialog(client, touch, f"{CLIENT_TITLE} {prof} {state}", f"{tag}_{state.replace(' ', '_')}_cliente.png")
    print(f"  [MEDIDA] {prof} {state}: datos {dw:.0f}x{dh:.0f} (vista previa {preview_h:.0f}, botón del cliente "
          f"{(button[2] - button[0]) / scale:.0f}x{(button[3] - button[1]) / scale:.0f}); cliente {cw:.0f}x{ch:.0f} lógicos", flush=True)
    click_button(find_button(client, "Cancelar"))
    b22.closed(pid, CLIENT_TITLE)
    close_data(pid, history, data)


def capture(pid, hwnd, db_path, data_dir, touch, tag):
    prof = "Táctil" if touch else "Estándar"
    set_client_logical_size(hwnd, 960, 600, x_log=16, y_log=16)
    time.sleep(0.5)
    history, data, folio = open_data(pid, hwnd)
    assert get_text(client_label(data)) == "Cliente: sin datos"
    assert "Cliente:" not in preview_of(data).replace("Cliente: sin datos", "")
    empty_button = get_rect(find_button(data, CLIENT_BUTTON))
    b21.assert_dialog_ok(data, f"{DATA_TITLE} sin cliente {prof}", f"{tag}_sin_cliente.png")
    client = open_client(pid, data)
    assert not buttons_list(client, "Quitar datos"), "Sin datos no hay «Quitar datos»"
    b21.assert_dialog_ok(client, f"{CLIENT_TITLE} vacío {prof}", f"{tag}_cliente_vacio.png")
    # incompleto
    fill(client, ["RFC", "", "", "", "", "", ""])
    click_button(find_button(client, "Guardar"))
    time.sleep(0.4)
    assert "público en general" in b22.all_text(client), b22.all_text(client)
    measure_dialog(client, touch, f"{CLIENT_TITLE} con aviso {prof}", f"{tag}_cliente_aviso.png")
    # correo mal escrito
    fill(client, CLIENT[:6] + ["facturas@peña"])
    click_button(find_button(client, "Guardar"))
    time.sleep(0.4)
    assert "El correo no es válido" in b22.all_text(client), b22.all_text(client)
    assert db_one(db_path, "SELECT COUNT(*) FROM sale_invoice_receivers") == 0
    fill(client, CLIENT)
    click_button(find_button(client, "Guardar"))
    b22.closed(pid, CLIENT_TITLE)
    time.sleep(0.4)
    saved = db_rows(db_path, "SELECT r.tax_id_label, r.tax_id, r.legal_name, r.postal_code, r.tax_regime, r.invoice_use, r.email "
                             "FROM sale_invoice_receivers r JOIN sales s ON s.id = r.sale_id WHERE s.folio = ?", (folio,))
    assert [list(r) for r in saved] == [CLIENT], saved
    assert "Datos del cliente guardados." in b22.all_text(data), b22.all_text(data)
    assert get_text(client_label(data)).replace("&&", "&").startswith("Cliente: Comercializadora"), get_text(client_label(data))
    assert get_rect(find_button(data, CLIENT_BUTTON)) == empty_button, "El nombre largo no mueve ni encoge el botón"
    assert_ellipsis(data, f"{prof} 960x600")
    flat = " ".join(preview_of(data).split())
    for text in ("Cliente:", "RFC: PEPJ800101AB1", "Código postal: 31000", "Uso: Gastos en general", "facturas@peña.com.mx",
                 "no es una factura"):
        assert text in flat, f"Vista previa sin «{text}»:\n{preview_of(data)}"
    events = db_rows(db_path, "SELECT details FROM audit_events WHERE event_type = 'INVOICE_RECEIVER_SET'")
    assert [e[0] for e in events] == [f"Datos del cliente para facturar capturados en la venta {folio}"], events
    # volver a abrir: los datos están
    client = open_client(pid, data)
    assert [get_edit_text(h) for h in b22.edits_in_order(client)] == CLIENT
    assert buttons_list(client, "Quitar datos"), "El Dueño puede quitarlos"
    click_button(find_button(client, "Cancelar"))
    b22.closed(pid, CLIENT_TITLE)
    # exportar
    json_path = os.path.join(data_dir, f"con_{tag}.json")
    csv_path = os.path.join(data_dir, f"con_{tag}.csv")
    b22.save_with_native_dialog(pid, data, "Guardar JSON...", json_path)
    sale = json.loads(open(json_path, encoding="utf-8").read())["ventas"][0]
    assert sale["receptor"] == {"identificador_nombre": CLIENT[0], "identificador": CLIENT[1], "razon_social": CLIENT[2],
                                "regimen": CLIENT[4], "codigo_postal": CLIENT[3], "uso": CLIENT[5], "correo": CLIENT[6]}, sale
    b22.save_with_native_dialog(pid, data, "Guardar CSV...", csv_path)
    text = open(csv_path, "rb").read().decode("utf-8-sig")
    assert text.splitlines()[0].endswith("Receptor: uso,Receptor: correo") and text.count("PEPJ800101AB1") == len(text.splitlines()) - 2, text
    # el comprobante a imprimir
    post_click_button(find_button(data, "Imprimir"))
    printing = b22.dialog(pid, "Datos para facturar — Cafetería ITCH II")
    printed = " ".join(" ".join(get_edit_text(h) for (h, c, _t) in enum_children(printing) if c.lower() == "edit").split())
    assert "Cliente:" in printed and "RFC: PEPJ800101AB1" in printed, printed
    click_button(next(h for (h, c, t) in visible(printing) if c.lower() == "button" and "Ahora no" in t))
    b22.closed(pid, "Datos para facturar — Cafetería ITCH II")
    close_data(pid, history, data)
    print(f"  [OK] {prof}: capturado, exportado y en el comprobante de la venta {folio}", flush=True)
    return folio


def remove(pid, hwnd, db_path, data_dir, folio, tag):
    history, data, shown = open_data(pid, hwnd)
    assert shown == folio
    client = open_client(pid, data)
    for answer, left in (("Cancelar", 1), ("Quitar", 0)):
        post_click_button(find_button(client, "Quitar datos"))
        ask = b22.dialog(pid, "Quitar datos del cliente")
        click_button(next(h for (h, c, t) in enum_children(ask) if c.lower() == "button" and t.replace("&", "") == answer))
        b22.closed(pid, "Quitar datos del cliente")
        time.sleep(0.4)
        assert db_one(db_path, "SELECT COUNT(*) FROM sale_invoice_receivers") == left, f"Tras «{answer}»"
    b22.closed(pid, CLIENT_TITLE)
    time.sleep(0.4)
    assert get_text(client_label(data)) == "Cliente: sin datos"
    assert "Datos del cliente quitados." in b22.all_text(data), b22.all_text(data)
    assert "PEPJ800101AB1" not in preview_of(data)
    json_path = os.path.join(data_dir, f"sin_{tag}.json")
    b22.save_with_native_dialog(pid, data, "Guardar JSON...", json_path)
    assert "receptor" not in open(json_path, encoding="utf-8").read()
    details = db_one(db_path, "SELECT details FROM audit_events WHERE event_type = 'INVOICE_RECEIVER_DELETED'")
    assert details == f"Datos del cliente para facturar borrados de la venta {folio}", details
    assert db_one(db_path, "SELECT COUNT(*) FROM audit_events WHERE details LIKE '%PEPJ800101AB1%' OR details LIKE '%facturas@%'") == 0
    close_data(pid, history, data)
    print("  [OK] Quitar pide confirmación y la exportación vuelve a salir sin receptor", flush=True)


def cashier(pid, hwnd, db_path):
    history, data, folio = open_data(pid, hwnd)
    for name in ("Primero", "Corregido"):
        client = open_client(pid, data)
        assert not buttons_list(client, "Quitar datos"), "El Cajero no ve «Quitar datos»"
        fill(client, ["NIF", "X1234567L", name, "", "", "", ""])
        click_button(find_button(client, "Guardar"))
        b22.closed(pid, CLIENT_TITLE)
        time.sleep(0.4)
        assert db_one(db_path, "SELECT legal_name FROM sale_invoice_receivers") == name
        assert get_text(client_label(data)) == f"Cliente: {name}"
    client = open_client(pid, data)
    assert not buttons_list(client, "Quitar datos"), "Con datos, el Cajero sigue sin «Quitar datos»"
    click_button(find_button(client, "Cancelar"))
    b22.closed(pid, CLIENT_TITLE)
    close_data(pid, history, data)
    print(f"  [OK] El Cajero captura y corrige en {folio}, sin «Quitar datos»", flush=True)


def run_profile(label, exe_path, touch):
    prof = "Táctil" if touch else "Estándar"
    tag = f"{label.lower()}_{'tactil' if touch else 'estandar'}"
    cfg = "touch" if touch else "standard"
    print(f"\n=== B24 en {label}, perfil {prof} ===", flush=True)
    assert os.path.exists(exe_path), f"No existe ejecutable: {exe_path}"
    work_dir = os.path.dirname(exe_path)
    with tempfile.TemporaryDirectory(prefix=f"cafeteria_b24_{tag}_", ignore_cleanup_errors=True) as data_dir:
        db_path = os.path.join(data_dir, "cafeteria.db")
        env = make_env(data_dir, work_dir)
        p1 = subprocess.Popen([exe_path], cwd=work_dir, env=env)
        try:
            hwnd_init, _ = wait_for_window(p1.pid, "Primer Inicio", timeout=12.0)
            for h, text in zip(b21.sorted_edits(hwnd_init), ["Dueno B24", OWNER_USER, "dueno@b24.local", OWNER_PASS, OWNER_PASS]):
                set_edit_text(h, text)
            click_button(next(h for (h, c, _t) in visible(hwnd_init) if c.lower() == "button"))
            hwnd_m1, _ = wait_for_window(p1.pid, "Cafetería ITCH II", exclude=("Primer Inicio",), timeout=15.0)
            user32.PostMessageW(hwnd_m1, WM_CLOSE, 0, 0)
            p1.wait(timeout=8)
        finally:
            if p1.poll() is None:
                p1.terminate()
        b22.seed(db_path, time.strftime("%Y-%m-%d %H:%M:%S"))
        make_cashier(db_path)
        with open(os.path.join(data_dir, "station_printer.cfg"), "w", encoding="utf-8") as f:
            f.write("\n".join(("profile=80mm", "nominal_width_mm=80", "characters_per_line=42",
                               "printer_name=Impresora B24 inexistente", "")))

        proc, hwnd = login_window(exe_path, work_dir, env, OWNER_USER, OWNER_PASS)
        try:
            set_profile_touch(hwnd, touch)
            set_client_logical_size(hwnd, 1200, 720, x_log=16, y_log=16)
            time.sleep(0.4)
            b22.goto(hwnd, "Caja y Reportes", "Caja y turnos")
            set_edit_text(b21.sorted_edits(hwnd)[0], "500.00")
            post_click_button(next(h for (h, c, t) in visible(hwnd) if c.lower() == "button" and "Abrir Turno de Caja" in t))
            wait_messagebox_and_read(proc.pid, "Turno Abierto", "Aceptar")
            b22.sell(proc.pid, hwnd, ["Café B22"], "Efectivo")
            b22.sell(proc.pid, hwnd, ["Pan B22"], "Efectivo")
            folio = capture(proc.pid, hwnd, db_path, data_dir, touch, tag)
            for size in ((1200, 720), (960, 600)):
                set_client_logical_size(hwnd, size[0], size[1], x_log=16, y_log=16)
                time.sleep(0.6)
                measure_state(proc.pid, hwnd, touch, tag, f"{size[0]}x{size[1]}")
        finally:
            close_proc(proc, hwnd)

        with open(os.path.join(data_dir, "station_profile.cfg"), "w", encoding="utf-8") as f:
            f.write(f"{cfg}\n")
        with open(os.path.join(data_dir, "station_fullscreen.cfg"), "w", encoding="utf-8") as f:
            f.write("fullscreen\n")
        proc, hwnd = login(exe_path, work_dir, env, OWNER_USER, OWNER_PASS, size=None)
        try:
            assert (user32.GetWindowLongW(hwnd, LIB_GWL_STYLE) & WS_CAPTION) == 0, "No arrancó en pantalla completa"
            measure_state(proc.pid, hwnd, touch, tag, "pantalla completa")
        finally:
            close_proc(proc, hwnd)

        with open(os.path.join(data_dir, "station_fullscreen.cfg"), "w", encoding="utf-8") as f:
            f.write("windowed\n")
        proc, hwnd = login_window(exe_path, work_dir, env, OWNER_USER, OWNER_PASS)
        try:
            set_profile_touch(hwnd, touch)
            time.sleep(0.4)
            remove(proc.pid, hwnd, db_path, data_dir, folio, tag)
        finally:
            close_proc(proc, hwnd)

        proc, hwnd = login_window(exe_path, work_dir, env, CASHIER_USER, OWNER_PASS)
        try:
            set_profile_touch(hwnd, touch)
            time.sleep(0.4)
            cashier(proc.pid, hwnd, db_path)
        finally:
            close_proc(proc, hwnd)


def main():
    dpi, _scale = ensure_supported_system_dpi()
    print(f"Sistema verificado con {format_dpi_info(dpi)}", flush=True)
    ensure_no_app_running()
    for label, exe in (("Release", RELEASE_EXE), ("Debug", DEBUG_EXE)):
        for touch in (False, True):
            ensure_no_app_running()
            run_profile(label, exe, touch)
        if "--release-only" in sys.argv:
            print("\n[EXITO] Prueba B24 superada en Release (sin Debug por --release-only).", flush=True)
            return
    print("\n[EXITO TOTAL] Prueba B24 superada en Release y Debug.", flush=True)


if __name__ == "__main__":
    main()
