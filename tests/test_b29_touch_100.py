#!/usr/bin/env python3
"""
test_b29_touch_100.py - Táctil con Windows al 100 % se ve como Táctil al 125 % (B29a).

Con Windows al 100 % el perfil Táctil aplica un factor extra de 1,25 (Theme::px, fuentes e iconos). La
prueba mide con el ejecutable real, en Release y Debug:

- Ventana maximizada: botón Cobrar, botones normales del POS, tmHeight de un Edit, filas del carrito, en
  Estándar, luego en Táctil (cambio en caliente) y otra vez en Estándar. Estándar debe quedar idéntico.
- Ventana mínima en Táctil: 960x600 lógicos x factor (1200x750 px al 100 %).
- Pantalla completa en Táctil: casillas −/+, Cobrar, botones normales, barra lateral, cabecera y los
  diálogos de descuento y cobro. Ningún control sale del área cliente.

Si Windows no está al 100 %, la prueba avisa y sale con código 0 sin medir: el factor solo actúa ahí.

Opciones:
  --release-only            solo Release.
  --exe RUTA --label NOMBRE mide otro ejecutable (por ejemplo, el de la línea base) con --measure-only.
  --measure-only            imprime las medidas sin exigir umbrales (para la tabla «antes»).
"""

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
    LVM_GETITEMCOUNT,
    get_system_dpi,
    ensure_no_app_running,
    format_dpi_info,
    send_msg,
    get_rect,
    get_text,
    get_client_screen_rect,
    find_windows_by_pid,
    wait_for_window,
    enum_children,
    set_edit_text,
    click_button,
    post_click_button,
    click_sidebar_section,
    click_subnav,
    get_list_item_rect,
    get_window_scale,
    touch_factor,
    touch_to_px,
    to_px,
    min_px,
)
from fullscreen_layout_lib import (
    capture_window_img,
    wait_window,
    set_text,
    post_click,
    GWL_STYLE as LIB_GWL_STYLE,
    WS_CAPTION,
)
from test_t18_visual_catalog import (
    visible,
    login_window,
    set_profile_touch,
    wait_messagebox_and_read,
    add_from_card,
    search_field,
)
from test_b21_manual_discount import (
    norm,
    sorted_edits,
    open_discount_venta,
    wait_closed,
    _edit_text_height,
)

SHOT_DIR = os.environ.get("B29_SHOT_DIR") or r"C:\Cafeteria_ITCH\entregas\b29"
OWNER_USER, OWNER_PASS = "dueno_b29", "ClaveB29!2026"
SW_MAXIMIZE, SW_RESTORE = 3, 9
SWP_NOZORDER, SWP_NOACTIVATE = 0x0004, 0x0010

# Tamaños lógicos de Táctil validados al 125 % (umbrales del prompt B29 = lógico x 1,25).
PRIMARY_LOG = 56     # botón primario del POS
NORMAL_LOG = 48      # botón normal
ROW_LOG = 42         # fila de la tabla del carrito
STEP_LOG = 64        # casillas −/+ a pantalla completa
MIN_CLIENT_LOG = (960, 600)

# Botones del POS (Venta) que deben tener al menos el alto de un botón normal de Táctil.
NORMAL_BUTTONS_POS = ("Agregar al Carrito", "Buscar", "Editar cantidad", "Editar nota", "Quitar línea",
                      "Cancelar pedido", "Más acciones", "Efectivo", "Tarjeta", "Transferencia")
SIDEBAR_BUTTONS = ("Punto de Venta", "Inventario", "Caja y Reportes", "BackOffice")

MEASURE_ONLY = "--measure-only" in sys.argv
failures = []


def check(cond, msg):
    """En modo medición solo se anota; en modo normal se acumula y se exige al final del recorrido."""
    tag = "OK " if cond else ("-- " if MEASURE_ONLY else "FALLA ")
    print(f"  [{tag.strip()}] {msg}", flush=True)
    if not cond and not MEASURE_ONLY:
        failures.append(msg)


def arg_value(name):
    if name in sys.argv:
        i = sys.argv.index(name)
        if i + 1 < len(sys.argv):
            return sys.argv[i + 1]
    return None


def buttons_by_label(hwnd, label):
    want = norm(label)
    return [h for (h, c, t) in visible(hwnd) if c.lower() == "button" and norm(t) == want]


def height(h):
    r = get_rect(h)
    return r[3] - r[1]


def size(h):
    r = get_rect(h)
    return r[2] - r[0], r[3] - r[1]


def cart_list(hwnd_main):
    lists = [h for (h, c, _t) in visible(hwnd_main) if c == "SysListView32"]
    with_rows = [h for h in lists if send_msg(h, LVM_GETITEMCOUNT, 0, 0) > 0]
    assert with_rows, "No hay tabla del carrito con filas en Venta"
    return with_rows[0]


def qty_edit(hwnd_main):
    edits = [h for (h, c, _t) in visible(hwnd_main) if c.lower() == "edit"]
    for h in edits:
        if get_text(h).strip() == "1":
            return h
    assert edits, "No hay Edit visible en Venta"
    return edits[0]


def wait_stable_rect(h, what, deadline_s=4.0, need=3):
    """Espera a que el rectángulo de un control deje de cambiar (relayout tras el cambio de perfil)."""
    last, same, t0 = None, 0, time.time()
    while time.time() - t0 < deadline_s:
        r = get_rect(h)
        same = same + 1 if r == last else 0
        last = r
        if same >= need:
            return r
        time.sleep(0.05)
    raise AssertionError(f"{what}: el rectángulo no se estabilizó")


def assert_controls_inside(hwnd_root, name, client=True):
    """Ningún control visible sale del área cliente de la ventana (o del rectángulo de la ventana)."""
    box = get_client_screen_rect(hwnd_root) if client else get_rect(hwnd_root)
    out = []
    for (h, c, t) in visible(hwnd_root):
        r = get_rect(h)
        if r[2] - r[0] <= 0 or r[3] - r[1] <= 0:
            continue
        if r[0] < box[0] or r[1] < box[1] or r[2] > box[2] or r[3] > box[3]:
            out.append(f"{c} «{norm(t)[:30]}» {r}")
    check(not out, f"{name}: controles dentro del área {box}" + ("" if not out else f" -> fuera: {out[:6]}"))


def icon_glyph_height(img, win_rect, btn):
    """Alto del glifo del icono de un cuadro de la barra lateral, medido en la captura.

    El cuadro de Táctil pone el icono arriba y el texto abajo: se toma el fondo del cuadro (color más
    frecuente) y la primera franja de filas con píxeles que difieren de él. Se descarta un margen de un
    décimo del cuadro en cada borde, donde está el contorno de 1-2 px del cuadro.
    """
    l, t, r, b = get_rect(btn)
    crop = img.crop((l - win_rect[0], t - win_rect[1], r - win_rect[0], b - win_rect[1]))
    w, h = crop.size
    px = crop.load()
    counts = {}
    for y in range(h):
        for x in range(w):
            counts[px[x, y]] = counts.get(px[x, y], 0) + 1
    bg = max(counts, key=counts.get)

    def differs(p):
        return abs(p[0] - bg[0]) + abs(p[1] - bg[1]) + abs(p[2] - bg[2]) > 120

    margin, vmargin = max(2, w // 10), max(3, h // 10)
    rows = [vmargin <= y < h - vmargin and any(differs(px[x, y]) for x in range(margin, w - margin)) for y in range(h)]
    start = next((y for y, v in enumerate(rows) if v), None)
    if start is None:
        return 0
    end = start
    while end + 1 < h and rows[end + 1]:
        end += 1
    return end - start + 1


# ----------------------------------------------------------------------------------------------- mediciones

def measure_pos(hwnd_main, label, touch, scale):
    """Mide el POS (Venta) y devuelve un dict con las medidas clave."""
    btn_cobrar = buttons_by_label(hwnd_main, "Cobrar")
    assert btn_cobrar, f"[{label}] No hay botón Cobrar"
    wait_stable_rect(btn_cobrar[0], f"[{label}] Cobrar")
    lst = cart_list(hwnd_main)
    rc0 = get_list_item_rect(lst, 0)
    edit = qty_edit(hwnd_main)
    m = {
        "cobrar_h": height(btn_cobrar[0]),
        "fila_h": rc0[3] - rc0[1],
        "edit_tm": _edit_text_height(edit),
        "edit_h": height(edit),
    }
    for name in NORMAL_BUTTONS_POS:
        hs = buttons_by_label(hwnd_main, name)
        if hs:
            m[f"btn:{name}"] = height(hs[0])
    for name in SIDEBAR_BUTTONS:
        hs = buttons_by_label(hwnd_main, name)
        if hs:
            m[f"lat:{name}"] = height(hs[0])
    toggle = buttons_by_label(hwnd_main, "Estándar" if touch else "Touch")
    if toggle:
        m["cab:perfil"] = height(toggle[0])
    for name in ("−", "+"):
        hs = buttons_by_label(hwnd_main, name)
        if hs:
            m[f"paso:{name}"] = size(hs[0])
    print(f"  [MEDIDA {label}] " + ", ".join(f"{k}={v}" for k, v in m.items()), flush=True)
    return m


def check_touch_pos(m, label, scale, fullscreen):
    f = touch_factor(scale)
    check(f > 1.0, f"[{label}] factor de Táctil al 100 % = {f:.2f}")
    check(m["cobrar_h"] >= min_px(PRIMARY_LOG * f, scale), f"[{label}] Cobrar alto {m['cobrar_h']} px >= {min_px(PRIMARY_LOG * f, scale)}")
    for k, v in m.items():
        if k.startswith("btn:") or k.startswith("lat:") or k.startswith("cab:"):
            check(v >= min_px(NORMAL_LOG * f, scale), f"[{label}] {k} alto {v} px >= {min_px(NORMAL_LOG * f, scale)}")
    check(m["fila_h"] >= min_px(ROW_LOG * f, scale), f"[{label}] fila del carrito {m['fila_h']} px >= {min_px(ROW_LOG * f, scale)}")
    check(m["edit_h"] >= m["edit_tm"], f"[{label}] Edit alto {m['edit_h']} px >= tmHeight {m['edit_tm']}")
    if fullscreen:
        for name in ("−", "+"):
            w, h = m.get(f"paso:{name}", (0, 0))
            need = min_px(STEP_LOG * f, scale)
            check(w >= need and h >= need, f"[{label}] casilla «{name}» {w}x{h} px >= {need}")


# ----------------------------------------------------------------------------------------------- flujo

def go_catalog(hwnd_main):
    click_sidebar_section(hwnd_main, "Punto de Venta")
    time.sleep(0.3)
    click_subnav(hwnd_main, "Catálogo visual")
    time.sleep(0.8)


def go_venta(hwnd_main):
    click_sidebar_section(hwnd_main, "Punto de Venta")
    time.sleep(0.3)
    click_subnav(hwnd_main, "Venta")
    time.sleep(0.6)


def fill_cart(hwnd_main):
    go_catalog(hwnd_main)
    for name in ("Platillo B29", "Bebida B29"):
        add_from_card(hwnd_main, name)
    set_edit_text(search_field(hwnd_main), "")
    time.sleep(0.5)
    go_venta(hwnd_main)


def seed(db_path, now_str):
    con = sqlite3.connect(db_path)
    try:
        cur = con.cursor()
        for pid, sku, name, cat, price in (("p-plat", "B29-PL", "Platillo B29", "Platillos", 8000),
                                           ("p-beb", "B29-BE", "Bebida B29", "Bebidas", 3000)):
            cur.execute("INSERT INTO products (id, sku, barcode, name, category, price_cents, is_prepared, is_active, is_combo, created_at) "
                        "VALUES (?, ?, NULL, ?, ?, ?, 0, 1, 0, ?)", (pid, sku, name, cat, price, now_str))
        con.commit()
    finally:
        con.close()


def maximize(hwnd_main):
    user32.ShowWindow(hwnd_main, SW_MAXIMIZE)
    time.sleep(0.6)


def windowed_pass(exe_path, work_dir, env, label, scale):
    print(f"\n--- {label}: ventana maximizada, Estándar -> Táctil -> Estándar ---", flush=True)
    proc, hwnd_main = login_window(exe_path, work_dir, env, OWNER_USER, OWNER_PASS)
    try:
        set_profile_touch(hwnd_main, False)
        maximize(hwnd_main)
        fill_cart(hwnd_main)
        std1 = measure_pos(hwnd_main, f"{label} Estándar", False, scale)

        set_profile_touch(hwnd_main, True)
        go_venta(hwnd_main)
        tch = measure_pos(hwnd_main, f"{label} Táctil maximizada", True, scale)
        check_touch_pos(tch, f"{label} Táctil maximizada", scale, fullscreen=False)
        check(tch["edit_tm"] > std1["edit_tm"],
              f"[{label}] tmHeight de cuerpo Táctil {tch['edit_tm']} px > Estándar {std1['edit_tm']} px")
        assert_controls_inside(hwnd_main, f"[{label}] POS Táctil maximizada")

        # Ventana mínima en Táctil: se intenta encoger muy por debajo y se mide el área cliente.
        user32.ShowWindow(hwnd_main, SW_RESTORE)
        time.sleep(0.4)
        user32.SetWindowPos(hwnd_main, None, 16, 16, 400, 300, SWP_NOZORDER | SWP_NOACTIVATE)
        time.sleep(0.4)
        c = get_client_screen_rect(hwnd_main)
        cw, ch = c[2] - c[0], c[3] - c[1]
        need_w = touch_to_px(MIN_CLIENT_LOG[0], scale)
        need_h = touch_to_px(MIN_CLIENT_LOG[1], scale)
        print(f"  [MEDIDA {label}] Táctil ventana mínima cliente {cw}x{ch} px", flush=True)
        check(cw >= need_w and ch >= need_h, f"[{label}] Táctil ventana mínima {cw}x{ch} >= {need_w}x{need_h}")
        maximize(hwnd_main)

        set_profile_touch(hwnd_main, False)
        go_venta(hwnd_main)
        std2 = measure_pos(hwnd_main, f"{label} Estándar de vuelta", False, scale)
        for k in ("cobrar_h", "fila_h", "edit_tm", "edit_h"):
            check(std2[k] == std1[k], f"[{label}] Estándar intacto tras volver: {k} {std2[k]} == {std1[k]}")
        check(std1["cobrar_h"] == to_px(50, scale), f"[{label}] Estándar Cobrar {std1['cobrar_h']} px == {to_px(50, scale)} (50 lógicos)")
        user32.ShowWindow(hwnd_main, SW_RESTORE)
        time.sleep(0.3)
        user32.SetWindowPos(hwnd_main, None, 16, 16, 400, 300, SWP_NOZORDER | SWP_NOACTIVATE)
        time.sleep(0.4)
        c = get_client_screen_rect(hwnd_main)
        cw, ch = c[2] - c[0], c[3] - c[1]
        print(f"  [MEDIDA {label}] Estándar ventana mínima cliente {cw}x{ch} px", flush=True)
        check(cw == to_px(MIN_CLIENT_LOG[0], scale) and ch == to_px(MIN_CLIENT_LOG[1], scale),
              f"[{label}] Estándar ventana mínima {cw}x{ch} == {to_px(MIN_CLIENT_LOG[0], scale)}x{to_px(MIN_CLIENT_LOG[1], scale)}")
        user32.PostMessageW(hwnd_main, WM_CLOSE, 0, 0)
        proc.wait(timeout=8)
        return std1, tch
    finally:
        if proc.poll() is None:
            proc.terminate()
            proc.wait(timeout=5)


def measure_dialog(pid, hwnd_dlg, name, scale, shot):
    f = touch_factor(scale)
    need = min_px(NORMAL_LOG * f, scale)
    btns = [(h, norm(t)) for (h, c, t) in visible(hwnd_dlg) if c.lower() == "button" and norm(t)]
    meds = {t: height(h) for (h, t) in btns}
    print(f"  [MEDIDA {name}] botones: " + ", ".join(f"{t}={v}" for t, v in meds.items()), flush=True)
    for t, v in meds.items():
        check(v >= need, f"[{name}] botón «{t}» alto {v} px >= {need}")
    for h in sorted_edits(hwnd_dlg):
        tm, eh = _edit_text_height(h), height(h)
        print(f"  [MEDIDA {name}] Edit alto {eh} px, tmHeight {tm}", flush=True)
        check(eh >= tm, f"[{name}] Edit alto {eh} >= tmHeight {tm}")
    assert_controls_inside(hwnd_dlg, name)
    mon = get_rect(hwnd_dlg)
    print(f"  [MEDIDA {name}] ventana {mon[2] - mon[0]}x{mon[3] - mon[1]} px", flush=True)
    capture_window_img(hwnd_dlg, shot)


def fullscreen_pass(exe_path, work_dir, data_dir, label, scale):
    print(f"\n--- {label}: pantalla completa, Táctil ---", flush=True)
    with open(os.path.join(data_dir, "station_fullscreen.cfg"), "w", encoding="utf-8") as fh:
        fh.write("fullscreen\n")
    with open(os.path.join(data_dir, "station_profile.cfg"), "w", encoding="utf-8") as fh:
        fh.write("touch\n")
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
        assert buttons_by_label(hwnd_main, "Estándar"), "No arrancó en perfil Táctil"
        fill_cart(hwnd_main)
        m = measure_pos(hwnd_main, f"{label} Táctil pantalla completa", True, scale)
        check_touch_pos(m, f"{label} Táctil pantalla completa", scale, fullscreen=True)
        assert_controls_inside(hwnd_main, f"[{label}] POS Táctil pantalla completa")
        os.makedirs(SHOT_DIR, exist_ok=True)
        img, w_rc = capture_window_img(hwnd_main, os.path.join(SHOT_DIR, f"{label.lower()}_pos_tactil_100.png"))
        lat = buttons_by_label(hwnd_main, "Inventario")   # cuadro inactivo: glifo claro sobre fondo uniforme
        glyph = icon_glyph_height(img, w_rc, lat[0]) if lat else 0
        m["icono_lateral"] = glyph
        print(f"  [MEDIDA {label}] icono de la barra lateral (glifo, alto) {glyph} px", flush=True)

        dlg = open_discount_venta(proc.pid, hwnd_main)
        measure_dialog(proc.pid, dlg, f"{label} Descuento Táctil",
                       scale, os.path.join(SHOT_DIR, f"{label.lower()}_descuento_tactil_100.png"))
        user32.PostMessageW(dlg, WM_CLOSE, 0, 0)
        wait_closed(proc.pid, "Descuento a la cuenta")

        post_click_button(buttons_by_label(hwnd_main, "Cobrar")[0])
        chk, _ = wait_for_window(proc.pid, "Cobro de Venta", timeout=8.0)
        time.sleep(0.4)
        measure_dialog(proc.pid, chk, f"{label} Cobro Táctil",
                       scale, os.path.join(SHOT_DIR, f"{label.lower()}_cobro_tactil_100.png"))
        post_click_button(buttons_by_label(chk, "Cancelar")[0])
        wait_closed(proc.pid, "Cobro de Venta")

        user32.PostMessageW(hwnd_main, WM_CLOSE, 0, 0)
        proc.wait(timeout=8.0)
        return m
    finally:
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=3.0)
            except Exception:
                proc.kill()
                proc.wait(timeout=2.0)


def run_suite(label, exe_path, scale):
    print(f"\n=== Prueba B29 en {label}: {exe_path} ===", flush=True)
    assert os.path.exists(exe_path), f"No existe ejecutable: {exe_path}"
    work_dir = os.path.dirname(exe_path)
    with tempfile.TemporaryDirectory(prefix=f"cafeteria_b29_{label.lower()}_", ignore_cleanup_errors=True) as data_dir:
        db_path = os.path.join(data_dir, "cafeteria.db")
        env = os.environ.copy()
        env["PATH"] = work_dir + ";" + env.get("PATH", "")
        env["CAFETERIA_DATA_DIR"] = data_dir
        env["CAFETERIA_UPDATE_CHECK"] = "0"
        now_str = time.strftime("%Y-%m-%d %H:%M:%S")
        p1 = subprocess.Popen([exe_path], cwd=work_dir, env=env)
        try:
            hwnd_init, _ = wait_for_window(p1.pid, "Primer Inicio", timeout=12.0)
            for h, text in zip(sorted_edits(hwnd_init), ["Dueno B29", OWNER_USER, "dueno@b29.local", OWNER_PASS, OWNER_PASS]):
                set_edit_text(h, text)
            click_button(next(h for (h, c, _t) in visible(hwnd_init) if c.lower() == "button"))
            hwnd_m1, _ = wait_for_window(p1.pid, "Cafetería ITCH II", exclude=("Primer Inicio",), timeout=15.0)
            user32.PostMessageW(hwnd_m1, WM_CLOSE, 0, 0)
            p1.wait(timeout=8)
        finally:
            if p1.poll() is None:
                p1.terminate()
                p1.wait(timeout=5)
        seed(db_path, now_str)

        # Turno abierto para que Cobrar esté disponible.
        p2, hwnd_main = login_window(exe_path, work_dir, env, OWNER_USER, OWNER_PASS)
        try:
            set_profile_touch(hwnd_main, False)
            click_sidebar_section(hwnd_main, "Caja y Reportes")
            click_subnav(hwnd_main, "Caja y turnos")
            time.sleep(0.4)
            set_edit_text(sorted_edits(hwnd_main)[0], "500.00")
            post_click_button(next(h for (h, c, t) in visible(hwnd_main) if c.lower() == "button" and "Abrir Turno de Caja" in t))
            wait_messagebox_and_read(p2.pid, "Turno Abierto", "Aceptar")
            user32.PostMessageW(hwnd_main, WM_CLOSE, 0, 0)
            p2.wait(timeout=8)
        finally:
            if p2.poll() is None:
                p2.terminate()
                p2.wait(timeout=5)

        std, tch = windowed_pass(exe_path, work_dir, env, label, scale)
        full = fullscreen_pass(exe_path, work_dir, data_dir, label, scale)
        print(f"\n  [RESUMEN {label}] Estándar Cobrar={std['cobrar_h']} fila={std['fila_h']} tm={std['edit_tm']} | "
              f"Táctil max. Cobrar={tch['cobrar_h']} Agregar={tch.get('btn:Agregar al Carrito')} fila={tch['fila_h']} "
              f"tm={tch['edit_tm']} | Táctil completa −/+={full.get('paso:−')}/{full.get('paso:+')} "
              f"icono lateral={full.get('icono_lateral')} px", flush=True)


def main():
    dpi = get_system_dpi()
    if dpi != 96:
        print(f"[AVISO] B29 solo mide con Windows al 100 % (96 DPI); sistema con {format_dpi_info(dpi)}. "
              "Prueba saltada, sin medir.", flush=True)
        return 0
    scale = 1.0
    print(f"Sistema verificado con {format_dpi_info(dpi)}", flush=True)
    exe = arg_value("--exe")
    if exe:
        ensure_no_app_running()
        run_suite(arg_value("--label") or "Externo", exe, scale)
    else:
        ensure_no_app_running()
        run_suite("Release", RELEASE_EXE, scale)
        if "--release-only" not in sys.argv:
            ensure_no_app_running()
            run_suite("Debug", DEBUG_EXE, scale)
    if failures:
        print("\n[FALLO] B29:\n  - " + "\n  - ".join(failures), flush=True)
        return 1
    print("\n[EXITO] Prueba B29 superada." if not MEASURE_ONLY else "\n[MEDICIÓN] Terminada (sin umbrales).", flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
