#!/usr/bin/env python3
"""
test_b22_taxes_invoice_data.py - Prueba GUI del bloque B22: impuestos configurables y datos para facturar.

Ejecutable real, SQLite aislado (CAFETERIA_DATA_DIR), CAFETERIA_UPDATE_CHECK=0, en Release y Debug y en los perfiles
Estándar y Táctil (cada combinación con sus propios datos). Verifica:
 1. Sin datos fiscales, el ticket de una venta sale como siempre (sin identificador ni líneas de impuesto).
 2. «Datos fiscales e impuestos» (Configuración): capturar el negocio, crear impuestos, el del cargo por tarjeta y el
    de una categoría; un impuesto en uso no se desactiva; cambiar su tasa se advierte y se puede cancelar.
 3. Asignar impuesto y claves a un producto y, desde Combos, a un combo (diálogo medido a 960x600); vender y ver
    los impuestos y «Sin desglose» en el ticket.
 4. «Datos para facturar» desde el historial: vista previa, guardar CSV y JSON, imprimir (impresora ausente: aviso).
 5. Reportes: «Impuestos», columnas «Base» e «Impuesto» por día y los datos para facturar de un rango.
Los diálogos se miden a 960x600. Las capturas quedan en qa_visual/b22/ (o en B22_QA_DIR). No se imprime nada real.
"""

import json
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
    get_text,
    measure_text_extent,
    get_class,
    get_window_scale,
    min_px,
)
from fullscreen_layout_lib import select_list_row, read_listview_texts
from test_t18_visual_catalog import (
    visible,
    statics_of,
    find_button,
    db_one,
    db_rows,
    wait_messagebox_and_read,
    login_window,
    set_profile_touch,
    get_edit_text,
    search_field,
    add_from_card,
)
import test_t18_visual_catalog as t18
import test_b21_manual_discount as b21

QA_DIR = os.environ.get("B22_QA_DIR") or os.path.join(REPO_ROOT, "qa_visual", "b22")
b21.QA_DIR = QA_DIR   # las capturas de diálogos comprobados con las funciones de B21 van a la carpeta de B22

OWNER_USER, OWNER_PASS = "dueno_b22", "ClaveB22!2026"
FISCAL = ["RFC", "ÑAÑ&010101AB1", "Cafetería La Peña, S.A.", "601 General", "Av. Tecnológico 1", "96536"]
FISCAL_BUTTON = "Datos fiscales e impuestos..."


# ----------------------------------------------------------------------------------------------- utilidades

def norm(t):
    return " ".join(t.split())


def all_text(hwnd):
    return norm(" ".join(statics_of(hwnd)))


def dialog(pid, title, timeout=8.0):
    """Ventana visible con ese título exacto."""
    t0 = time.time()
    while time.time() - t0 < timeout:
        for (w, t) in find_windows_by_pid(pid):
            if t == title:
                time.sleep(0.35)
                return w
        time.sleep(0.1)
    raise AssertionError(f"No apareció la ventana «{title}»: {[t for (_w, t) in find_windows_by_pid(pid)]}")


def closed(pid, title, timeout=8.0):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if not any(t == title for (_w, t) in find_windows_by_pid(pid)):
            time.sleep(0.35)
            return
        time.sleep(0.1)
    raise AssertionError(f"La ventana «{title}» no se cerró")


def edits_in_order(hwnd):
    """Campos visibles de arriba abajo y de izquierda a derecha."""
    items = [(get_rect(h), h) for (h, c, _t) in visible(hwnd) if c.lower() == "edit"]
    items.sort(key=lambda x: (round(x[0][1] / 20), x[0][0]))
    return [h for _r, h in items]


def combos_of(hwnd):
    items = [(get_rect(h), h) for (h, c, t) in visible(hwnd) if "combobox" in c.lower() or t == "comboBox"]
    items.sort(key=lambda x: (x[0][1], x[0][0]))
    return [h for _r, h in items]


def choose_item(pid, combo, index, count):
    """Elige el renglón `index` de `count`. La lista nativa (Estándar) se maneja con mensajes de Windows, que no
    dependen del cursor; la de Táctil se abre con un clic y se toca el renglón (todos visibles)."""
    from ctypes import wintypes
    import ctypes
    if get_class(combo).lower() == "combobox":
        assert send_msg(combo, 0x0146, 0, 0) == count, f"La lista tiene {send_msg(combo, 0x0146, 0, 0)} renglones, no {count}"
        send_msg(combo, 0x014E, index, 0)                                           # CB_SETCURSEL
        command = (1 << 16) | (user32.GetDlgCtrlID(combo) & 0xFFFF)                  # CBN_SELCHANGE
        send_msg(user32.GetParent(combo), 0x0111, command, combo)                    # WM_COMMAND
        assert send_msg(combo, 0x0147, 0, 0) == index, "La selección no quedó aplicada"
        time.sleep(0.4)
        return
    known = {w for (w, _t) in find_windows_by_pid(pid)}
    r = get_rect(combo)
    lp = (((r[3] - r[1]) // 2) << 16) | (max(4, (r[2] - r[0]) - 12) & 0xFFFF)
    user32.PostMessageW(combo, 0x0201, 1, lp)
    time.sleep(0.05)
    user32.PostMessageW(combo, 0x0202, 0, lp)
    popup = None
    for _ in range(40):
        popup = next((w for (w, _t) in find_windows_by_pid(pid) if w not in known), None)
        if popup is not None:
            break
        time.sleep(0.05)
    assert popup is not None, "El desplegable no abrió"
    time.sleep(0.2)
    target = next((h for (h, _c, _t) in enum_children(popup) if user32.IsWindowVisible(h)), popup)
    rc = wintypes.RECT()
    user32.GetClientRect(target, ctypes.byref(rc))
    width, height = max(10, rc.right - rc.left), max(30, rc.bottom - rc.top)
    point = (int((index + 0.5) * height / count) << 16) | ((width // 2) & 0xFFFF)
    for msg, wp in ((0x0200, 0), (0x0201, 1), (0x0202, 0)):
        user32.PostMessageW(target, msg, wp, point)
        time.sleep(0.05)
    for _ in range(30):
        if not user32.IsWindowVisible(popup):
            break
        time.sleep(0.05)
    time.sleep(0.3)


def lists_of(hwnd):
    return [h for (h, c, _t) in visible(hwnd) if c.lower() == "syslistview32"]


def list_data(hwnd_list):
    res = read_listview_texts(hwnd_list, max_rows=40)
    assert len(res) == 6, f"No se pudo leer la lista: {res}"
    return res[0], res[2]


def goto(hwnd, section, sub):
    click_sidebar_section(hwnd, section)
    time.sleep(0.25)
    click_subnav(hwnd, sub)
    time.sleep(0.8)


def wait_until(cond, desc, timeout=8.0, interval=0.05):
    t0 = time.time()
    last = None
    while time.time() - t0 < timeout:
        last = cond()
        if last:
            return last
        time.sleep(interval)
    raise AssertionError(f"Tiempo agotado ({timeout}s) esperando: {desc}")


def add_product_from_catalog(hwnd, name, expected_count, timeout=8.0):
    """Busca `name`, espera a que la única tarjeta visible corresponda a `name`, toca «Agregar» y espera el conteo."""
    field = wait_until(lambda: next((h for (h, c, _t) in visible(hwnd) if c.lower() == "edit"), None),
                       f"campo de búsqueda en Catálogo visual ({name})", timeout=timeout)
    set_edit_text(field, name)

    def matching_add_button():
        adds = t18.buttons_list(hwnd, "Agregar")
        if len(adds) != 1:
            return None
        card = user32.GetParent(adds[0])
        card_texts = [t for (_h, c, t) in visible(card) if c.lower() == "static" and t]
        if any(name in t for t in card_texts):
            return adds[0]
        return None

    btn_add = wait_until(matching_add_button, f"tarjeta única de «{name}»", timeout=timeout)
    click_button(btn_add)

    def cart_updated():
        try:
            return t18.count_text(hwnd) == expected_count
        except AssertionError:
            return False

    wait_until(cart_updated, f"conteo del carrito == {expected_count} tras agregar «{name}»", timeout=timeout)


def sell(pid, hwnd, names, method):
    goto(hwnd, "Punto de Venta", "Catálogo visual")
    wait_until(lambda: t18.buttons_list(hwnd, "Agregar"), "tarjetas iniciales en Catálogo visual", timeout=8.0)
    for idx, name in enumerate(names, 1):
        add_product_from_catalog(hwnd, name, idx, timeout=8.0)
    set_edit_text(search_field(hwnd), "")
    wait_until(lambda: len(t18.buttons_list(hwnd, "Agregar")) >= 2, "restaurar catálogo tras limpiar búsqueda", timeout=8.0)
    hwnd_chk = b21.checkout(pid, hwnd, method)
    btn = wait_until(
        lambda: next((h for (h, c, t) in visible(hwnd_chk) if c.lower() == "button" and t.startswith("Confirmar Venta")), None),
        "botón Confirmar Venta",
        timeout=8.0,
    )
    post_click_button(btn)
    hwnd_tkt, _ = wait_for_window(pid, "Venta Registrada", timeout=8.0)
    text = wait_until(
        lambda: (lambda s: s if "TOTAL:" in s else None)(
            "\n".join(get_edit_text(h) for (h, c, _t) in enum_children(hwnd_tkt) if c.lower() == "edit")
        ),
        "texto completo del ticket en Venta Registrada",
        timeout=8.0,
    )
    btn_close = wait_until(
        lambda: next((h for (h, c, t) in enum_children(hwnd_tkt) if c.lower() == "button" and "Ahora no" in t and user32.IsWindowVisible(h)), None),
        "botón Ahora no en Venta Registrada",
        timeout=8.0,
    )
    click_button(btn_close)
    closed(pid, "Venta Registrada")
    return text


def save_with_native_dialog(pid, hwnd_dialog, button, target):
    post_click_button(find_button(hwnd_dialog, button))
    save = dialog(pid, "Guardar datos para facturar", timeout=10.0)
    time.sleep(0.8)
    edits = [h for (h, c, _t) in enum_children(save) if c.lower() == "edit" and user32.IsWindowVisible(h)]
    assert edits, "El diálogo de guardar no tiene campo de nombre"
    set_edit_text(edits[0], target)
    time.sleep(0.4)
    ok = next(h for (h, c, t) in enum_children(save) if c.lower() == "button" and t.replace("&", "") == "Guardar" and user32.IsWindowVisible(h))
    post_click_button(ok)
    notice = "Guardado: " + os.path.basename(target)   # el aviso de ESTE archivo; el del guardado anterior sigue visible un instante
    t0 = time.time()
    while time.time() - t0 < 8.0 and not (os.path.exists(target) and notice in all_text(hwnd_dialog)):
        time.sleep(0.1)
    assert os.path.exists(target), f"No se guardó {target}"
    assert notice in all_text(hwnd_dialog), f"Aviso de guardado: {all_text(hwnd_dialog)}"


def seed(db_path, now_str):
    con = sqlite3.connect(db_path)
    try:
        cur = con.cursor()
        for pid, sku, name, cat, price in (("p-cafe", "B22-CA", "Café B22", "Bebidas", 3500), ("p-pan", "B22-PA", "Pan B22", "Panadería", 1850),
                                           ("p-reg", "B22-RE", "Regalo B22", "Varios", 1000)):
            cur.execute("INSERT INTO products (id, sku, barcode, name, category, price_cents, is_prepared, is_active, is_combo, created_at) "
                        "VALUES (?, ?, NULL, ?, ?, ?, 0, 1, 0, ?)", (pid, sku, name, cat, price, now_str))
        cur.execute("INSERT INTO products (id, sku, barcode, name, category, price_cents, is_prepared, is_active, is_combo, created_at) "
                    "VALUES ('p-combo', 'B22-CO', NULL, 'Combo B22', 'Varios', 5000, 0, 1, 1, ?)", (now_str,))
        cur.executemany("INSERT INTO combo_items (combo_product_id, component_product_id, quantity) VALUES ('p-combo', ?, 1)",
                        [("p-cafe",), ("p-pan",)])
        cur.execute("UPDATE payment_settings SET card_surcharge_bp = 406, card_surcharge_fixed_cents = 400 WHERE id = 1")
        con.commit()
    finally:
        con.close()


# ----------------------------------------------------------------------------------------------- escenarios

def configure_taxes(pid, hwnd, db_path, touch, tag):
    prof = "Táctil" if touch else "Estándar"
    set_client_logical_size(hwnd, 960, 600, x_log=16, y_log=16)
    time.sleep(0.5)
    goto(hwnd, "BackOffice", "Configuración")
    os.makedirs(QA_DIR, exist_ok=True)
    set_client_logical_size(hwnd, 1200, 720, x_log=16, y_log=16)
    time.sleep(0.5)
    t18.capture_window_img(hwnd, os.path.join(QA_DIR, f"{tag}_configuracion.png"))
    set_client_logical_size(hwnd, 960, 600, x_log=16, y_log=16)
    time.sleep(0.5)
    post_click_button(find_button(hwnd, FISCAL_BUTTON))
    dlg = dialog(pid, "Datos fiscales e impuestos")

    # Negocio: primero un dato incompleto, después todo
    edits = edits_in_order(dlg)
    assert len(edits) == 6, f"Negocio tiene 6 campos, hay {len(edits)}"
    set_edit_text(edits[0], "RFC")
    click_button(find_button(dlg, "Guardar datos fiscales"))
    time.sleep(0.4)
    assert "razón social" in all_text(dlg), f"Aviso de datos incompletos: {all_text(dlg)}"
    assert db_one(db_path, "SELECT tax_id_label FROM business_fiscal") == ""
    for h, value in zip(edits, FISCAL):
        set_edit_text(h, value)
    click_button(find_button(dlg, "Guardar datos fiscales"))
    time.sleep(0.5)
    row = db_rows(db_path, "SELECT tax_id_label, tax_id, legal_name, tax_regime, address, postal_code FROM business_fiscal")[0]
    assert list(row) == FISCAL, f"Datos fiscales guardados: {row}"
    b21.assert_dialog_ok(dlg, f"Datos fiscales, Negocio {prof}", f"{tag}_fiscal_negocio.png")

    # Impuestos
    click_button(find_button(dlg, "Impuestos"))
    time.sleep(0.5)
    for name, rate in (("IVA", "16"), ("Exento", "0")):
        click_button(find_button(dlg, "Nuevo"))
        time.sleep(0.2)
        fields = edits_in_order(dlg)
        set_edit_text(fields[0], name)
        set_edit_text(fields[1], rate)
        click_button(find_button(dlg, "Agregar"))
        time.sleep(0.5)
    assert db_rows(db_path, "SELECT name, rate_bp FROM taxes ORDER BY name") == [("Exento", 0), ("IVA", 1600)]
    tax_list = lists_of(dlg)[0]
    assert send_msg(tax_list, LVM_GETITEMCOUNT, 0, 0) == 2
    # Cargo por tarjeta: IVA con sus claves
    fields = edits_in_order(dlg)
    set_edit_text(fields[2], "84111506")
    set_edit_text(fields[3], "E48")
    choose_item(pid, combos_of(dlg)[0], 2, 3)   # Sin impuesto, Exento 0 %, IVA 16 %
    click_button(find_button(dlg, "Guardar cargo"))
    time.sleep(0.5)
    saved = db_rows(db_path, "SELECT t.name, s.surcharge_product_key, s.surcharge_unit_key FROM payment_settings s JOIN taxes t ON t.id = s.surcharge_tax_id")
    assert saved == [("IVA", "84111506", "E48")], f"Cargo: {saved} / {all_text(dlg)}"
    b21.assert_dialog_ok(dlg, f"Datos fiscales, Impuestos {prof}", f"{tag}_fiscal_impuestos.png")
    # En uso: no se desactiva
    select_list_row(tax_list, 1, settle=0.4)
    click_button(find_button(dlg, "Desactivar"))
    time.sleep(0.5)
    assert "está en uso" in all_text(dlg) and "cargo por tarjeta" in all_text(dlg), f"Mensaje de uso: {all_text(dlg)}"
    assert db_one(db_path, "SELECT is_active FROM taxes WHERE name = 'IVA'") == 1
    b21.assert_dialog_ok(dlg, f"Datos fiscales, impuesto en uso {prof}", f"{tag}_fiscal_en_uso.png")
    # Cambiar la tasa de un impuesto en uso se advierte; cancelar no cambia nada
    set_edit_text(edits_in_order(dlg)[1], "8")
    post_click_button(find_button(dlg, "Guardar"))
    ask = dialog(pid, "Cambiar la tasa")
    click_button(next(h for (h, c, t) in enum_children(ask) if c.lower() == "button" and t.replace("&", "") == "Cancelar"))
    closed(pid, "Cambiar la tasa")
    assert db_one(db_path, "SELECT rate_bp FROM taxes WHERE name = 'IVA'") == 1600
    if touch:   # el campo de la tasa abre el teclado numérico, dentro del diálogo
        rate_edit = edits_in_order(dlg)[1]
        user32.PostMessageW(rate_edit, 0x0201, 1, (8 << 16) | 8)
        user32.PostMessageW(rate_edit, 0x0202, 0, (8 << 16) | 8)
        time.sleep(0.6)
        listo = find_button(dlg, "Listo")
        keys = [find_button(dlg, k) for k in ("1", "0", ".", "Borrar", "Limpiar", "Listo")]
        field = get_rect(user32.GetParent(rate_edit))
        for k in keys:
            b21.assert_inside(dlg, k, f"Teclado de la tasa {prof}")
            r = get_rect(k)
            assert r[3] <= field[1] or r[1] >= field[3], f"El teclado tapa la fila de la tasa: {r} vs {field}"
        os.makedirs(QA_DIR, exist_ok=True)
        t18.capture_window_img(dlg, os.path.join(QA_DIR, f"{tag}_fiscal_teclado.png"))
        click_button(listo)
        time.sleep(0.4)

    # Categoría «Bebidas» con IVA
    click_button(find_button(dlg, "Por categoría"))
    time.sleep(0.5)
    cat_list = lists_of(dlg)[0]
    _headers, rows = list_data(cat_list)
    assert [r[0] for r in rows] == ["Bebidas", "Panadería", "Varios"], f"Categorías: {rows}"
    select_list_row(cat_list, 0, settle=0.4)
    choose_item(pid, combos_of(dlg)[0], 2, 3)
    click_button(find_button(dlg, "Asignar a la categoría"))
    time.sleep(0.5)
    assert db_rows(db_path, "SELECT c.category, t.name FROM category_tax_defaults c JOIN taxes t ON t.id = c.tax_id") == [("Bebidas", "IVA")]
    b21.assert_dialog_ok(dlg, f"Datos fiscales, Por categoría {prof}", f"{tag}_fiscal_categorias.png")
    click_button(find_button(dlg, "Cerrar"))
    closed(pid, "Datos fiscales e impuestos")
    set_client_logical_size(hwnd, 1200, 720, x_log=16, y_log=16)
    time.sleep(0.4)


def assign_product(pid, hwnd, db_path, touch, tag):
    prof = "Táctil" if touch else "Estándar"
    goto(hwnd, "Inventario", "Productos y recetas")
    products = lists_of(hwnd)[0]
    _headers, rows = list_data(products)
    index = next(i for i, r in enumerate(rows) if r[0] == "Pan B22")
    select_list_row(products, index, settle=0.6)
    # A 960x600: «Guardar», «Dar de baja» e «Impuesto y claves» completos, sin encimarse y con su texto
    set_client_logical_size(hwnd, 960, 600, x_log=16, y_log=16)
    time.sleep(0.6)
    row = [find_button(hwnd, t) for t in ("Guardar", "Dar de baja", "Impuesto y claves...")]
    card = user32.GetParent(row[0])
    for h in row:
        r, c = get_rect(h), get_rect(card)   # el formulario se desplaza en vertical a esta altura: se exige a lo ancho
        assert r[0] >= c[0] and r[2] <= c[2], f"Productos {prof} 960x600: botón fuera del formulario a lo ancho: {r} vs {c}"
        label = max(get_text(h).split("\n"), key=len)
        needed, line_h = measure_text_extent(h, label)
        lines = len(get_text(h).split("\n"))
        assert r[2] - r[0] >= needed, f"Productos {prof} 960x600: «{label}» no cabe en {r[2] - r[0]}px ({needed}px)"
        assert r[3] - r[1] >= lines * line_h, f"Productos {prof} 960x600: «{label}» de {r[3] - r[1]}px para {lines} renglones de {line_h}px"
    for a, b in zip(row, row[1:]):
        assert get_rect(a)[2] <= get_rect(b)[0], f"Productos {prof} 960x600: botones encimados {get_rect(a)} {get_rect(b)}"
    print(f"  [MEDIDA] Productos {prof} 960x600: botones {[(get_rect(h)[2] - get_rect(h)[0], get_rect(h)[3] - get_rect(h)[1]) for h in row]} px", flush=True)
    os.makedirs(QA_DIR, exist_ok=True)
    t18.capture_window_img(hwnd, os.path.join(QA_DIR, f"{tag}_productos_960.png"))
    set_client_logical_size(hwnd, 1200, 720, x_log=16, y_log=16)
    time.sleep(0.5)
    post_click_button(find_button(hwnd, "Impuesto y claves..."))
    dlg = dialog(pid, "Impuesto y claves")
    choose_item(pid, combos_of(dlg)[0], 1, 3)   # Según su categoría, Exento 0 %, IVA 16 %
    fields = edits_in_order(dlg)
    set_edit_text(fields[0], "50181900")
    set_edit_text(fields[1], "H87")
    b21.assert_dialog_ok(dlg, f"Impuesto y claves {prof}", f"{tag}_producto.png")
    click_button(find_button(dlg, "Guardar"))
    closed(pid, "Impuesto y claves")
    saved = db_rows(db_path, "SELECT t.name, p.tax_product_key, p.tax_unit_key FROM products p JOIN taxes t ON t.id = p.tax_id WHERE p.id = 'p-pan'")
    assert saved == [("Exento", "50181900", "H87")], f"Producto: {saved}"
    assert "Impuesto y claves guardados." in all_text(hwnd), all_text(hwnd)


def assign_combo(pid, hwnd, db_path, touch, tag):
    """«Impuesto y claves» desde Inventario > Promociones y combos > Combos, con la ventana a 960x600."""
    prof = "Táctil" if touch else "Estándar"
    set_client_logical_size(hwnd, 960, 600, x_log=16, y_log=16)
    time.sleep(0.5)
    goto(hwnd, "Inventario", "Promociones y combos")
    click_button(find_button(hwnd, "Combos"))
    time.sleep(0.8)
    combos = lists_of(hwnd)[0]
    _headers, rows = list_data(combos)
    index = next(i for i, r in enumerate(rows) if r[0] == "Combo B22")
    select_list_row(combos, index, settle=0.8)
    button = find_button(hwnd, "Impuesto y claves...")
    r, form = get_rect(button), get_rect(user32.GetParent(button))   # el formulario se desplaza en vertical
    needed = measure_text_extent(button, "Impuesto y claves...")[0]
    assert r[0] >= form[0] and r[2] <= form[2] and r[2] - r[0] >= needed, \
        f"Combos {prof} 960x600: botón {r} en {form}, texto {needed}px"
    assert r[3] - r[1] >= min_px(48 if touch else 34, get_window_scale(hwnd)), f"Combos {prof}: botón de {r[3] - r[1]}px de alto"
    print(f"  [MEDIDA] Combos {prof} 960x600: botón {r[2] - r[0]}x{r[3] - r[1]}px (texto {needed}px)", flush=True)
    post_click_button(button)
    dlg = dialog(pid, "Impuesto y claves")
    assert "Combo B22" in all_text(dlg), f"El diálogo debe ser del combo: {all_text(dlg)}"
    b21.assert_dialog_ok(dlg, f"Impuesto y claves de un combo {prof}", f"{tag}_combo.png")
    choose_item(pid, combos_of(dlg)[0], 2, 3)   # Según su categoría, Exento 0 %, IVA 16 %
    fields = edits_in_order(dlg)
    set_edit_text(fields[0], "90101700")
    set_edit_text(fields[1], "KT")
    click_button(find_button(dlg, "Guardar"))
    closed(pid, "Impuesto y claves")
    saved = db_rows(db_path, "SELECT t.name, p.tax_product_key, p.tax_unit_key FROM products p JOIN taxes t ON t.id = p.tax_id WHERE p.id = 'p-combo'")
    assert saved == [("IVA", "90101700", "KT")], f"Combo: {saved}"
    assert "Impuesto y claves guardados." in all_text(hwnd), all_text(hwnd)
    set_client_logical_size(hwnd, 1200, 720, x_log=16, y_log=16)
    time.sleep(0.4)


def invoice_data(pid, hwnd, db_path, data_dir, touch, tag):
    prof = "Táctil" if touch else "Estándar"
    goto(hwnd, "Punto de Venta", "Venta")
    history = None
    btn = next(h for (h, c, t) in visible(hwnd) if c.lower() == "button" and "Más acciones" in norm(t))
    user32.SetForegroundWindow(hwnd)
    time.sleep(0.2)
    post_click_button(btn)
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
    invoice_button = find_button(history, "Datos para facturar")
    assert not user32.IsWindowEnabled(invoice_button), "Sin venta elegida, «Datos para facturar» está deshabilitado"
    sales = lists_of(history)[0]
    select_list_row(sales, 0, settle=0.4)
    assert user32.IsWindowEnabled(invoice_button)
    b21.assert_dialog_ok(history, f"Historial {prof}", f"{tag}_historial.png")
    post_click_button(invoice_button)
    dlg = dialog(pid, "Datos para facturar")
    preview = get_edit_text(edits_in_order(dlg)[0])
    for text in ("DATOS PARA FACTURAR", "RFC: ÑAÑ&010101AB1", "Razón social:", "Café B22", "Clave de producto: 50181900", "IVA 16 %",
                 "Sin desglose", "$70.08", "no es una factura"):
        assert text in preview.replace("\r\n", "\n").replace("\n", " ") or text in preview, f"Vista previa sin «{text}»:\n{preview}"
    b21.assert_dialog_ok(dlg, f"Datos para facturar de una venta {prof}", f"{tag}_datos_venta.png")

    csv_path = os.path.join(data_dir, f"datos_{tag}.csv")
    save_with_native_dialog(pid, dlg, "Guardar CSV...", csv_path)
    content = open(csv_path, "rb").read()
    assert content.startswith(b"\xef\xbb\xbfTipo de fila,"), content[:60]
    text = content.decode("utf-8-sig")
    assert text.count("\nconcepto,") == 4 and "\ntotal_venta," in text and "\ntotal_general," in text and ",IVA,16," in text, text
    json_path = os.path.join(data_dir, f"datos_{tag}.json")
    save_with_native_dialog(pid, dlg, "Guardar JSON...", json_path)
    data = json.loads(open(json_path, encoding="utf-8").read())
    assert data["esquema"] == "cafeteria.datos_factura" and data["version"] == 1 and data["emisor"]["origen"] == "venta"
    totals = data["totales"]
    assert (totals["importe_centavos"], totals["base_centavos"], totals["impuesto_centavos"], totals["sin_desglose_centavos"]) == (7008, 5434, 574, 1000), totals
    assert data["ventas"][0]["desglose"] == "parcial"
    assert db_one(db_path, "SELECT COUNT(*) FROM audit_events WHERE event_type = 'INVOICE_DATA_EXPORTED'") == 2

    # Imprimir con una impresora que no existe (configurada antes de abrir el programa): aviso; no se imprime nada
    post_click_button(find_button(dlg, "Imprimir"))
    printing = dialog(pid, "Datos para facturar — Cafetería ITCH II")
    printed = "\n".join(get_edit_text(h) for (h, c, _t) in enum_children(printing) if c.lower() == "edit")
    assert "DATOS PARA FACTURAR" in printed and "$70.08" in printed, printed
    post_click_button(next(h for (h, c, t) in visible(printing) if c.lower() == "button" and t == "Imprimir"))
    warn = dialog(pid, "Impresora No Encontrada")
    click_button(next(h for (h, c, t) in enum_children(warn) if c.lower() == "button" and t == "Cancelar"))
    time.sleep(0.5)
    click_button(next(h for (h, c, t) in visible(printing) if c.lower() == "button" and "Ahora no" in t))
    closed(pid, "Datos para facturar — Cafetería ITCH II")
    click_button(find_button(dlg, "Cerrar"))
    closed(pid, "Datos para facturar")
    user32.PostMessageW(history, WM_CLOSE, 0, 0)
    time.sleep(0.5)


def reports(pid, hwnd, db_path, data_dir, touch, tag):
    prof = "Táctil" if touch else "Estándar"
    goto(hwnd, "Caja y Reportes", "Reportes")
    click_button(find_button(hwnd, "Hoy"))
    time.sleep(0.5)
    headers, rows = list_data(lists_of(hwnd)[0])
    assert "Base" in headers and "Impuesto" in headers, f"Por día sin columnas de impuesto: {headers}"
    choose_item(pid, combos_of(hwnd)[0], 7, 8)
    click_button(find_button(hwnd, "Consultar"))
    time.sleep(0.6)
    headers, rows = list_data(lists_of(hwnd)[0])
    assert headers[:3] == ["Impuesto", "Con impuesto", "Base"], headers
    names = [r[0] for r in rows]
    assert names == ["IVA 16 %", "Exento 0 %", "Sin desglose", "Total"], rows
    iva = next(r for r in rows if r[0] == "IVA 16 %")
    assert iva[1:4] == ["$41.58", "$35.84", "$5.74"], iva
    t18.capture_window_img(hwnd, os.path.join(QA_DIR, f"{tag}_reporte_impuestos.png"))
    post_click_button(find_button(hwnd, "Datos para facturar"))
    dlg = dialog(pid, "Datos para facturar")
    preview = get_edit_text(edits_in_order(dlg)[0])
    assert "Ventas: 2" in preview and "IVA 16 %:" in preview and "Sin desglose:" in preview, preview
    assert not [h for (h, c, t) in visible(dlg) if c.lower() == "button" and t == "Imprimir"], "Un rango no se imprime"
    b21.assert_dialog_ok(dlg, f"Datos para facturar de un rango {prof}", f"{tag}_datos_rango.png")
    path = os.path.join(data_dir, f"rango_{tag}.json")
    save_with_native_dialog(pid, dlg, "Guardar JSON...", path)
    data = json.loads(open(path, encoding="utf-8").read())
    assert data["alcance"]["tipo"] == "rango" and len(data["ventas"]) == 2 and data["emisor"]["origen"] == "varios", data["emisor"]
    click_button(find_button(dlg, "Cerrar"))
    closed(pid, "Datos para facturar")


def run_profile(label, exe_path, touch):
    prof = "Táctil" if touch else "Estándar"
    tag = f"{label.lower()}_{'tactil' if touch else 'estandar'}"
    print(f"\n=== B22 en {label}, perfil {prof} ===", flush=True)
    assert os.path.exists(exe_path), f"No existe ejecutable: {exe_path}"
    work_dir = os.path.dirname(exe_path)
    with tempfile.TemporaryDirectory(prefix=f"cafeteria_b22_{label.lower()}_", ignore_cleanup_errors=True) as data_dir:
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
            for h, text in zip(b21.sorted_edits(hwnd_init), ["Dueno B22", OWNER_USER, "dueno@b22.local", OWNER_PASS, OWNER_PASS]):
                set_edit_text(h, text)
            click_button(next(h for (h, c, _t) in visible(hwnd_init) if c.lower() == "button"))
            hwnd_m1, _ = wait_for_window(p1.pid, "Cafetería ITCH II", exclude=("Primer Inicio",), timeout=15.0)
            user32.PostMessageW(hwnd_m1, WM_CLOSE, 0, 0)
            p1.wait(timeout=8)
            seed(db_path, now_str)
            # Impresora inexistente: la configuración se lee al arrancar
            with open(os.path.join(data_dir, "station_printer.cfg"), "w", encoding="utf-8") as f:
                f.write("\n".join(("profile=80mm", "nominal_width_mm=80", "characters_per_line=42",
                                   "printer_name=Impresora B22 inexistente", "")))

            p2, hwnd = login_window(exe_path, work_dir, env, OWNER_USER, OWNER_PASS)
            procs.append(p2)
            set_profile_touch(hwnd, touch)
            set_client_logical_size(hwnd, 1200, 720, x_log=16, y_log=16)
            time.sleep(0.4)
            goto(hwnd, "Caja y Reportes", "Caja y turnos")
            set_edit_text(b21.sorted_edits(hwnd)[0], "500.00")
            post_click_button(next(h for (h, c, t) in visible(hwnd) if c.lower() == "button" and "Abrir Turno de Caja" in t))
            wait_messagebox_and_read(p2.pid, "Turno Abierto", "Aceptar")

            # 1. Sin datos fiscales el ticket sale como siempre
            ticket = sell(p2.pid, hwnd, ["Café B22"], "Efectivo")
            assert "TOTAL:" in ticket and "RFC" not in ticket and "incluido" not in ticket and "Sin desglose" not in ticket, ticket
            assert db_one(db_path, "SELECT COUNT(*) FROM sale_items WHERE tax_rate_bp IS NULL") == 1

            configure_taxes(p2.pid, hwnd, db_path, touch, tag)
            assign_product(p2.pid, hwnd, db_path, touch, tag)
            assign_combo(p2.pid, hwnd, db_path, touch, tag)

            # 3. Venta con tarjeta: impuestos y «Sin desglose» en el ticket
            ticket = sell(p2.pid, hwnd, ["Café B22", "Pan B22", "Regalo B22"], "Tarjeta")
            for text in ("RFC: ÑAÑ&010101AB1", "IVA incluido 16 %:", "$5.74", "Exento incluido 0 %:", "Sin desglose:", "$10.00", "$70.08"):
                assert text in ticket, f"Ticket sin «{text}»:\n{ticket}"
            assert ticket.index("IVA incluido") < ticket.index("TOTAL:"), "Los impuestos van antes del total"

            invoice_data(p2.pid, hwnd, db_path, data_dir, touch, tag)
            # El corte muestra los impuestos del turno
            goto(hwnd, "Caja y Reportes", "Caja y turnos")
            assert "Impuestos: IVA 16 % $5.74" in all_text(hwnd), f"Caja: {all_text(hwnd)}"
            reports(p2.pid, hwnd, db_path, data_dir, touch, tag)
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
    ensure_no_app_running()
    targets = (("Release", RELEASE_EXE), ("Debug", DEBUG_EXE))
    if "--release-only" in sys.argv:
        targets = (("Release", RELEASE_EXE),)
    elif "--debug-only" in sys.argv:
        targets = (("Debug", DEBUG_EXE),)
    for label, exe in targets:
        for touch in (False, True):
            ensure_no_app_running()
            run_profile(label, exe, touch)
    if "--release-only" in sys.argv:
        print("\n[EXITO] Prueba B22 superada en Release (sin Debug por --release-only).", flush=True)
        return
    if "--debug-only" in sys.argv:
        print("\n[EXITO] Prueba B22 superada en Debug (sin Release por --debug-only).", flush=True)
        return
    print("\n[EXITO TOTAL] Prueba B22 superada en Release y Debug.", flush=True)


if __name__ == "__main__":
    main()
