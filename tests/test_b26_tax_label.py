#!/usr/bin/env python3
"""
test_b26_tax_label.py - Prueba GUI del bloque B26: «+ imp.» junto al precio de cada producto con impuesto.

Ejecutable real (Release), SQLite aislado (CAFETERIA_DATA_DIR), CAFETERIA_UPDATE_CHECK=0. Lee las etiquetas de la
interfaz (no solo capturas) en Venta, Catálogo visual y Productos y recetas, en Estándar y Táctil, en pantalla completa
y con la ventana de 960x600 lógicos. Sembrado: un producto con el IVA 16 % de su categoría, uno exento (tasa 0) y uno sin
impuesto.
 1. Modo incluido (el de siempre): ninguna pantalla muestra «+ imp.».
 2. Modo agregado: el producto con impuesto lleva «+ imp.»; el exento y el que no tiene impuesto no la llevan; el
    nombre y el precio no se cortan; en Productos la etiqueta del campo dice «Precio ($) + imp.:» o «Precio sin imp. ($):».
 3. Cambio de tasa a 0 y de vuelta sin reiniciar: al volver a la pantalla la etiqueta se actualiza.
 4. Cambio de modo a incluido: la etiqueta desaparece al volver a la pantalla.
Las capturas quedan en qa_visual/b26/ (o en B26_QA_DIR).
"""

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
    user32,
    WM_CLOSE,
    ensure_supported_system_dpi,
    ensure_no_app_running,
    format_dpi_info,
    enum_children,
    get_text,
    set_client_logical_size,
    wait_for_window,
    set_edit_text,
    click_button,
    select_list_row,
)
from test_t18_visual_catalog import (
    visible,
    db_one,
    login_window,
    set_profile_touch,
    search_for,
    card_info,
    assert_state_ok,
    click_sidebar_section,
    click_subnav,
)
import test_t18_visual_catalog as t18
import test_t11_products_recipes as t11
import test_b21_manual_discount as b21

QA_DIR = os.environ.get("B26_QA_DIR") or os.path.join(REPO_ROOT, "qa_visual", "b26")
t18.QA_DIR = QA_DIR

OWNER_USER, OWNER_PASS = "dueno_b26", "ClaveB26!2026"
TAG = "+ imp."
TAXED, EXEMPT, FREE = "Cafe Gravado B26", "Pan Exento B26", "Agua Libre B26"


def seed(db_path, now_str):
    con = sqlite3.connect(db_path)
    try:
        cur = con.cursor()
        for pid, sku, name, cat, price in (("p-gra", "B26-GR", TAXED, "Bebidas", 3500),
                                           ("p-exe", "B26-EX", EXEMPT, "Exentos", 1850),
                                           ("p-lib", "B26-LI", FREE, "Agua", 1200)):
            cur.execute("INSERT INTO products (id, sku, barcode, name, category, price_cents, is_prepared, is_active, is_combo, created_at) "
                        "VALUES (?, ?, NULL, ?, ?, ?, 0, 1, 0, ?)", (pid, sku, name, cat, price, now_str))
        cur.execute("INSERT INTO taxes (id, name, rate_bp, is_active, created_at, updated_at) VALUES ('t-iva', 'IVA', 1600, 1, ?, ?)", (now_str, now_str))
        cur.execute("INSERT INTO taxes (id, name, rate_bp, is_active, created_at, updated_at) VALUES ('t-exe', 'Exento', 0, 1, ?, ?)", (now_str, now_str))
        cur.execute("INSERT INTO category_tax_defaults (category, tax_id) VALUES ('Bebidas', 't-iva')")
        cur.execute("INSERT INTO category_tax_defaults (category, tax_id) VALUES ('Exentos', 't-exe')")
        con.commit()
    finally:
        con.close()


def sql(db_path, statement, args=()):
    con = sqlite3.connect(db_path)
    try:
        con.execute(statement, args)
        con.commit()
    finally:
        con.close()


def goto(hwnd, section, sub):
    click_sidebar_section(hwnd, section)
    time.sleep(0.25)
    click_subnav(hwnd, sub)
    time.sleep(0.8)


def away_and_back(hwnd, section, sub):
    """Las pantallas se recrean al navegar: salir a otra sección y volver lee el estado nuevo sin reiniciar."""
    goto(hwnd, "Caja y Reportes", "Caja y turnos")
    goto(hwnd, section, sub)


def venta_label(hwnd, product):
    """Texto del producto elegido en la lista de Venta tras buscarlo (la lista lleva el precio con su etiqueta)."""
    set_edit_text(t18.search_field(hwnd), product)
    click_button(t18.find_button(hwnd, "Buscar"))
    time.sleep(0.9)
    found = [get_text(h) for (h, c, t) in enum_children(hwnd) if user32.IsWindowVisible(h) and product in get_text(h)]
    found = [f for f in found if "$" in f]
    dump = [(c, t, get_text(h)) for (h, c, t) in enum_children(hwnd) if user32.IsWindowVisible(h) and c.lower() not in ("static",)]
    assert found, f"Venta: ningún control visible con «{product}» y precio; controles: {dump}"
    return found[0]


def check_cards(hwnd, touch, plus_taxed, name, shot):
    for product, expect in ((TAXED, plus_taxed), (EXEMPT, False), (FREE, False)):
        search_for(hwnd, product)   # una sola tarjeta por búsqueda: en pantallas chicas no caben las tres a la vez
        _btn, texts = card_info(hwnd, product[:12])
        joined = " | ".join(t.replace("\n", " ") for t in texts)
        assert any("$" in t for t in texts), f"{name}: la tarjeta de {product} no muestra precio: {joined}"
        assert (TAG in joined) == expect, f"{name}: «{product}» esperaba etiqueta={expect}: {joined}"
        assert any(t.replace("\n", " ").startswith(product[:12]) for t in texts), f"{name}: nombre de {product} no visible: {joined}"
    search_for(hwnd, "B26")
    assert_state_ok(hwnd, name, shot, expect_cards=True)


def check_venta(hwnd, plus_taxed, name):
    for product, expect in ((TAXED, plus_taxed), (EXEMPT, False), (FREE, False)):
        text = venta_label(hwnd, product)
        assert (TAG in text) == expect, f"{name}: Venta «{product}» esperaba etiqueta={expect}: {text}"
        assert re.search(r"\$\d+\.\d{2}", text), f"{name}: Venta sin precio completo: {text}"
    set_edit_text(t18.search_field(hwnd), "")
    click_button(t18.find_button(hwnd, "Buscar"))
    time.sleep(0.4)


def product_rows(hwnd):
    pc = t11.locate_products_controls(hwnd)
    rows = t11.read_list_rows(pc["list"], 5)
    return pc, {r[0]: r for r in rows}


def check_products(hwnd, plus_taxed, name):
    pc, rows = product_rows(hwnd)
    order = [r[0] for r in t11.read_list_rows(pc["list"], 5)]
    for product, expect in ((TAXED, plus_taxed), (EXEMPT, False), (FREE, False)):
        assert product in rows, f"{name}: Productos no lista «{product}»: {sorted(rows)}"
        price = rows[product][2]
        assert (TAG in price) == expect, f"{name}: Productos «{product}» precio «{price}», esperaba etiqueta={expect}"
        assert re.search(r"\$?\d+\.\d{2}", price), f"{name}: precio incompleto «{price}»"
        select_list_row(pc["list"], order.index(product))
        time.sleep(0.4)
        pc2 = t11.locate_products_controls(hwnd)
        labels = [t for (h, c, t) in enum_children(hwnd) if user32.IsWindowVisible(h) and c.lower() == "static" and t.startswith("Precio")]
        assert labels, f"{name}: sin etiqueta «Precio» en el formulario"
        if mode_added(hwnd):
            want = "Precio ($) + imp.:" if expect else "Precio sin imp. ($):"
        else:
            want = "Precio ($):"
        assert labels[0] == want, f"{name}: etiqueta del campo «{labels[0]}», esperaba «{want}» ({product})"
        del pc2


_MODE = {"added": False}


def mode_added(_hwnd):
    return _MODE["added"]


def run_pass(touch, fullscreen, size):
    prof = "Táctil" if touch else "Estándar"
    where = "pantalla completa" if fullscreen else f"{size[0]}x{size[1]}"
    label = f"{prof}, {where}"
    tag = f"{'tactil' if touch else 'estandar'}_{'full' if fullscreen else str(size[0])}"
    print(f"\n=== B26 en Release, {label} ===", flush=True)
    exe_path = RELEASE_EXE
    assert os.path.exists(exe_path), f"No existe ejecutable: {exe_path}"
    work_dir = os.path.dirname(exe_path)
    with tempfile.TemporaryDirectory(prefix="cafeteria_b26_", ignore_cleanup_errors=True) as data_dir:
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
            for h, text in zip(b21.sorted_edits(hwnd_init), ["Dueno B26", OWNER_USER, "dueno@b26.local", OWNER_PASS, OWNER_PASS]):
                set_edit_text(h, text)
            click_button(next(h for (h, c, _t) in visible(hwnd_init) if c.lower() == "button"))
            hwnd_m1, _ = wait_for_window(p1.pid, "Cafetería ITCH II", exclude=("Primer Inicio",), timeout=15.0)
            user32.PostMessageW(hwnd_m1, WM_CLOSE, 0, 0)
            p1.wait(timeout=8)
            seed(db_path, now_str)
            if fullscreen:
                with open(os.path.join(data_dir, "station_fullscreen.cfg"), "w", encoding="utf-8") as f:
                    f.write("fullscreen\n")
            with open(os.path.join(data_dir, "station_profile.cfg"), "w", encoding="utf-8") as f:
                f.write("touch\n" if touch else "standard\n")

            p2, hwnd = login_window(exe_path, work_dir, env, OWNER_USER, OWNER_PASS)
            procs.append(p2)
            if not fullscreen:
                set_profile_touch(hwnd, touch)
                set_client_logical_size(hwnd, size[0], size[1], x_log=16, y_log=16)
                time.sleep(0.5)
            assert db_one(db_path, "SELECT price_tax_mode FROM tax_settings") == "INCLUDED"
            _MODE["added"] = False

            def all_screens(plus_taxed, step):
                goto(hwnd, "Punto de Venta", "Venta")
                check_venta(hwnd, plus_taxed, f"{step} Venta {label}")
                goto(hwnd, "Punto de Venta", "Catálogo visual")
                check_cards(hwnd, touch, plus_taxed, f"{step} Catálogo {label}", f"{tag}_{step.split()[0]}_catalogo.png")
                t11.open_inventory_sub(hwnd, "Productos y recetas")
                check_products(hwnd, plus_taxed, f"{step} Productos {label}")
                t18.capture_window_img(hwnd, os.path.join(QA_DIR, f"{tag}_{step.split()[0]}_productos.png"))

            os.makedirs(QA_DIR, exist_ok=True)
            # 1. Incluido: nada cambia
            all_screens(False, "1-incluido")

            # 2. Agregado
            sql(db_path, "UPDATE tax_settings SET price_tax_mode = 'ADDED'")
            _MODE["added"] = True
            away_and_back(hwnd, "Punto de Venta", "Venta")
            all_screens(True, "2-agregado")

            # 3. La tasa del producto con impuesto pasa a 0 (y vuelve) sin reiniciar
            sql(db_path, "UPDATE taxes SET rate_bp = 0 WHERE id = 't-iva'")
            away_and_back(hwnd, "Punto de Venta", "Venta")
            all_screens(False, "3-tasa0")
            sql(db_path, "UPDATE taxes SET rate_bp = 1600 WHERE id = 't-iva'")
            away_and_back(hwnd, "Punto de Venta", "Venta")
            all_screens(True, "3-tasa16")

            # 4. De vuelta a incluido
            sql(db_path, "UPDATE tax_settings SET price_tax_mode = 'INCLUDED'")
            _MODE["added"] = False
            away_and_back(hwnd, "Punto de Venta", "Venta")
            all_screens(False, "4-incluido")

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
    print("\n[EXITO TOTAL] Prueba B26 superada en Release (Estándar y Táctil, pantalla completa, 960x600 y 1200x720).", flush=True)


if __name__ == "__main__":
    main()
