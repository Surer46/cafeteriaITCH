#!/usr/bin/env python3
"""
test_t19_touch_tiles.py - Prueba GUI dedicada del bloque T19 (navegación en cuadros Táctil, pago directo,
botones de uso constante >= 64 lógicos, reloj en encabezado y botón Agregar deshabilitado gris).

Ejecuta el ejecutable real con SQLite aislado (CAFETERIA_DATA_DIR) y CAFETERIA_UPDATE_CHECK=0.
"""

import ctypes
from ctypes import wintypes
import os
import re
import sqlite3
import subprocess
import sys
import tempfile
import time

sys.stdout.reconfigure(encoding="utf-8", errors="replace")
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from gui_dpi import (
    REPO_ROOT,
    RELEASE_EXE,
    DEBUG_EXE,
    user32,
    WM_CLOSE,
    LVM_GETITEMCOUNT,
    ensure_supported_system_dpi,
    ensure_no_app_running,
    format_dpi_info,
    send_msg,
    get_rect,
    get_client_size,
    get_window_scale,
    to_px,
    touch_factor,
    min_px,
    max_px,
    set_client_logical_size,
    wait_for_window,
    enum_children,
    set_edit_text,
    click_button,
    post_click_button,
    click_sidebar_section,
    click_subnav,
    capture_window_pixels,
    get_list_item_rect,
    measure_text_extent,
)

OWNER_USER, OWNER_PASS = "dueno_t19", "ClaveT19!2026"
WM_GETTEXT = 0x000D
WM_GETTEXTLENGTH = 0x000E


def norm(txt):
    return " ".join((txt or "").split())


def visible(hwnd):
    return [(h, c, t) for (h, c, t) in enum_children(hwnd) if user32.IsWindowVisible(h)]


def find_btn(hwnd, label, enabled_only=False):
    target = norm(label)
    for h, c, t in visible(hwnd):
        if c.lower() == "button" and norm(t) == target:
            if enabled_only and not user32.IsWindowEnabled(h):
                continue
            return h
    return None


def sample_button_bg_rgb(hwnd_btn, scale):
    """Lee el color de fondo en un punto sin texto (esquina superior izquierda interior)."""
    w, h, raw = capture_window_pixels(hwnd_btn)
    assert w > 8 and h > 8 and raw, f"No se pudo capturar píxeles del botón {hwnd_btn:#x}"
    x = min(w - 3, max(3, to_px(4, scale)))
    y = min(h - 3, max(3, to_px(4, scale)))
    px = raw[y * w + x]
    return (px >> 16) & 0xFF, (px >> 8) & 0xFF, px & 0xFF


def is_gray_disabled(rgb):
    r, g, b = rgb
    # ColorBorderSubtle = #E2E8F0 (226, 232, 240), tolerancia por borde/render nativo
    return (195 <= r <= 248) and (195 <= g <= 248) and (195 <= b <= 252) and abs(r - g) <= 20 and abs(g - b) <= 22


def is_brand_red(rgb):
    r, g, b = rgb
    # ColorBrand = #DC2626 / #B91C1C
    return r >= 150 and (r - g) >= 80 and (r - b) >= 80


def wait_messagebox_close(pid, title_sub, btn_pref="Aceptar", timeout=8.0):
    hwnd_dlg, _ = wait_for_window(pid, title_sub, timeout=timeout)
    time.sleep(0.15)
    btns = [(h, t) for (h, c, t) in enum_children(hwnd_dlg) if c.lower() == "button" and user32.IsWindowVisible(h)]
    target = next((h for (h, t) in btns if btn_pref in t), None) or (btns[0][0] if btns else None)
    assert target is not None, f"Sin botón en diálogo '{title_sub}'"
    post_click_button(target)
    time.sleep(0.35)


def set_profile_touch(hwnd_main, want_touch):
    desired = "Touch" if want_touch else "Estándar"
    btn = find_btn(hwnd_main, desired)
    if btn is not None:
        click_button(btn)
        time.sleep(0.75)


def seed_db(db_path, now_str):
    con = sqlite3.connect(db_path)
    try:
        con.executemany(
            "INSERT OR IGNORE INTO ingredients (id, name, unit_dimension, base_unit, current_stock, low_stock_threshold) "
            "VALUES (?, ?, 'COUNT', 'pz', ?, ?)",
            [
                ("ing-t19-ok", "Insumo OK T19", 50, 5),
                ("ing-t19-out", "Insumo Agotado T19", 0, 5),
            ],
        )
        products = [
            ("prod-t19-1", "T19-01", "Café Americano", "Bebidas", 3500, "ing-t19-ok"),
            ("prod-t19-2", "T19-02", "Capuchino Vainilla", "Bebidas", 4800, "ing-t19-ok"),
            ("prod-t19-3", "T19-03", "Baguette Serrano", "Alimentos", 6500, "ing-t19-ok"),
            ("prod-t19-4", "T19-04", "Galleta Avena", "Postres", 2200, "ing-t19-ok"),
            ("prod-t19-out", "T19-OUT", "Producto Agotado T19", "Postres", 4000, "ing-t19-out"),
        ]
        for pid, sku, name, cat, price, ing_id in products:
            con.execute(
                "INSERT OR IGNORE INTO products (id, sku, barcode, name, category, price_cents, is_prepared, is_active, is_combo, created_at) "
                "VALUES (?, ?, NULL, ?, ?, ?, 1, 1, 0, ?)",
                (pid, sku, name, cat, price, now_str),
            )
            con.execute(
                "INSERT OR IGNORE INTO recipes (id, product_id, version, created_at) VALUES (?, ?, 1, ?)",
                (f"rcp-{pid}", pid, now_str),
            )
            con.execute(
                "INSERT OR IGNORE INTO recipe_items (recipe_id, ingredient_id, quantity_base_units) VALUES (?, ?, 1)",
                (f"rcp-{pid}", ing_id),
            )
        # Cargo de tarjeta configurado para verificar vista previa al pulsar pago directo Tarjeta
        con.execute(
            "UPDATE payment_settings SET card_surcharge_bp = 350, card_surcharge_fixed_cents = 0, updated_at = ? WHERE id = 1",
            (now_str,),
        )
        con.commit()
    finally:
        con.close()


def login_window(exe_path, work_dir, env):
    p = subprocess.Popen([exe_path], cwd=work_dir, env=env)
    hwnd_login, _ = wait_for_window(p.pid, "Iniciar Sesión", timeout=12.0)
    edits = sorted(
        [(h, get_rect(h)) for (h, c, _t) in enum_children(hwnd_login) if c.lower() == "edit" and user32.IsWindowVisible(h)],
        key=lambda x: x[1][1],
    )
    set_edit_text(edits[0][0], OWNER_USER)
    set_edit_text(edits[1][0], OWNER_PASS)
    btn_login = next(h for (h, c, _t) in enum_children(hwnd_login) if c.lower() == "button" and user32.IsWindowVisible(h))
    click_button(btn_login)
    hwnd_main, _ = wait_for_window(p.pid, "Cafetería ITCH II", exclude=("Iniciar Sesión", "Primer Inicio"), timeout=15.0)
    time.sleep(0.5)
    return p, hwnd_main


def find_clock_static(hwnd_main):
    """Encuentra el wxStaticText del reloj en el encabezado (DD/MM/AAAA HH:MM o HH:MM)."""
    pat = re.compile(r"^(\d{2}/\d{2}/\d{4}\s+)?\d{2}:\d{2}$")
    for h, c, t in visible(hwnd_main):
        if c.lower() == "static" and pat.match(t.strip()):
            return h, t.strip()
    return None, None


def verify_clock(hwnd_main, scale, label):
    h_clk, txt = find_clock_static(hwnd_main)
    assert h_clk is not None, f"[{label}] Reloj no visible en encabezado"
    rc = get_rect(h_clk)
    tw, th = measure_text_extent(h_clk, txt)
    bw, bh = rc[2] - rc[0], rc[3] - rc[1]
    assert bw >= tw - 1, f"[{label}] Reloj recortado: '{txt}' bw={bw} < tw={tw}"
    print(f"  [OK Reloj {label}] '{txt}' rect={bw}x{bh}px (tw={tw}px)", flush=True)
    return txt


def run_suite(label, exe_path):
    print(f"\n=== Ejecutando prueba T19 en {label}: {exe_path} ===", flush=True)
    assert os.path.exists(exe_path), f"No existe ejecutable: {exe_path}"
    work_dir = os.path.dirname(exe_path)
    with tempfile.TemporaryDirectory(prefix=f"cafeteria_t19_{label.lower()}_", ignore_cleanup_errors=True) as data_dir:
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
            init_edits = sorted(
                [(h, get_rect(h)) for (h, c, _t) in enum_children(hwnd_init) if c.lower() == "edit" and user32.IsWindowVisible(h)],
                key=lambda x: x[1][1],
            )
            for (h, _r), text in zip(init_edits, ["Dueno T19", OWNER_USER, "dueno@t19.local", OWNER_PASS, OWNER_PASS]):
                set_edit_text(h, text)
            btn_init = next(h for (h, c, _t) in enum_children(hwnd_init) if c.lower() == "button" and user32.IsWindowVisible(h))
            click_button(btn_init)
            hwnd_m1, _ = wait_for_window(p1.pid, "Cafetería ITCH II", exclude=("Primer Inicio",), timeout=15.0)
            user32.PostMessageW(hwnd_m1, WM_CLOSE, 0, 0)
            p1.wait(timeout=8)

            seed_db(db_path, now_str)

            # 2. Sesión principal
            p2, hwnd_main = login_window(exe_path, work_dir, env)
            procs.append(p2)
            scale = get_window_scale(hwnd_main)

            # Abrir turno
            set_profile_touch(hwnd_main, False)
            set_client_logical_size(hwnd_main, 1200, 720)
            time.sleep(0.35)
            verify_clock(hwnd_main, scale, f"{label} Estándar 1200x720")
            set_client_logical_size(hwnd_main, 960, 600)
            time.sleep(0.35)
            verify_clock(hwnd_main, scale, f"{label} Estándar 960x600")
            set_client_logical_size(hwnd_main, 1200, 720)
            time.sleep(0.3)

            click_sidebar_section(hwnd_main, "Caja y Reportes")
            click_subnav(hwnd_main, "Caja y turnos")
            time.sleep(0.35)
            open_edit = [h for (h, c, _t) in visible(hwnd_main) if c.lower() == "edit"][0]
            set_edit_text(open_edit, "500.00")
            btn_open = next(h for (h, c, t) in visible(hwnd_main) if c.lower() == "button" and "Abrir Turno de Caja" in t)
            post_click_button(btn_open)
            wait_messagebox_close(p2.pid, "Turno Abierto", "Aceptar")

            # 3. Verificar botón Agregar deshabilitado (gris) en Estándar y Táctil, y recuperación al reabastecer
            for prof_name, want_touch in (("Estándar", False), ("Táctil", True)):
                set_profile_touch(hwnd_main, want_touch)
                set_client_logical_size(hwnd_main, 1200, 720)
                time.sleep(0.4)
                click_sidebar_section(hwnd_main, "Punto de Venta")
                click_subnav(hwnd_main, "Catálogo visual")
                time.sleep(0.45)

                disabled_adds = [
                    h for (h, c, t) in visible(hwnd_main)
                    if c.lower() == "button" and norm(t) == "Agregar" and not user32.IsWindowEnabled(h)
                ]
                assert disabled_adds, f"[{label} {prof_name}] No se encontró botón Agregar deshabilitado para producto Agotado"
                rgb_dis = sample_button_bg_rgb(disabled_adds[0], scale)
                assert is_gray_disabled(rgb_dis), (
                    f"[{label} {prof_name}] Botón Agregar deshabilitado debe ser gris (ColorBorderSubtle), obtenido RGB={rgb_dis}"
                )
                print(f"  [OK Agregar deshabilitado {label} {prof_name}] RGB={rgb_dis} (gris)", flush=True)

            # Reabastecer el producto agotado en BD y recargar Catálogo visual para verificar que recupera estilo rojo
            con = sqlite3.connect(db_path)
            con.execute("UPDATE ingredients SET current_stock = 10 WHERE id = 'ing-t19-out'")
            con.commit()
            con.close()
            click_subnav(hwnd_main, "Venta")
            time.sleep(0.3)
            click_subnav(hwnd_main, "Catálogo visual")
            time.sleep(0.45)
            disabled_after = [
                h for (h, c, t) in visible(hwnd_main)
                if c.lower() == "button" and norm(t) == "Agregar" and not user32.IsWindowEnabled(h)
            ]
            assert not disabled_after, f"[{label}] Tras reabastecer aún hay botón Agregar deshabilitado"
            enabled_adds = [
                h for (h, c, t) in visible(hwnd_main)
                if c.lower() == "button" and norm(t) == "Agregar" and user32.IsWindowEnabled(h)
            ]
            assert len(enabled_adds) >= 5, f"[{label}] Se esperaban >= 5 botones Agregar habilitados, encontrados {len(enabled_adds)}"
            rgb_en = sample_button_bg_rgb(enabled_adds[-1], scale)
            assert is_brand_red(rgb_en), f"[{label}] Tras reabastecer Agregar debe recuperar color marca, obtenido RGB={rgb_en}"
            print(f"  [OK Agregar recuperado {label} Táctil] RGB={rgb_en} (marca)", flush=True)

            # 4. Verificar dimensiones de Táctil: sidebar, subnav, Agregar, + / -, barra Venta y líneas en 960x600
            verify_clock(hwnd_main, scale, f"{label} Táctil 1200x720")

            # Sidebar Táctil
            sec_labels = ["Punto de Venta", "Inventario", "Caja y Reportes", "BackOffice"]
            sec_btns = [find_btn(hwnd_main, s) for s in sec_labels]
            assert all(sec_btns), f"[{label}] Faltan botones de sidebar: {sec_labels}"
            sidebar_hwnd = user32.GetParent(sec_btns[0])
            sb_rc = get_rect(sidebar_hwnd)
            # B29b: en Táctil la barra lateral crece con el factor Táctil (1,25 al 100 %, 1 al 125 %);
            # sus unidades lógicas son escala × factor. El rango no cambia.
            sb_unit = scale * touch_factor(scale)
            sb_w_log = (sb_rc[2] - sb_rc[0]) / sb_unit
            print(f"  [MEDIDA Sidebar Táctil {label}] ancho={sb_w_log:.1f} log ({sb_rc[2] - sb_rc[0]} px)", flush=True)
            assert 88.0 - 0.5 <= sb_w_log <= 112.0 + 0.5, f"[{label}] Sidebar Táctil fuera de 88..112 log: {sb_w_log:.1f}"
            for s, hb in zip(sec_labels, sec_btns):
                rc = get_rect(hb)
                bw_log = (rc[2] - rc[0]) / sb_unit
                bh_log = (rc[3] - rc[1]) / sb_unit
                assert bh_log >= 80.0 - 0.5, f"[{label}] Cuadro sidebar '{s}' alto {bh_log:.1f} < 80 log"
                print(f"    sidebar '{s}': {bw_log:.1f}x{bh_log:.1f} log", flush=True)

            # Botón Agregar en Catálogo visual >= 64x64 log y botones +/- en carrito >= 64x64 log
            rc_add = get_rect(enabled_adds[0])
            add_w_log = (rc_add[2] - rc_add[0]) / scale
            add_h_log = (rc_add[3] - rc_add[1]) / scale
            assert add_w_log >= 64.0 - 0.5 and add_h_log >= 64.0 - 0.5, (
                f"[{label}] Agregar en Catálogo Táctil bajo 64x64 log: {add_w_log:.1f}x{add_h_log:.1f}"
            )
            click_button(enabled_adds[0])
            time.sleep(0.3)
            click_button(enabled_adds[1])
            time.sleep(0.3)
            click_button(enabled_adds[2])
            time.sleep(0.3)
            click_button(enabled_adds[3])
            time.sleep(0.35)

            btn_plus_cat = find_btn(hwnd_main, "+", enabled_only=True)
            btn_minus_cat = find_btn(hwnd_main, "−", enabled_only=True)
            assert btn_plus_cat and btn_minus_cat, f"[{label}] Faltan botones '+'/'−' en líneas del carrito del Catálogo Táctil"
            for sym, hb in (("−", btn_minus_cat), ("+", btn_plus_cat)):
                rc = get_rect(hb)
                assert (rc[2] - rc[0]) / scale >= 64.0 - 0.5 and (rc[3] - rc[1]) / scale >= 64.0 - 0.5, (
                    f"[{label}] Botón '{sym}' del carrito bajo 64x64 log"
                )
            click_button(btn_plus_cat)
            time.sleep(0.3)
            # Confirmar que sumó 1 (ahora 5 artículos)
            count_texts = [t for (_h, c, t) in visible(hwnd_main) if c.lower() == "static" and "artículos en carrito" in t]
            assert any("5 artículos" in t for t in count_texts), f"[{label}] '+' en Catálogo no sumó: {count_texts}"

            # Ir a Venta y verificar orden fijo de barra de acciones y >= 64 log
            click_subnav(hwnd_main, "Venta")
            time.sleep(0.4)
            for name in ("Cobrar", "Efectivo", "Tarjeta", "Transferencia",
                         "Editar cantidad", "Editar nota", "Quitar línea", "Cancelar pedido", "Más acciones"):
                hb = find_btn(hwnd_main, name)
                assert hb is not None, f"[{label}] Botón '{name}' no encontrado en Venta Táctil"
                rc = get_rect(hb)
                wl, hl = (rc[2] - rc[0]) / scale, (rc[3] - rc[1]) / scale
                assert wl >= 64.0 - 0.5 and hl >= 64.0 - 0.5, f"[{label}] Botón '{name}' bajo 64 log: {wl:.1f}x{hl:.1f}"

            # Verificar orden estable de la barra inferior (izq->der, arriba->abajo)
            bar_order = ["Editar cantidad", "Editar nota", "Quitar línea", "Cancelar pedido", "Más acciones"]
            coords = [(name, get_rect(find_btn(hwnd_main, name))) for name in bar_order]
            sorted_coords = sorted(coords, key=lambda x: (round(x[1][1] / max(1, to_px(20, scale))), x[1][0]))
            assert [n for n, _ in sorted_coords] == bar_order, (
                f"[{label}] Orden alterado en barra de acciones: {[n for n, _ in sorted_coords]}"
            )

            # Medir cuántas líneas completas del carrito se ven en 960x600 Táctil
            set_client_logical_size(hwnd_main, 960, 600)
            time.sleep(0.45)
            verify_clock(hwnd_main, scale, f"{label} Táctil 960x600")
            lvs = [h for (h, c, _t) in visible(hwnd_main) if c.lower() == "syslistview32"]
            assert lvs, f"[{label}] No hay lista de carrito en Venta 960x600 Táctil"
            lv = lvs[0]
            item_cnt = send_msg(lv, LVM_GETITEMCOUNT, 0, 0)
            _, lv_ch = get_client_size(lv)
            vis_full = 0
            for idx in range(item_cnt):
                _l, it_t, _r, it_b = get_list_item_rect(lv, idx)
                if it_t >= 0 and it_b <= lv_ch:
                    vis_full += 1
            print(f"  [MEDIDA Venta 960x600 Táctil {label}] list_ch={lv_ch}px, items={item_cnt}, filas_completas_visibles={vis_full}", flush=True)
            lv_rc = get_rect(lv)
            btn_add_rc = get_rect(find_btn(hwnd_main, "Agregar al Carrito"))
            bar_ys = {n: (get_rect(find_btn(hwnd_main, n))[1], get_rect(find_btn(hwnd_main, n))[3]) for n in bar_order}
            print(f"    [DIAG 960x600] lv_rc={lv_rc} btn_add_rc={btn_add_rc} bar_ys={bar_ys}", flush=True)
            assert vis_full >= 3, f"[{label}] Venta 960x600 Táctil muestra solo {vis_full} filas completas (< 3)"

            # 5. Probar pago directo Tarjeta -> abre CheckoutDialog con Tarjeta + cargo y se puede cancelar
            set_client_logical_size(hwnd_main, 1200, 720)
            time.sleep(0.35)
            post_click_button(find_btn(hwnd_main, "Tarjeta"))
            hwnd_chk, _ = wait_for_window(p2.pid, "Cobro de Venta", timeout=8.0)
            time.sleep(0.3)
            chk_statics = [t for (_h, c, t) in visible(hwnd_chk) if c.lower() == "static" and t]
            assert any("Pago con tarjeta" in t for t in chk_statics), f"[{label}] Pago directo Tarjeta no abrió en modo Tarjeta: {chk_statics}"
            assert any("Cargo por pago con tarjeta" in t for t in chk_statics), f"[{label}] Pago directo Tarjeta no mostró cargo previo: {chk_statics}"
            post_click_button(find_btn(hwnd_chk, "Cancelar"))
            time.sleep(0.35)

            # Probar pago directo Transferencia -> abre CheckoutDialog con Transferencia
            post_click_button(find_btn(hwnd_main, "Transferencia"))
            hwnd_chk2, _ = wait_for_window(p2.pid, "Cobro de Venta", timeout=8.0)
            time.sleep(0.3)
            chk_statics2 = [t for (_h, c, t) in visible(hwnd_chk2) if c.lower() == "static" and t]
            assert any("Pago por transferencia" in t for t in chk_statics2), f"[{label}] Pago directo Transferencia no abrió en modo Transferencia: {chk_statics2}"
            post_click_button(find_btn(hwnd_chk2, "Cancelar"))
            time.sleep(0.35)

            # Probar pago directo Efectivo -> abre CheckoutDialog con Efectivo, confirma venta y guarda en SQLite
            post_click_button(find_btn(hwnd_main, "Efectivo"))
            hwnd_chk3, _ = wait_for_window(p2.pid, "Cobro de Venta", timeout=8.0)
            time.sleep(0.3)
            chk_statics3 = [t for (_h, c, t) in visible(hwnd_chk3) if c.lower() == "static" and t]
            assert any("Monto en efectivo recibido" in t for t in chk_statics3), f"[{label}] Pago directo Efectivo no mostró campo efectivo: {chk_statics3}"
            btn_conf = next(h for (h, c, t) in visible(hwnd_chk3) if c.lower() == "button" and "Confirmar Venta" in t)
            post_click_button(btn_conf)
            hwnd_tkt, _ = wait_for_window(p2.pid, "Venta Registrada", timeout=10.0)
            time.sleep(0.25)
            btn_close_tkt = next(
                (h for (h, c, t) in visible(hwnd_tkt) if c.lower() == "button" and ("Ahora no" in t or "Cerrar" in t)),
                None,
            )
            assert btn_close_tkt is not None, "Botón de cierre de ticket no encontrado"
            post_click_button(btn_close_tkt)
            time.sleep(0.4)

            con = sqlite3.connect(db_path)
            sales_cnt = con.execute("SELECT COUNT(*) FROM sales").fetchone()[0]
            pay_method = con.execute("SELECT payment_method FROM payment_records LIMIT 1").fetchone()[0]
            con.close()
            assert sales_cnt == 1 and pay_method == "EFECTIVO", f"[{label}] Venta directa Efectivo no persistió: cnt={sales_cnt}, method={pay_method}"
            print(f"  [OK Pago directo {label}] Tarjeta (con cargo), Transferencia y Efectivo (venta confirmada) verificados.", flush=True)

            user32.PostMessageW(hwnd_main, WM_CLOSE, 0, 0)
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
    ensure_no_app_running()
    run_suite("Release", RELEASE_EXE)
    if "--release-only" in sys.argv:
        print("\n[EXITO] Prueba T19 superada en Release.", flush=True)
        return
    ensure_no_app_running()
    run_suite("Debug", DEBUG_EXE)
    print("\n[EXITO TOTAL] Prueba T19 superada en Release y Debug.", flush=True)


if __name__ == "__main__":
    main()
