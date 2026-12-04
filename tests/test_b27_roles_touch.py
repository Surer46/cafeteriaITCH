#!/usr/bin/env python3
"""
test_b27_roles_touch.py - B27: BackOffice > Roles y permisos en Táctil con poca altura.

Estándar y Táctil, a pantalla completa, 1200x720 y 960x600 (Release por defecto; B27_BUILD=debug
usa build_debug). Con las coordenadas reales de los controles mide:
  - cuántas filas de permisos quedan COMPLETAS dentro del área visible del panel con scroll
    (al menos 4 en Táctil a 1200x720 y 960x600; también en pantalla completa);
  - que los botones Guardar y Eliminar y la lista de roles queden completos dentro de la ventana;
  - que el encabezado «Descripción» no esté recortado (LVM_GETCOLUMNWIDTH vs texto medido);
  - la altura de fila de la lista de roles en Táctil: la de apply_touch_row_height (imagen de
    42 px lógicos, la misma de todas las listas táctiles de la app); se compara con la lista de
    Usuarios de la misma ventana;
  - Nombre y Descripción (48 px) con el texto centrado verticalmente (reutiliza F1b).
Las capturas quedan en qa_visual/b27/ (o en B27_QA_DIR). Sin esperas fijas para sincronizar:
condiciones con plazo (login_lib).
"""

import os
import sqlite3
import subprocess
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
sys.stdout.reconfigure(encoding="utf-8", errors="replace")

import ctypes
from ctypes import wintypes

import login_lib
from gui_dpi import (
    touch_to_px,
    REPO_ROOT,
    RELEASE_EXE,
    user32,
    WM_CLOSE,
    ensure_supported_system_dpi,
    ensure_no_app_running,
    format_dpi_info,
    enum_children,
    get_text,
    get_rect,
    get_client_screen_rect,
    get_list_item_rect,
    get_window_scale,
    set_client_logical_size,
    wait_for_window,
    set_edit_text,
    click_button,
    to_px,
    min_px,
    max_px,
    measure_text_extent,
)
import test_b21_manual_discount as b21
import test_t18_visual_catalog as t18
import test_f1_roles_panel as f1

QA_DIR = os.environ.get("B27_QA_DIR") or os.path.join(REPO_ROOT, "qa_visual", "b27")
OWNER_USER = "dueno_b27"
OWNER_PASS = "ClaveB27!2026"
SB_TOP = 6
SB_LINEDOWN = 1
WM_VSCROLL = 0x0115
LVM_GETHEADER = 0x101F
LVM_GETCOLUMNWIDTH = 0x101D
LVM_GETITEMCOUNT = 0x1004
MIN_ROWS_TOUCH = 4
TOUCH_ROW_LOGICAL = 42  # ui::apply_touch_row_height: wxImageList(1, FromDIP(42))


def norm(text):
    return " ".join(text.split())


def exe_for_build():
    if os.environ.get("B27_BUILD", "release").lower() == "debug":
        return os.path.join(REPO_ROOT, "build_debug", "app_desktop.exe")
    return RELEASE_EXE


def rect_inside(inner, outer):
    return inner[0] >= outer[0] and inner[1] >= outer[1] and inner[2] <= outer[2] and inner[3] <= outer[3]


def load_perms(db_path):
    con = sqlite3.connect(db_path)
    try:
        rows = con.execute(
            "SELECT id, title FROM permissions WHERE id != 'backup.dev_config' ORDER BY sort_order"
        ).fetchall()
    finally:
        con.close()
    assert rows, "Sin permisos visibles en SQLite"
    return {norm(t): i for (i, t) in rows}


def perm_rows(hwnd_main, titles):
    """Filas de permiso: control cuyo texto es un título de permiso y cuyo padre tiene 2 Static (título y descripción)."""
    out = []
    seen = set()
    for h, cls, txt in enum_children(hwnd_main):
        if cls.lower() in ("button", "static", "edit", "syslistview32"):
            continue
        t = norm(txt)
        if not t or t not in titles or h in seen:
            continue
        row = user32.GetParent(h)
        if not row:
            continue
        statics = [c for (c, cl, _tx) in enum_children(row) if cl.lower() == "static" and user32.GetParent(c) == row]
        if len(statics) != 2:
            continue
        seen.add(h)
        out.append({"id": titles[t], "sw": h, "row": row, "scroll": user32.GetParent(row)})
    out.sort(key=lambda r: get_rect(r["row"])[1])
    return out


def find_button(hwnd, text):
    for h, c, t in enum_children(hwnd):
        if c.lower() == "button" and norm(t) == text and user32.IsWindowVisible(h):
            return h
    return None


def roles_list(hwnd):
    for h, c, _t in enum_children(hwnd):
        if "syslistview" in c.lower() and user32.IsWindowVisible(h):
            return h
    return None


def goto(hwnd, section, sub):
    login_lib.wait_until(lambda: find_button(hwnd, section), 8.0, f"botón de sección '{section}'")
    click_button(find_button(hwnd, section))
    login_lib.wait_until(lambda: find_button(hwnd, sub), 8.0, f"subnavegación '{sub}'")
    click_button(find_button(hwnd, sub))


def stable(fn, what, deadline_s=8.0, need=3):
    """Espera que fn() devuelva el mismo valor 'need' veces seguidas (layout asentado)."""
    state = {"last": None, "n": 0}

    def check():
        v = fn()
        if v is not None and v == state["last"]:
            state["n"] += 1
        else:
            state["last"], state["n"] = v, 1
        return state["n"] >= need and v

    return login_lib.wait_until(check, deadline_s, what, interval=0.08)


def measure_roles(hwnd, titles, touch, label, shot):
    main_client = get_client_screen_rect(hwnd)
    scale = get_window_scale(hwnd)

    def snapshot():
        rows = perm_rows(hwnd, titles)
        if len(rows) != len(titles):
            return None
        return tuple(get_rect(r["row"]) for r in rows) + (get_rect(find_button(hwnd, "Guardar") or 0),)

    stable(snapshot, f"layout de Roles asentado ({label})")
    rows = perm_rows(hwnd, titles)
    h_scroll = rows[0]["scroll"]
    user32.SendMessageW(h_scroll, WM_VSCROLL, SB_TOP, 0)
    stable(snapshot, f"scroll arriba y layout asentado ({label})")

    # El cuerpo desplazable empieza con encabezado y formulario; se avanza hasta que la primera fila de
    # permiso quede en el borde superior del área (lo que hace una persona al bajar a los permisos).
    s_client = get_client_screen_rect(h_scroll)
    # SetScrollRate(0, Theme::px(this, 6)): en Táctil el paso lleva el factor Táctil, igual que la app (B29b).
    line_px = touch_to_px(6, scale) if touch else to_px(6, scale)

    def row0_top():
        return get_rect(perm_rows(hwnd, titles)[0]["row"])[1]

    for _ in range(400):
        if row0_top() <= s_client[1] + line_px:
            break
        user32.SendMessageW(h_scroll, WM_VSCROLL, SB_LINEDOWN, 0)
        stable(snapshot, f"scroll hacia los permisos asentado ({label})")
    visible_area = (max(s_client[0], main_client[0]), max(s_client[1], main_client[1]),
                    min(s_client[2], main_client[2]), min(s_client[3], main_client[3]))
    full = [r for r in rows if user32.IsWindowVisible(r["row"]) and rect_inside(get_rect(r["row"])[:4], visible_area)]
    # Cuenta consecutivas desde arriba (filas completas, sin recorte); los encabezados de grupo no cuentan.
    tops = sorted(get_rect(r["row"])[1] for r in full)
    print(f"  [{label}] filas de permiso completas: {len(full)} (área visible {visible_area[2]-visible_area[0]}x"
          f"{visible_area[3]-visible_area[1]} px; scroll {s_client[2]-s_client[0]}x{s_client[3]-s_client[1]} px; "
          f"fila 0 mide {get_rect(rows[0]['row'])[3]-get_rect(rows[0]['row'])[1]} px)", flush=True)
    geo = {"cliente": main_client, "scroll": s_client}
    for nm in ("Nuevo rol", "Guardar", "Eliminar"):
        hb = find_button(hwnd, nm)
        geo[nm] = get_rect(hb)[:4] if hb else None
    hl = roles_list(hwnd)
    geo["lista"] = get_rect(hl)[:4] if hl else None
    print(f"  [{label}] geometría (px pantalla): {geo}", flush=True)
    if touch:
        assert len(full) >= MIN_ROWS_TOUCH, (
            f"[{label}] solo {len(full)} filas de permiso completas (<{MIN_ROWS_TOUCH}); "
            f"área visible {visible_area}, filas {[get_rect(r['row'])[:4] for r in rows[:6]]}")
    else:
        assert len(full) >= 1, f"[{label}] ninguna fila de permiso completa"

    # Botones y lista de roles completos dentro de la ventana (no cortados)
    for name in ("Guardar", "Eliminar"):
        h = find_button(hwnd, name)
        assert h is not None, f"[{label}] botón '{name}' no encontrado"
        assert rect_inside(get_rect(h)[:4], main_client), (
            f"[{label}] botón '{name}' cortado: {get_rect(h)[:4]} fuera de la ventana {main_client}")
    h_list = roles_list(hwnd)
    assert h_list, f"[{label}] lista de roles no encontrada"
    assert rect_inside(get_rect(h_list)[:4], main_client), (
        f"[{label}] lista de roles cortada: {get_rect(h_list)[:4]} fuera de {main_client}")
    list_h = get_rect(h_list)[3] - get_rect(h_list)[1]
    assert list_h >= min_px(60, scale), f"[{label}] lista de roles demasiado baja: {list_h} px"

    # Encabezado «Descripción» sin recortar
    hdr = user32.SendMessageW(h_list, LVM_GETHEADER, 0, 0)
    assert hdr, f"[{label}] sin encabezado de la lista"
    col_w = user32.SendMessageW(h_list, LVM_GETCOLUMNWIDTH, 1, 0)
    ext, _ = measure_text_extent(hdr, "Descripción")
    need = ext + min_px(8, scale)
    assert col_w >= need, f"[{label}] encabezado 'Descripción' recortado: columna {col_w} px < {need} px"
    print(f"  [{label}] 'Descripción': columna {col_w} px >= texto {ext} px + margen.", flush=True)

    # Altura de fila de la lista de roles
    n_items = user32.SendMessageW(h_list, LVM_GETITEMCOUNT, 0, 0)
    assert n_items >= 1, f"[{label}] lista de roles vacía"
    it = get_list_item_rect(h_list, 0)
    row_h = it[3] - it[1]
    if touch:
        want = touch_to_px(TOUCH_ROW_LOGICAL, scale)   # con el factor de Táctil al 100 % (B29a)
        # El rectángulo del ítem es la imagen de apply_touch_row_height (FromDIP(42)) más el filete
        # propio del control (medido: 54 px sobre 52 px a 125 %): nunca menor y a lo sumo 3 px mayor.
        assert want <= row_h <= want + 3, (
            f"[{label}] fila de roles mide {row_h} px; la fila táctil de la app (apply_touch_row_height) "
            f"es {want} px + filete del control (<= 3 px)")
        print(f"  [{label}] fila de roles {row_h} px = {TOUCH_ROW_LOGICAL} lógicos x {scale:.2f} "
              f"(misma que las demás listas táctiles).", flush=True)
    else:
        print(f"  [{label}] fila de roles {row_h} px (Estándar, informativo).", flush=True)

    os.makedirs(QA_DIR, exist_ok=True)
    t18.capture_window_img(hwnd, os.path.join(QA_DIR, shot))
    return row_h


def run_pass(touch, fullscreen, size):
    prof = "Táctil" if touch else "Estándar"
    where = "pantalla completa" if fullscreen else f"{size[0]}x{size[1]}"
    label = f"{prof}, {where}"
    tag = f"{'tactil' if touch else 'estandar'}_{'full' if fullscreen else str(size[0])}"
    print(f"\n=== B27 {label} ===", flush=True)
    exe_path = exe_for_build()
    assert os.path.exists(exe_path), f"No existe ejecutable: {exe_path}"
    work_dir = os.path.dirname(exe_path)
    with tempfile.TemporaryDirectory(prefix="cafeteria_b27_", ignore_cleanup_errors=True) as data_dir:
        db_path = os.path.join(data_dir, "cafeteria.db")
        env = os.environ.copy()
        env["PATH"] = work_dir + ";" + env.get("PATH", "")
        env["CAFETERIA_DATA_DIR"] = data_dir
        env["CAFETERIA_UPDATE_CHECK"] = "0"
        procs = []
        try:
            p1 = subprocess.Popen([exe_path], cwd=work_dir, env=env)
            procs.append(p1)
            hwnd_init, edits, btns = login_lib.wait_dialog_ready(p1.pid, "Primer Inicio", 5)
            login_lib.fill_and_submit(
                p1.pid, hwnd_init, edits[:5],
                ["Dueno B27", OWNER_USER, "dueno@b27.local", OWNER_PASS, OWNER_PASS], btns[0])
            hwnd_m1, _ = login_lib.wait_main_window(p1.pid)
            user32.PostMessageW(hwnd_m1, WM_CLOSE, 0, 0)
            p1.wait(timeout=8)
            titles = load_perms(db_path)
            if fullscreen:
                with open(os.path.join(data_dir, "station_fullscreen.cfg"), "w", encoding="utf-8") as f:
                    f.write("fullscreen\n")
            with open(os.path.join(data_dir, "station_profile.cfg"), "w", encoding="utf-8") as f:
                f.write("touch\n" if touch else "standard\n")

            p2 = subprocess.Popen([exe_path], cwd=work_dir, env=env)
            procs.append(p2)
            hwnd_l, ledits, lbtns = login_lib.wait_dialog_ready(p2.pid, "Iniciar Sesión", 2)
            login_lib.fill_and_submit(p2.pid, hwnd_l, ledits[:2], [OWNER_USER, OWNER_PASS], lbtns[0])
            hwnd, _ = login_lib.wait_main_window(p2.pid)
            if not fullscreen:
                set_client_logical_size(hwnd, size[0], size[1], x_log=16, y_log=16)
            is_touch = login_lib.wait_until(
                lambda: any(norm(t) == "Estándar" for (h, c, t) in enum_children(hwnd)
                            if c.lower() == "button" and user32.IsWindowVisible(h)) == touch or None,
                6.0, f"perfil {prof} aplicado") is not None
            assert is_touch

            goto(hwnd, "BackOffice", "Roles y permisos")
            row_h = measure_roles(hwnd, titles, touch, label, f"{tag}_roles.png")

            if touch:
                # F1b: filas de la lista y campos de 48 px con texto centrado (ink).
                # Los campos están al inicio del cuerpo desplazable: se vuelve al tope para que estén a la vista.
                h_body = perm_rows(hwnd, titles)[0]["scroll"]
                user32.SendMessageW(h_body, WM_VSCROLL, SB_TOP, 0)
                body_top = get_client_screen_rect(h_body)[1]

                def fields_in_view():
                    eds = [h for (h, c, _t) in enum_children(hwnd)
                           if c.lower() == "edit" and user32.IsWindowVisible(h)]
                    return bool(eds) and all(get_rect(h)[1] >= body_top for h in eds[:2])

                login_lib.wait_until(fields_in_view, 5.0, f"campos Nombre/Descripción a la vista ({label})")
                f1.verify_touch_roles_list_and_fields(hwnd, roles_list(hwnd))
                # Misma altura de fila que la lista de Usuarios (otra lista táctil de la app)
                goto(hwnd, "BackOffice", "Usuarios y cuentas")
                h_users = login_lib.wait_until(lambda: roles_list(hwnd), 8.0, "lista de usuarios")
                login_lib.wait_until(lambda: user32.SendMessageW(h_users, LVM_GETITEMCOUNT, 0, 0) >= 1,
                                     8.0, "usuarios cargados")
                u_rect = get_list_item_rect(h_users, 0)
                u_h = u_rect[3] - u_rect[1]
                assert abs(u_h - row_h) <= 1, f"[{label}] fila Usuarios {u_h} px != fila Roles {row_h} px"
                print(f"  [{label}] fila Roles {row_h} px == fila Usuarios {u_h} px.", flush=True)

            user32.PostMessageW(hwnd, WM_CLOSE, 0, 0)
            p2.wait(timeout=8)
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
    for touch in (False, True):
        for fullscreen, size in ((True, None), (False, (960, 600)), (False, (1200, 720))):
            ensure_no_app_running()
            run_pass(touch, fullscreen, size)
    print("\n[EXITO TOTAL] Prueba B27 superada (Estándar y Táctil, pantalla completa, 960x600 y 1200x720).", flush=True)


if __name__ == "__main__":
    main()
