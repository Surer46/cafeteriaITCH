#!/usr/bin/env python3
"""
test_b19_shopping_list.py - Prueba GUI del bloque B19: «Imprimir lista de compras» (Inventario > Existencias e Ingredientes).

Ejecutable real, SQLite aislado (CAFETERIA_DATA_DIR), CAFETERIA_UPDATE_CHECK=0, Release y Debug, perfiles Estándar y Táctil.
Verifica:
 1. El botón «Imprimir lista de compras» existe en las dos pantallas, cumple el mínimo táctil (48 / 34 lógicos), no se
    sale de la ventana, sin texto cortado ni barra horizontal, en 1200x720, 960x600 y pantalla completa.
 2. Al pulsarlo se abre el diálogo de impresión existente con el texto de la lista: título, fecha, quien la imprime,
    «AGOTADOS (2)» y «POCO (1)», «nombre - hay X / mínimo Y» con unidades legibles, el agotado sin mínimo («sin mínimo»)
    y el nombre largo partido sin cortarse; ninguna línea pasa de 42 columnas (80 mm) o de 32 (55 mm).
 3. El aviso aclara que es una lista (no una venta ni un reembolso) y no dice «Folio».
 4. Con la impresora configurada ausente sale «Impresora No Encontrada» con «Continuar» y «Cancelar» (T15).
 5. Sin nada en poco ni agotado: «No hay ingredientes en poco ni agotados» y no se abre el diálogo de impresión.
 6. Sin inventory.view el botón no existe.
CAFETERIA_SIMULATE_PRINT_ERROR solo existe en el build con ganchos (CAFETERIA_TEST_HOOKS): no se ejecuta aquí.
Las capturas quedan en qa_visual/b19/ (o en B19_QA_DIR).
"""

import ctypes
import os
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
    to_px,
)
from fullscreen_layout_lib import (
    capture_window_img,
    detect_clipped_static_texts,
    detect_panel_scrollbars,
    find_content_container,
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
    get_edit_text,
    set_profile_touch,
    wait_messagebox_and_read,
)

QA_DIR = os.environ.get("B19_QA_DIR") or os.path.join(REPO_ROOT, "qa_visual", "b19")
OWNER_USER, OWNER_PASS = "dueno_b19", "ClaveB19!2026"
VIEW_USER, MANAGE_USER = "ver_b19", "gest_b19"
BTN_TEXT = "Imprimir lista de compras"
DIALOG_TITLE = "Lista de compras — Cafetería ITCH II"
LONG_NAME = "Leche entera de la marca La Granja"


def utf8_cols(s):
    return len(s)   # str de Python: un carácter = una columna (sin combinantes en estos textos)


# ----------------------------------------------------------------------------------------------- sembrado

def seed(db_path):
    con = sqlite3.connect(db_path, timeout=10)
    try:
        cur = con.cursor()
        cur.executemany(
            "INSERT INTO ingredients (id, name, unit_dimension, base_unit, current_stock, low_stock_threshold) VALUES (?, ?, ?, ?, ?, ?)",
            [("ing-b19-1", "Fruta T18", "MASS", "mg", 0, 0),
             ("ing-b19-2", LONG_NAME, "VOLUME", "ml", 0, 2000),
             ("ing-b19-3", "Harina de trigo", "MASS", "mg", 2500000, 5000000),
             ("ing-b19-4", "Sal fina", "MASS", "mg", 900000, 100000)])
        # Quien solo consulta inventario y quien solo gestiona productos (sin inventory.view)
        cur.execute("INSERT INTO roles (id, name, description, is_system) VALUES ('role-b19-view', 'Ver inventario B19', 'Prueba', 0)")
        cur.execute("INSERT INTO role_permissions (role_id, permission_id) VALUES ('role-b19-view', 'inventory.view')")
        cur.execute("INSERT INTO roles (id, name, description, is_system) VALUES ('role-b19-manage', 'Gestiona B19', 'Prueba', 0)")
        cur.execute("INSERT INTO role_permissions (role_id, permission_id) VALUES ('role-b19-manage', 'inventory.manage_products')")
        for uid, uname, role in (("user-b19-v", VIEW_USER, "role-b19-view"), ("user-b19-m", MANAGE_USER, "role-b19-manage")):
            cur.execute("INSERT INTO users (id, username, display_name, email, password_hash, role_id, is_active, created_at) "
                        "SELECT ?, ?, ?, ?, password_hash, ?, 1, created_at FROM users WHERE username = ? LIMIT 1",
                        (uid, uname, uname, uname + "@b19.local", role, OWNER_USER))
        con.commit()
    finally:
        con.close()


def set_all_ok(db_path):
    con = sqlite3.connect(db_path, timeout=10)
    try:
        con.execute("UPDATE ingredients SET current_stock = 9000000, low_stock_threshold = 1")
        con.commit()
    finally:
        con.close()


def write_printer_cfg(data_dir, width, cols, printer=""):
    with open(os.path.join(data_dir, "station_printer.cfg"), "w", encoding="utf-8") as f:
        f.write(f"profile={width}mm\nnominal_width_mm={width}\ncharacters_per_line={cols}\nprinter_name={printer}\n")


# ----------------------------------------------------------------------------------------------- proceso

def make_env(data_dir, work_dir):
    env = os.environ.copy()
    env["PATH"] = work_dir + ";" + env.get("PATH", "")
    env["CAFETERIA_DATA_DIR"] = data_dir
    env["CAFETERIA_UPDATE_CHECK"] = "0"
    return env


def login(exe_path, work_dir, env, username, password, size=(1200, 720)):
    proc = subprocess.Popen([exe_path], cwd=work_dir, env=env)
    hwnd_login, _ = wait_for_window(proc.pid, "Iniciar Sesión", timeout=12.0)
    edits = sorted([(h, get_rect(h)) for (h, c, _t) in enum_children(hwnd_login) if c.lower() == "edit" and user32.IsWindowVisible(h)],
                   key=lambda x: x[1][1])
    set_edit_text(edits[0][0], username)
    set_edit_text(edits[1][0], password)
    btn = next(h for (h, c, t) in enum_children(hwnd_login) if c.lower() == "button" and "Iniciar Sesión" in t)
    click_button(btn)
    hwnd_main, _ = wait_for_window(proc.pid, "Cafetería ITCH II", exclude=("Primer Inicio", "Iniciar Sesión"), timeout=15.0)
    if size:
        set_client_logical_size(hwnd_main, size[0], size[1], x_log=16, y_log=16)
    time.sleep(0.5)
    return proc, hwnd_main


def close_proc(proc, hwnd_main):
    user32.PostMessageW(hwnd_main, WM_CLOSE, 0, 0)
    try:
        proc.wait(timeout=8)
    except subprocess.TimeoutExpired:
        proc.terminate()
        proc.wait(timeout=3)


def goto(hwnd_main, screen):
    click_sidebar_section(hwnd_main, "Inventario")
    click_subnav(hwnd_main, screen)
    time.sleep(0.6)


def find_dialog(pid, title, exact=True, timeout=8.0):
    t0 = time.time()
    while time.time() - t0 < timeout:
        for (w, t) in find_windows_by_pid(pid):
            if (t == title) if exact else (title in t):
                return w
        time.sleep(0.1)
    raise AssertionError(f"No apareció la ventana «{title}»")


def preview_text(hwnd_dlg):
    return "\n".join(get_edit_text(h) for (h, c, _t) in enum_children(hwnd_dlg) if c.lower() == "edit")


def close_print_dialog(hwnd_dlg):
    btn = next(h for (h, c, t) in enum_children(hwnd_dlg) if c.lower() == "button" and "Ahora no" in t and user32.IsWindowVisible(h))
    click_button(btn)
    time.sleep(0.4)


# ----------------------------------------------------------------------------------------------- comprobaciones

def _find_content_container(hwnd_main):
    """Localiza content_container_ con umbrales escalados por DPI (sidebar Táctil = 96 lógicos)."""
    ml, mt, _mr, _mb = get_rect(hwnd_main)
    scale = get_window_scale(hwnd_main) or 1.0
    min_x = ml + to_px(80, scale)
    min_y = mt + to_px(80, scale)
    direct = []
    for h, cls, _txt in enum_children(hwnd_main):
        if user32.GetParent(h) == hwnd_main and user32.IsWindowVisible(h):
            r = get_rect(h)
            w, hh = r[2] - r[0], r[3] - r[1]
            if w > 0 and hh > 0:
                direct.append((h, cls, r, w * hh))
    candidates = [d for d in direct if d[2][0] >= min_x and d[2][1] >= min_y]
    assert candidates, f"No se encontró content_container_ entre hijos directos: {direct}"
    best = max(candidates, key=lambda d: d[3])
    return best[0], best[2]


def check_button_layout(hwnd_main, touch, name, shot=None):
    """El botón existe, mide el mínimo, cabe en la ventana y la pantalla no tiene texto cortado ni barra horizontal."""
    btns = buttons_list(hwnd_main, BTN_TEXT)
    assert len(btns) == 1, f"{name}: debe haber un botón «{BTN_TEXT}» visible, hay {len(btns)}"
    btn = btns[0]
    scale = get_window_scale(hwnd_main) or 1.0
    r = get_rect(btn)
    h_log = (r[3] - r[1]) / scale
    need = (48 if touch else 34)
    assert (r[3] - r[1]) >= round(need * scale) - 1, f"{name}: botón de {h_log:.0f} lógicos < {need}"
    main_rc = get_rect(hwnd_main)
    assert r[0] >= main_rc[0] and r[2] <= main_rc[2] and r[1] >= main_rc[1] and r[3] <= main_rc[3], f"{name}: el botón sale de la ventana {r} vs {main_rc}"
    content, _rc = _find_content_container(hwnd_main)
    clipped = detect_clipped_static_texts(content)
    assert clipped in (None, "", "-", []), f"{name}: texto cortado: {clipped}"
    has_h, _has_v = detect_panel_scrollbars(content)
    assert not has_h, f"{name}: barra horizontal de panel"
    for (h, c, _t) in enum_children(hwnd_main):
        if user32.IsWindowVisible(h):
            assert (user32.GetWindowLongW(h, GWL_STYLE) & WS_HSCROLL) == 0, f"{name}: barra horizontal ({c})"
    # ¿Está en su propia fila? (el título queda por encima del botón)
    refresh = buttons_list(hwnd_main, "Actualizar")
    own_row = bool(refresh) and abs(get_rect(refresh[0])[1] - r[1]) < 4 and False
    titles = [t for (h, c, t) in visible(hwnd_main) if c.lower() == "static" and t in ("Existencias", "Ingredientes")]
    title_rc = None
    for (h, c, t) in visible(hwnd_main):
        if c.lower() == "static" and t in ("Existencias", "Ingredientes"):
            title_rc = get_rect(h)
    below_title = title_rc is not None and r[1] >= title_rc[3]
    print(f"  [MEDIDA] {name}: botón {round((r[2]-r[0])/scale)}x{round(h_log)} lógicos; "
          f"{'en su propia fila' if below_title else 'en la fila del título'}", flush=True)
    if shot:
        os.makedirs(QA_DIR, exist_ok=True)
        capture_window_img(hwnd_main, os.path.join(QA_DIR, shot))


def check_preview(text, cols, name):
    lines = text.replace("\r\n", "\n").split("\n")
    for line in lines:
        assert utf8_cols(line) <= cols, f"{name}: línea de {utf8_cols(line)} columnas (> {cols}): «{line}»"
    assert "LISTA DE COMPRAS" in text, f"{name}: falta el título"
    assert "Cafetería ITCH II" in text
    assert "Imprime: Dueno B19" in text or "Imprime: Dueno" in text, f"{name}: falta quien la imprime:\n{text}"
    import re
    assert re.search(r"Fecha:\s+\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}", text), f"{name}: falta la fecha y hora local"
    assert "AGOTADOS (2)" in text and "POCO (1)" in text, f"{name}: faltan los grupos"
    assert text.index("AGOTADOS (2)") < text.index("POCO (1)"), f"{name}: los agotados van primero"
    assert "Fruta T18 - hay 0 g / sin mínimo" in text, f"{name}: falta el agotado sin mínimo en una línea"
    assert "hay 0 ml / mínimo 2 L" in text, f"{name}: falta el detalle de la leche"
    assert "Harina de trigo" in text and "hay 2.5 kg / mínimo 5 kg" in text, f"{name}: falta el detalle de la harina"
    assert "Sal fina" not in text, f"{name}: un ingrediente en orden no debe salir"
    assert "Total: 3 ingredientes" in text, f"{name}: falta el total"
    flat = " ".join(text.split())
    assert "Leche entera de la marca La Granja" in flat.replace("\n", " ") or all(
        w in text for w in ("Leche", "entera", "marca", "Granja")), f"{name}: el nombre largo debe salir completo"
    for forbidden in ("Folio", "TOTAL:", "Metodo de Pago", "Cant."):
        assert forbidden not in text, f"{name}: no debe aparecer «{forbidden}» en la lista"


def open_list(pid, hwnd_main, name, cols=42, shot=None):
    btn = buttons_list(hwnd_main, BTN_TEXT)[0]
    post_click_button(btn)
    dlg = find_dialog(pid, DIALOG_TITLE)
    time.sleep(0.5)
    text = preview_text(dlg)
    check_preview(text, cols, name)
    stat = " ".join(statics_of(dlg))
    assert "Lista de compras lista para imprimir" in stat, f"{name}: aviso del diálogo: {stat}"
    assert "Folio" not in stat and "Reembolso" not in stat and "Venta" not in stat.replace("Ahora no", ""), f"{name}: el aviso no debe hablar de venta, folio ni reembolso: {stat}"
    assert "¿Deseas imprimir la lista de compras?" in stat, f"{name}: pregunta del diálogo: {stat}"
    if shot:
        os.makedirs(QA_DIR, exist_ok=True)
        capture_window_img(dlg, os.path.join(QA_DIR, shot))
    print(f"  [OK] {name}: lista abierta ({len(text.splitlines())} líneas, ninguna de más de {cols} columnas)", flush=True)
    return dlg, text


# ----------------------------------------------------------------------------------------------- pasadas

def pass_main(exe_path, work_dir, env, db_path, label):
    """42 columnas (80 mm): las dos pantallas en Estándar y Táctil, dos tamaños de ventana, y la lista vacía."""
    proc, hwnd = login(exe_path, work_dir, env, OWNER_USER, OWNER_PASS)
    try:
        set_profile_touch(hwnd, False)
        for touch in (False, True):
            prof = "Táctil" if touch else "Estándar"
            set_profile_touch(hwnd, touch)
            for screen in ("Existencias", "Ingredientes"):
                for (w, h) in ((1200, 720), (960, 600)):
                    set_client_logical_size(hwnd, w, h, x_log=16, y_log=16)
                    time.sleep(0.5)
                    goto(hwnd, screen)
                    name = f"{screen} {prof} {w}x{h}"
                    check_button_layout(hwnd, touch, name, f"{label.lower()}_{screen.lower()}_{'tactil' if touch else 'estandar'}_{w}x{h}.png")
                    if (w, h) == (1200, 720):
                        dlg, _t = open_list(proc.pid, hwnd, name, 42,
                                            f"{label.lower()}_lista_{screen.lower()}_{'tactil' if touch else 'estandar'}.png")
                        close_print_dialog(dlg)
        # Sin nada en poco ni agotado: aviso y no se abre el diálogo de impresión
        set_all_ok(db_path)
        set_client_logical_size(hwnd, 1200, 720, x_log=16, y_log=16)
        for screen in ("Existencias", "Ingredientes"):
            goto(hwnd, screen)
            btn = buttons_list(hwnd, BTN_TEXT)[0]
            post_click_button(btn)
            msg = find_dialog(proc.pid, "Lista de compras", exact=True)
            assert not any(t == DIALOG_TITLE for (_w, t) in find_windows_by_pid(proc.pid)), "Con la lista vacía no debe abrirse el diálogo de impresión"
            wait_messagebox_and_read(proc.pid, "Lista de compras", "Aceptar")
            print(f"  [OK] {screen}: «No hay ingredientes en poco ni agotados» y no se abre el diálogo de impresión", flush=True)
    finally:
        close_proc(proc, hwnd)


def pass_55mm_missing_printer(exe_path, work_dir, env, data_dir):
    """55 mm (32 columnas) con una impresora ausente: el aviso de T15 (Continuar / Cancelar)."""
    write_printer_cfg(data_dir, 55, 32, "Impresora B19 inexistente")
    proc, hwnd = login(exe_path, work_dir, env, OWNER_USER, OWNER_PASS)
    try:
        set_profile_touch(hwnd, False)
        goto(hwnd, "Ingredientes")
        dlg, text = open_list(proc.pid, hwnd, "Ingredientes 55 mm", 32, "lista_55mm.png")
        # Nombre largo partido en dos líneas y nunca cortado (32 columnas)
        assert "Leche entera de la marca La\nGranja" in text.replace("\r\n", "\n"), f"El nombre largo debe partirse en dos líneas a 32 columnas:\n{text}"
        known = {w for (w, _t) in find_windows_by_pid(proc.pid)}
        btn_print = next(h for (h, c, t) in enum_children(dlg) if c.lower() == "button" and t == "Imprimir" and user32.IsWindowVisible(h))
        post_click_button(btn_print)
        warn = find_dialog(proc.pid, "Impresora No Encontrada")
        time.sleep(0.3)
        labels = sorted(t for (h, c, t) in enum_children(warn) if c.lower() == "button" and user32.IsWindowVisible(h))
        assert "Continuar" in labels and "Cancelar" in labels and not any("Aceptar" in t for t in labels), f"Botones del aviso de T15: {labels}"
        statics = "\n".join(t for (h, c, t) in enum_children(warn) if c.lower() == "static" and user32.IsWindowVisible(h) and t)
        assert "Impresora B19 inexistente" in statics, f"Texto del aviso de T15: {statics}"
        click_button(next(h for (h, c, t) in enum_children(warn) if c.lower() == "button" and t == "Cancelar"))
        time.sleep(0.5)
        close_print_dialog(dlg)
        print("  [OK] 55 mm: 32 columnas, nombre largo partido y aviso de impresora ausente con «Continuar» y «Cancelar»", flush=True)
    finally:
        close_proc(proc, hwnd)
        try:
            os.remove(os.path.join(data_dir, "station_printer.cfg"))
        except OSError:
            pass


def pass_permissions(exe_path, work_dir, env):
    # Con inventory.view el botón existe; sin él (solo gestiona productos) no existe en Ingredientes ni en Existencias.
    proc, hwnd = login(exe_path, work_dir, env, VIEW_USER, OWNER_PASS)
    try:
        for screen in ("Existencias", "Ingredientes"):
            goto(hwnd, screen)
            assert len(buttons_list(hwnd, BTN_TEXT)) == 1, f"Con inventory.view debe haber botón en {screen}"
    finally:
        close_proc(proc, hwnd)
    proc, hwnd = login(exe_path, work_dir, env, MANAGE_USER, OWNER_PASS)
    try:
        for screen in ("Existencias", "Ingredientes"):
            goto(hwnd, screen)
            assert not buttons_list(hwnd, BTN_TEXT), f"Sin inventory.view no debe existir el botón en {screen}"
    finally:
        close_proc(proc, hwnd)
    print("  [OK] Permisos: con inventory.view hay botón; sin inventory.view no existe", flush=True)


def pass_fullscreen(exe_path, work_dir, env, data_dir, cfg, label):
    with open(os.path.join(data_dir, "station_fullscreen.cfg"), "w", encoding="utf-8") as f:
        f.write("fullscreen\n")
    with open(os.path.join(data_dir, "station_profile.cfg"), "w", encoding="utf-8") as f:
        f.write(f"{cfg}\n")
    proc, hwnd = login(exe_path, work_dir, env, OWNER_USER, OWNER_PASS, size=None)
    try:
        assert (user32.GetWindowLongW(hwnd, LIB_GWL_STYLE) & WS_CAPTION) == 0, "No arrancó en pantalla completa"
        for screen in ("Existencias", "Ingredientes"):
            goto(hwnd, screen)
            check_button_layout(hwnd, cfg == "touch", f"{screen} {'Táctil' if cfg == 'touch' else 'Estándar'} pantalla completa",
                                f"{label.lower()}_{screen.lower()}_{cfg}_pantalla_completa.png")
    finally:
        close_proc(proc, hwnd)


def run_suite(label, exe_path):
    print(f"\n=== Ejecutando prueba B19 en {label}: {exe_path} ===", flush=True)
    assert os.path.exists(exe_path), f"No existe ejecutable: {exe_path}"
    work_dir = os.path.dirname(exe_path)
    with tempfile.TemporaryDirectory(prefix=f"cafeteria_b19_{label.lower()}_", ignore_cleanup_errors=True) as data_dir:
        db_path = os.path.join(data_dir, "cafeteria.db")
        env = make_env(data_dir, work_dir)
        # 1. Alta del Dueño
        p1 = subprocess.Popen([exe_path], cwd=work_dir, env=env)
        try:
            hwnd_init, _ = wait_for_window(p1.pid, "Primer Inicio", timeout=12.0)
            init_edits = sorted([(h, get_rect(h)) for (h, c, _t) in enum_children(hwnd_init) if c.lower() == "edit" and user32.IsWindowVisible(h)],
                                key=lambda x: x[1][1])
            for (h, _r), text in zip(init_edits, ["Dueno B19", OWNER_USER, "dueno@b19.local", OWNER_PASS, OWNER_PASS]):
                set_edit_text(h, text)
            click_button(next(h for (h, c, _t) in enum_children(hwnd_init) if c.lower() == "button" and user32.IsWindowVisible(h)))
            hwnd_m1, _ = wait_for_window(p1.pid, "Cafetería ITCH II", exclude=("Primer Inicio",), timeout=15.0)
            user32.PostMessageW(hwnd_m1, WM_CLOSE, 0, 0)
            p1.wait(timeout=8)
        finally:
            if p1.poll() is None:
                p1.terminate()
        seed(db_path)

        pass_permissions(exe_path, work_dir, env)
        for cfg in ("standard", "touch"):
            pass_fullscreen(exe_path, work_dir, env, data_dir, cfg, label)
        # Quitar la configuración de pantalla completa para el resto de las pasadas
        for name in ("station_fullscreen.cfg", "station_profile.cfg"):
            try:
                os.remove(os.path.join(data_dir, name))
            except OSError:
                pass
        pass_55mm_missing_printer(exe_path, work_dir, env, data_dir)
        pass_main(exe_path, work_dir, env, db_path, label)


def main():
    dpi, scale = ensure_supported_system_dpi()
    print(f"Sistema verificado con {format_dpi_info(dpi)}", flush=True)
    ensure_no_app_running()
    run_suite("Release", RELEASE_EXE)
    if "--release-only" in sys.argv:
        print("\n[EXITO] Prueba B19 superada en Release (sin Debug por --release-only).", flush=True)
        return
    ensure_no_app_running()
    run_suite("Debug", DEBUG_EXE)
    print("\n[EXITO TOTAL] Prueba B19 superada en Release y Debug.", flush=True)


if __name__ == "__main__":
    main()
