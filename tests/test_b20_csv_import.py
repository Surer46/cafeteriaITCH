#!/usr/bin/env python3
"""
test_b20_csv_import.py - Prueba GUI del bloque B20: BackOffice > Importar datos.

Ejecutable real, SQLite aislado (CAFETERIA_DATA_DIR), CAFETERIA_UPDATE_CHECK=0, Release y Debug, Estándar y Táctil.
Verifica:
 1. «Guardar plantilla» (diálogo nativo de guardar) escribe la plantilla en UTF-8 con BOM y sus encabezados fijos.
 2. Un archivo con errores muestra la vista previa con las filas marcadas, «Importar» queda deshabilitado y SQLite no cambia.
 3. Un lote válido (ingredientes, productos y recetas) importa todo; un producto directo con controla_existencia = «no»
    se agrega al carrito en Venta y queda vendible; queda la copia previa y la bitácora sin rutas.
 4. Un archivo con punto y coma y en Windows-1252 se importa con aviso y los acentos correctos.
 5. Cambiar un campo después de validar deshabilita «Importar».
 6. Sin inventory.manage_products la subsección no aparece.
 7. Los seis estados (pantalla completa, 1200x720 y 960x600): sin barra horizontal ni texto cortado, botones de al menos
    48 (Táctil) o 34 lógicos, y sin barra vertical en pantalla completa, con la vista previa cargada.
 8. B23: en esos seis estados las cuatro filas de archivos caben en su tarjeta sin taparse entre sí, y la vista previa no
    las cubre. Productos con impuesto y claves, y el archivo «Impuestos de productos»: una fila con un impuesto
    inexistente impide importar; el lote válido se comprueba en SQLite y en la bitácora.
Las capturas quedan en qa_visual/b20/ (o en B20_QA_DIR).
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
    get_text,
    measure_text_extent,
    to_px,
)
from fullscreen_layout_lib import (
    capture_window_img,
    detect_clipped_static_texts,
    detect_panel_scrollbars,
    find_content_container,
    GWL_STYLE as LIB_GWL_STYLE,
    WS_CAPTION,
)
from test_t18_visual_catalog import (
    visible,
    statics_of,
    buttons_list,
    set_profile_touch,
    wait_messagebox_and_read,
)
from test_t17_refunds_surcharge import read_list_rows
from test_b19_shopping_list import login, close_proc, find_dialog, make_env

QA_DIR = os.environ.get("B20_QA_DIR") or os.path.join(REPO_ROOT, "qa_visual", "b20")
OWNER_USER, OWNER_PASS = "dueno_b20", "ClaveB20!2026"
NOPERM_USER = "ventas_b20"
SCREEN = "Importar datos"
FILE_LABELS = ("Productos", "Ingredientes", "Recetas", "Impuestos de productos")


def db_one(db_path, sql, args=()):
    con = sqlite3.connect(db_path, timeout=10)
    try:
        row = con.execute(sql, args).fetchone()
        return row[0] if row else None
    finally:
        con.close()


def counts(db_path):
    return tuple(db_one(db_path, f"SELECT COUNT(*) FROM {t}") for t in ("products", "ingredients", "recipes", "stock_movements"))


def write(path, text, encoding="utf-8"):
    with open(path, "wb") as f:
        f.write(text.encode(encoding))
    return path


def goto_import(hwnd):
    click_sidebar_section(hwnd, "BackOffice")
    click_subnav(hwnd, SCREEN)
    time.sleep(0.7)


def path_edits(hwnd):
    content, _ = _find_content_container(hwnd)
    edits = [(h, get_rect(h)) for (h, c, _t) in enum_children(content) if c.lower() == "edit" and user32.IsWindowVisible(h)]
    edits.sort(key=lambda x: x[1][1])
    assert len(edits) == 4, f"Deben verse cuatro campos de ruta, hay {len(edits)}"
    return [h for h, _r in edits]   # Productos, Ingredientes, Recetas, Impuestos de productos


def set_paths(hwnd, products="", ingredients="", recipes="", taxes=""):
    for h, text in zip(path_edits(hwnd), (products, ingredients, recipes, taxes)):
        set_edit_text(h, text)
    time.sleep(0.4)


def button(hwnd, text):
    lst = buttons_list(hwnd, text)
    assert len(lst) >= 1, f"No hay botón «{text}»"
    return sorted(lst, key=lambda h: get_rect(h)[1])


def preview_list(hwnd):
    content, _ = _find_content_container(hwnd)
    return [h for (h, c, _t) in enum_children(content) if c.lower() == "syslistview32" and user32.IsWindowVisible(h)]


def text_of(hwnd):
    return " ".join(" ".join(t.split()) for t in statics_of(hwnd))


def validate(hwnd):
    click_button(button(hwnd, "Validar")[0])
    time.sleep(0.7)


def overlap(a, b):
    return a[0] < b[2] and b[0] < a[2] and a[1] < b[3] and b[1] < a[3]


def check_file_rows(hwnd, content, name, fullscreen):
    """B23: las cuatro filas (rótulo, campo y sus dos botones) y «Validar»/«Importar», dentro de su tarjeta y sin taparse."""
    edits = path_edits(hwnd)
    card = user32.GetParent(user32.GetParent(edits[0]))
    card_rc, content_rc = get_rect(card), get_rect(content)
    statics = {}
    for (h, c, t) in enum_children(card):
        if c.lower() == "static" and user32.IsWindowVisible(h) and t in FILE_LABELS:
            statics[t] = h
    assert sorted(statics) == sorted(FILE_LABELS), f"{name}: rótulos de las filas: {sorted(statics)}"
    browse = button(hwnd, "Examinar...")
    save = button(hwnd, "Guardar plantilla")
    assert len(browse) == 4 and len(save) == 4, f"{name}: botones por fila {len(browse)}/{len(save)}"
    items, rows = [], []
    for i, label in enumerate(FILE_LABELS):
        h = statics[label]
        r = get_rect(h)
        needed = measure_text_extent(h, label)[0]
        assert r[2] - r[0] >= needed, f"{name}: rótulo «{label}» de {r[2] - r[0]}px ({needed}px)"
        parts = [(f"rótulo {label}", r), (f"campo {label}", get_rect(user32.GetParent(edits[i]))),
                 (f"examinar {label}", get_rect(browse[i])), (f"plantilla {label}", get_rect(save[i]))]
        items += parts
        rows.append((min(p[1][1] for p in parts), max(p[1][3] for p in parts)))
    actions = [(t, get_rect(button(hwnd, t)[0])) for t in ("Validar", "Importar")]
    items += actions
    for i, (n1, a) in enumerate(items):
        assert a[0] >= card_rc[0] and a[2] <= card_rc[2] and a[1] >= card_rc[1] and a[3] <= card_rc[3], \
            f"{name}: {n1} fuera de su tarjeta: {a} vs {card_rc}"
        for n2, b in items[i + 1:]:
            assert not overlap(a, b), f"{name}: {n1} {a} se encima con {n2} {b}"
    for i in range(3):
        assert rows[i][1] <= rows[i + 1][0], f"{name}: la fila {i + 1} se mete en la siguiente: {rows}"
    assert rows[3][1] <= min(a[1] for _n, a in actions), f"{name}: la cuarta fila tapa los botones de abajo"
    for (h, c, _t) in enum_children(content):   # ninguna otra tarjeta cubre la de archivos
        if h != card and user32.IsWindowVisible(h) and user32.GetParent(h) == user32.GetParent(card):
            assert not overlap(get_rect(h), card_rc), f"{name}: otra tarjeta cubre la de archivos: {get_rect(h)} vs {card_rc}"
    below = max(rows[3][1], max(a[3] for _n, a in actions)) - content_rc[3]
    if fullscreen:
        assert below <= 0, f"{name}: filas o botones bajo el borde en pantalla completa ({below}px)"
    scale = get_window_scale(hwnd) or 1.0
    print(f"  [MEDIDA] {name}: filas de {[round((b - a) / scale) for a, b in rows]} lógicos; botones de abajo "
          f"{'visibles sin desplazar' if below <= 0 else f'a {round(below / scale)} lógicos bajo el borde (con barra)'}", flush=True)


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


def check_layout(hwnd, touch, name, shot=None, fullscreen=False):
    scale = get_window_scale(hwnd) or 1.0
    content, _ = _find_content_container(hwnd)
    clipped = detect_clipped_static_texts(content)
    assert clipped in (None, "", "-", []), f"Texto cortado en {name}: {clipped}"
    has_h, has_v = detect_panel_scrollbars(content)
    assert not has_h, f"{name}: barra horizontal"
    if fullscreen:
        assert not has_v, f"{name}: barra vertical en pantalla completa"
    for (h, c, _t) in enum_children(hwnd):
        if user32.IsWindowVisible(h):
            assert (user32.GetWindowLongW(h, GWL_STYLE) & WS_HSCROLL) == 0, f"{name}: barra horizontal ({c})"
    need = round((48 if touch else 34) * scale) - 1
    crc = get_rect(content)
    pad = round(16 * scale) - 2
    for label in ("Examinar...", "Guardar plantilla", "Validar", "Importar"):
        for b in button(hwnd, label):
            r = get_rect(b)
            assert r[3] - r[1] >= need, f"{name}: botón «{label}» de {r[3]-r[1]}px < {need}px"
            # Dentro del área de contenido y de su tarjeta, con el relleno de 16 (nada se corta a la derecha)
            card = get_rect(user32.GetParent(b))
            assert r[0] >= crc[0] and r[2] <= crc[2], f"{name}: botón «{label}» fuera del contenido: {r} vs {crc}"
            assert card[2] <= crc[2] + 1, f"{name}: la tarjeta se sale del contenido: {card} vs {crc}"
            assert r[0] - card[0] >= pad and card[2] - r[2] >= pad, f"{name}: botón «{label}» a menos de 16 del borde de su tarjeta"
    for h in path_edits(hwnd) + preview_list(hwnd):
        r = get_rect(h)
        assert r[0] >= crc[0] and r[2] <= crc[2], f"{name}: control fuera del contenido: {r} vs {crc}"
    check_file_rows(hwnd, content, name, fullscreen)
    stacked = get_rect(button(hwnd, "Examinar...")[0])[1] > get_rect(path_edits(hwnd)[0])[3]
    lists = preview_list(hwnd)
    lh = round((get_rect(lists[0])[3] - get_rect(lists[0])[1]) / scale) if lists else 0
    print(f"  [MEDIDA] {name}: botones {'bajo el campo' if stacked else 'en la fila'}, lista {lh} lógicos de alto, "
          f"barra vertical {'sí' if has_v else 'no'}", flush=True)
    if shot:
        os.makedirs(QA_DIR, exist_ok=True)
        capture_window_img(hwnd, os.path.join(QA_DIR, shot))


def save_template(pid, hwnd, index, target):
    """Pulsa «Guardar plantilla» del tipo `index`, escribe la ruta en el diálogo nativo y guarda."""
    post_click_button(button(hwnd, "Guardar plantilla")[index])
    dlg = find_dialog(pid, "Guardar plantilla", timeout=10.0)
    time.sleep(1.0)
    edits = [h for (h, c, _t) in enum_children(dlg) if c.lower() == "edit" and user32.IsWindowVisible(h)]
    assert edits, "El diálogo de guardar no tiene campo de nombre"
    set_edit_text(edits[0], target)
    time.sleep(0.4)
    ok = next((h for (h, c, t) in enum_children(dlg) if c.lower() == "button" and t.replace("&", "") == "Guardar"
               and user32.IsWindowVisible(h)), None)
    assert ok is not None, "El diálogo de guardar no tiene botón «Guardar»"
    post_click_button(ok)
    for _ in range(60):
        if os.path.exists(target):
            break
        time.sleep(0.1)
    time.sleep(0.4)
    assert os.path.exists(target), f"No se guardó la plantilla en {target}"


def import_now(pid, hwnd):
    post_click_button(button(hwnd, "Importar")[0])
    wait_messagebox_and_read(pid, "Importar datos", "Sí")
    wait_messagebox_and_read(pid, "Importación terminada", "Aceptar", timeout=15.0)
    time.sleep(0.5)


def error_file(work):
    rows = ["sku,nombre,categoria,precio,tipo,controla_existencia"]
    rows += [f"ERR-{i:02d},Producto con error {i:02d},Pruebas,,directo,no" for i in range(1, 11)]
    rows += ["BUENO-1,Producto bueno,Pruebas,10,directo,no", "SIN-1,Sin control,Pruebas,10,directo,"]
    return write(os.path.join(work, "productos_con_errores.csv"), "\r\n".join(rows) + "\r\n")


def scenario_profile(proc, hwnd, db_path, data_dir, work, label, touch):
    prof = "Táctil" if touch else "Estándar"
    tag = f"{label.lower()}_{'tactil' if touch else 'estandar'}"
    pid = proc.pid
    suffix = "T" if touch else "E"
    print(f"\n--- Perfil {prof} ---", flush=True)
    set_profile_touch(hwnd, touch)
    set_client_logical_size(hwnd, 1200, 720, x_log=16, y_log=16)
    time.sleep(0.4)
    goto_import(hwnd)
    assert not user32.IsWindowEnabled(button(hwnd, "Importar")[0]), "«Importar» empieza deshabilitado"
    assert "no actualiza lo que ya existe" in text_of(hwnd), "Falta el texto de ayuda sobre lo que no se importa"
    check_layout(hwnd, touch, f"Importar datos {prof} 1200x720 vacío", f"{tag}_1200x720_vacio.png")

    # Guardar plantilla (una vez por perfil, de un tipo distinto)
    tpl = os.path.join(work, f"plantilla_{suffix}.csv")
    index = 1 if touch else 0
    save_template(pid, hwnd, index, tpl)
    raw = open(tpl, "rb").read()
    assert raw.startswith(b"\xef\xbb\xbf"), "La plantilla se guarda en UTF-8 con BOM"
    header = raw[3:].decode("utf-8").splitlines()[0]
    expected = ("nombre,medida,minimo,existencia_inicial,costo_total_inicial" if touch
                else "sku,nombre,categoria,precio,codigo_barras,tipo,activo,controla_existencia,impuesto,tasa_impuesto,"
                     "clave_producto,clave_unidad")
    assert header == expected, f"Encabezado de la plantilla: {header}"
    assert not os.path.exists(tpl + ".tmp"), "No queda el temporal"
    assert "Plantilla guardada" in text_of(hwnd)
    print(f"  [OK] Plantilla guardada: {header}", flush=True)

    # Archivo con errores: no importa nada
    before = counts(db_path)
    set_paths(hwnd, products=error_file(work))
    validate(hwnd)
    lists = preview_list(hwnd)
    assert lists and send_msg(lists[0], LVM_GETITEMCOUNT, 0, 0) == 12, "La vista previa debe tener 12 filas"
    rows = read_list_rows(lists[0], 4)
    states = [r[2] for r in rows]
    assert states.count("Error") == 11 and states.count("Correcta") == 1, f"Estados: {states}"
    assert any("controla_existencia es obligatoria" in r[3] for r in rows), "Falta el motivo de controla_existencia"
    assert any("Falta el precio" in r[3] for r in rows)
    assert "1 fila correcta y 11 con error" in text_of(hwnd), text_of(hwnd)
    assert not user32.IsWindowEnabled(button(hwnd, "Importar")[0]), "Con errores «Importar» queda deshabilitado"
    check_layout(hwnd, touch, f"Importar datos {prof} 1200x720 con errores", f"{tag}_1200x720_errores.png")
    set_client_logical_size(hwnd, 960, 600, x_log=16, y_log=16)
    time.sleep(0.7)
    check_layout(hwnd, touch, f"Importar datos {prof} 960x600 con errores", f"{tag}_960x600_errores.png")
    set_client_logical_size(hwnd, 1200, 720, x_log=16, y_log=16)
    time.sleep(0.5)
    assert counts(db_path) == before, "Validar un archivo con errores no escribe nada"
    print("  [OK] Archivo con errores: 12 filas, 11 marcadas, «Importar» deshabilitado y SQLite sin cambios", flush=True)

    # Lote válido: ingredientes, productos y recetas
    ing = write(os.path.join(work, f"ingredientes_{suffix}.csv"),
                "nombre,medida,minimo,existencia_inicial,costo_total_inicial\r\n"
                f"Café {suffix},peso,500 g,2 kg,360.00\r\n"
                f"Leche {suffix},volumen,2 L,10 L,240.00\r\n")
    prods = write(os.path.join(work, f"productos_{suffix}.csv"),
                  "sku,nombre,categoria,precio,codigo_barras,tipo,activo,controla_existencia\r\n"
                  f"CAF-{suffix},Latte {suffix},Bebidas,35.00,,preparado,si,\r\n"
                  f"GAL-{suffix},Galleta importada {suffix},Postres,$18.50,,directo,si,no\r\n")
    recs = write(os.path.join(work, f"recetas_{suffix}.csv"),
                 "sku_producto,ingrediente,cantidad\r\n"
                 f"CAF-{suffix},Café {suffix},18 g\r\n"
                 f"CAF-{suffix},Leche {suffix},200 ml\r\n")
    set_paths(hwnd, products=prods, ingredients=ing, recipes=recs)
    validate(hwnd)
    assert "6 filas correctas: listo para importar" in text_of(hwnd), text_of(hwnd)
    assert user32.IsWindowEnabled(button(hwnd, "Importar")[0]), "Sin errores «Importar» se habilita"
    # Cambiar un campo después de validar deshabilita «Importar»
    set_edit_text(path_edits(hwnd)[2], recs + " ")
    time.sleep(0.5)
    assert not user32.IsWindowEnabled(button(hwnd, "Importar")[0]), "Cambiar un campo deshabilita «Importar»"
    assert not preview_list(hwnd), "La vista previa vieja se retira"
    validate(hwnd)
    assert user32.IsWindowEnabled(button(hwnd, "Importar")[0])
    check_layout(hwnd, touch, f"Importar datos {prof} 1200x720 listo", f"{tag}_1200x720_listo.png")
    before = counts(db_path)
    import_now(pid, hwnd)
    after = counts(db_path)
    assert after[0] == before[0] + 2 and after[1] == before[1] + 2 and after[2] == before[2] + 1, f"Cuentas: {before} -> {after}"
    assert after[3] == before[3] + 2, "Dos entradas de inventario inicial"
    assert db_one(db_path, "SELECT current_stock FROM ingredients WHERE name = ?", (f"Café {suffix}",)) == 2000000
    assert "Importados: 2 ingredientes, 2 productos y 1 recetas" in text_of(hwnd), text_of(hwnd)
    assert not user32.IsWindowEnabled(button(hwnd, "Importar")[0])
    backups = [f for f in os.listdir(os.path.join(data_dir, "backups")) if f.startswith("pre_importacion_") and f.endswith(".db")]
    assert backups, "Debe existir la copia previa"
    audit = db_one(db_path, "SELECT details FROM audit_events WHERE event_type='DATA_IMPORTED' ORDER BY rowid DESC LIMIT 1")
    assert f"productos_{suffix}.csv" in audit and "\\" not in audit and "/" not in audit, f"Bitácora: {audit}"
    print("  [OK] Lote válido importado, copia previa creada y bitácora sin rutas", flush=True)

    # El producto directo con controla_existencia = «no» se vende: agregar al carrito en Venta
    click_sidebar_section(hwnd, "Punto de Venta")
    time.sleep(0.6)
    vis = visible(hwnd)
    edits = [h for (h, c, _t) in vis if c.lower() == "edit"]
    btns = {t: h for (h, c, t) in vis if c.lower() == "button" and t}
    set_edit_text(edits[0], f"Galleta importada {suffix}")
    click_button(btns["Buscar"])
    time.sleep(0.4)
    click_button(btns["Agregar al Carrito"])
    time.sleep(0.6)
    lists = preview_list(hwnd)
    cart = read_list_rows(lists[0], 2)
    assert any(r[1] == f"Galleta importada {suffix}" for r in cart), f"El producto importado no está en el carrito: {cart}"
    assert any(t == "$18.50" for t in statics_of(hwnd)), "El total del carrito debe ser $18.50"
    # En Táctil el rótulo del botón va en dos líneas
    post_click_button(next(h for (h, c, t) in visible(hwnd) if c.lower() == "button" and " ".join(t.split()) == "Cancelar pedido"))
    wait_messagebox_and_read(pid, "Confirmar Cancelación", "Sí")
    time.sleep(0.4)
    print("  [OK] El producto importado se agrega al carrito en Venta ($18.50)", flush=True)

    # Punto y coma y Windows-1252
    goto_import(hwnd)
    semi = write(os.path.join(work, f"productos_pyc_{suffix}.csv"),
                 "sku;nombre;categoria;precio;tipo;controla_existencia\r\n"
                 f"PYC-{suffix};Jugo de piña {suffix};Bebidas;18,50;directo;no\r\n", encoding="cp1252")
    set_paths(hwnd, products=semi)
    validate(hwnd)
    assert "Windows-1252" in text_of(hwnd) and "Revisa los acentos" in text_of(hwnd), f"Falta el aviso: {text_of(hwnd)}"
    assert user32.IsWindowEnabled(button(hwnd, "Importar")[0])
    set_client_logical_size(hwnd, 960, 600, x_log=16, y_log=16)
    time.sleep(0.7)
    check_layout(hwnd, touch, f"Importar datos {prof} 960x600 aviso", f"{tag}_960x600_aviso.png")
    set_client_logical_size(hwnd, 1200, 720, x_log=16, y_log=16)
    time.sleep(0.4)
    import_now(pid, hwnd)
    assert db_one(db_path, "SELECT price_cents FROM products WHERE sku = ?", (f"PYC-{suffix}",)) == 1850, "18,50 -> 1850"
    assert db_one(db_path, "SELECT name FROM products WHERE sku = ?", (f"PYC-{suffix}",)) == f"Jugo de piña {suffix}"
    print("  [OK] Punto y coma en Windows-1252: aviso, precio $18.50 y acentos correctos", flush=True)


def seed_taxes(db_path):
    con = sqlite3.connect(db_path, timeout=10)
    try:
        for tid, name, rate, active in (("tax-b23-iva", "IVA", 1600, 1), ("tax-b23-cafe", "Café exento", 0, 1),
                                        ("tax-b23-old", "Antiguo", 500, 0)):
            con.execute("INSERT OR IGNORE INTO taxes (id, name, rate_bp, is_active, created_at, updated_at) "
                        "VALUES (?, ?, ?, ?, '2026-01-01 00:00:00', '2026-01-01 00:00:00')", (tid, name, rate, active))
        con.commit()
    finally:
        con.close()


def fiscal_of(db_path, sku):
    return db_one(db_path, "SELECT COALESCE(t.name || ' ' || t.rate_bp, '-') || '|' || p.tax_product_key || '|' || p.tax_unit_key "
                           "FROM products p LEFT JOIN taxes t ON t.id = p.tax_id WHERE p.sku = ?", (sku,))


def scenario_taxes(pid, hwnd, db_path, work, label, touch):
    """B23: productos nuevos con impuesto y claves, y «Impuestos de productos» sobre los importados antes."""
    prof = "Táctil" if touch else "Estándar"
    tag = f"{label.lower()}_{'tactil' if touch else 'estandar'}"
    suffix = "T" if touch else "E"
    print(f"\n--- B23, perfil {prof} ---", flush=True)
    set_profile_touch(hwnd, touch)
    set_client_logical_size(hwnd, 1200, 720, x_log=16, y_log=16)
    time.sleep(0.4)
    goto_import(hwnd)

    tpl = os.path.join(work, f"plantilla_impuestos_{suffix}.csv")
    save_template(pid, hwnd, 3, tpl)
    raw = open(tpl, "rb").read()
    assert raw.startswith(b"\xef\xbb\xbf") and raw[3:].decode("utf-8").splitlines()[0] == \
        "sku,impuesto,tasa_impuesto,clave_producto,clave_unidad", raw[:80]

    head = "sku,nombre,categoria,precio,tipo,controla_existencia,impuesto,tasa_impuesto,clave_producto,clave_unidad\r\n"
    bad = write(os.path.join(work, f"productos_impuesto_mal_{suffix}.csv"),
                head + f"IMP-{suffix},Té con impuesto {suffix},Bebidas,20,directo,no,IVA,16,50202300,H87\r\n"
                       f"MAL-{suffix},Sin impuesto real {suffix},Bebidas,20,directo,no,IEPS,8,,\r\n")
    before = counts(db_path)
    set_paths(hwnd, products=bad)
    validate(hwnd)
    rows = read_list_rows(preview_list(hwnd)[0], 4)
    assert [r[2] for r in rows] == ["Correcta", "Error"], rows
    assert "impuesto IVA 16 %" in rows[0][3] and "clave de producto «50202300»" in rows[0][3], rows[0][3]
    assert "No existe el impuesto «IEPS» con 8 %" in rows[1][3] and "Datos fiscales e impuestos" in rows[1][3], rows[1][3]
    assert not user32.IsWindowEnabled(button(hwnd, "Importar")[0]) and counts(db_path) == before

    good = write(os.path.join(work, f"productos_impuesto_{suffix}.csv"),
                 head + f"IMP-{suffix},Té con impuesto {suffix},Bebidas,20,directo,no,iva,16,50202300,H87\r\n")
    existing = write(os.path.join(work, f"impuestos_productos_{suffix}.csv"),
                     "sku;impuesto;tasa_impuesto;clave_producto;clave_unidad\r\n"
                     f"CAF-{suffix};Café exento;0;90101700;\r\n"
                     f"GAL-{suffix};;;;\r\n", encoding="cp1252")
    set_paths(hwnd, products=good, taxes=existing)
    validate(hwnd)
    rows = read_list_rows(preview_list(hwnd)[0], 4)
    assert [r[2] for r in rows] == ["Correcta"] * 3, rows
    assert "Cambia: impuesto según su categoría → Café exento 0 %" in rows[1][3] and "Sin cambios" in rows[2][3], rows
    assert "Windows-1252" in text_of(hwnd)
    check_layout(hwnd, touch, f"Importar datos {prof} 1200x720 impuestos", f"{tag}_1200x720_impuestos.png")
    set_client_logical_size(hwnd, 960, 600, x_log=16, y_log=16)
    time.sleep(0.7)
    check_layout(hwnd, touch, f"Importar datos {prof} 960x600 impuestos", f"{tag}_960x600_impuestos.png")
    set_client_logical_size(hwnd, 1200, 720, x_log=16, y_log=16)
    time.sleep(0.4)
    events = db_one(db_path, "SELECT COUNT(*) FROM audit_events WHERE event_type='PRODUCT_TAX_SET'")
    post_click_button(button(hwnd, "Importar")[0])
    wait_messagebox_and_read(pid, "Importar datos", "Sí")
    done = wait_messagebox_and_read(pid, "Importación terminada", "Aceptar", timeout=15.0)
    time.sleep(0.5)
    shown = " ".join(str(done).split()) + " " + text_of(hwnd)
    assert "Productos nuevos con impuesto: 1; con claves: 1." in shown, shown
    assert "Impuestos de productos: 1 cambiados, 1 sin cambios." in shown, shown
    assert fiscal_of(db_path, f"IMP-{suffix}") == "IVA 1600|50202300|H87", fiscal_of(db_path, f"IMP-{suffix}")
    assert fiscal_of(db_path, f"CAF-{suffix}") == "Café exento 0|90101700|", fiscal_of(db_path, f"CAF-{suffix}")
    assert fiscal_of(db_path, f"GAL-{suffix}") == "-||"
    assert db_one(db_path, "SELECT COUNT(*) FROM audit_events WHERE event_type='PRODUCT_TAX_SET'") == events + 1
    logged = db_one(db_path, "SELECT details FROM audit_events WHERE event_type='PRODUCT_TAX_SET' ORDER BY rowid DESC LIMIT 1")
    assert f"(CAF-{suffix})" in logged and "antes [impuesto según su categoría" in logged and "ahora [impuesto Café exento 0 %" in logged, logged
    print("  [OK] B23: error por impuesto inexistente; importados impuesto y claves nuevos y de un producto existente", flush=True)


def seed_noperm(db_path):
    con = sqlite3.connect(db_path, timeout=10)
    try:
        cur = con.cursor()
        cur.execute("INSERT INTO roles (id, name, description, is_system) VALUES ('role-b20-n', 'Usuarios B20', 'Prueba', 0)")
        cur.execute("INSERT INTO role_permissions (role_id, permission_id) VALUES ('role-b20-n', 'users.manage')")
        cur.execute("INSERT INTO users (id, username, display_name, email, password_hash, role_id, is_active, created_at) "
                    "SELECT 'user-b20-n', ?, 'Ventas B20', 'n@b20.local', password_hash, 'role-b20-n', 1, created_at "
                    "FROM users WHERE username = ?", (NOPERM_USER, OWNER_USER))
        con.commit()
    finally:
        con.close()


def pass_fullscreen(exe_path, work_dir, env, data_dir, work, cfg, label):
    with open(os.path.join(data_dir, "station_fullscreen.cfg"), "w", encoding="utf-8") as f:
        f.write("fullscreen\n")
    with open(os.path.join(data_dir, "station_profile.cfg"), "w", encoding="utf-8") as f:
        f.write(f"{cfg}\n")
    proc, hwnd = login(exe_path, work_dir, env, OWNER_USER, OWNER_PASS, size=None)
    try:
        assert (user32.GetWindowLongW(hwnd, LIB_GWL_STYLE) & WS_CAPTION) == 0, "No arrancó en pantalla completa"
        goto_import(hwnd)
        check_layout(hwnd, cfg == "touch", f"Importar datos {cfg} pantalla completa vacío",
                     f"{label.lower()}_{cfg}_pantalla_completa_vacio.png", fullscreen=True)
        set_paths(hwnd, products=error_file(work))
        validate(hwnd)
        check_layout(hwnd, cfg == "touch", f"Importar datos {cfg} pantalla completa con errores",
                     f"{label.lower()}_{cfg}_pantalla_completa_errores.png", fullscreen=True)
    finally:
        close_proc(proc, hwnd)


def run_suite(label, exe_path):
    print(f"\n=== Ejecutando prueba B20 en {label}: {exe_path} ===", flush=True)
    assert os.path.exists(exe_path), f"No existe ejecutable: {exe_path}"
    work_dir = os.path.dirname(exe_path)
    with tempfile.TemporaryDirectory(prefix=f"cafeteria_b20_{label.lower()}_", ignore_cleanup_errors=True) as data_dir:
        db_path = os.path.join(data_dir, "cafeteria.db")
        work = os.path.join(data_dir, "csv")
        os.makedirs(work, exist_ok=True)
        env = make_env(data_dir, work_dir)
        p1 = subprocess.Popen([exe_path], cwd=work_dir, env=env)
        try:
            hwnd_init, _ = wait_for_window(p1.pid, "Primer Inicio", timeout=12.0)
            init_edits = sorted([(h, get_rect(h)) for (h, c, _t) in enum_children(hwnd_init) if c.lower() == "edit" and user32.IsWindowVisible(h)],
                                key=lambda x: x[1][1])
            for (h, _r), text in zip(init_edits, ["Dueno B20", OWNER_USER, "dueno@b20.local", OWNER_PASS, OWNER_PASS]):
                set_edit_text(h, text)
            click_button(next(h for (h, c, _t) in enum_children(hwnd_init) if c.lower() == "button" and user32.IsWindowVisible(h)))
            hwnd_m1, _ = wait_for_window(p1.pid, "Cafetería ITCH II", exclude=("Primer Inicio",), timeout=15.0)
            user32.PostMessageW(hwnd_m1, WM_CLOSE, 0, 0)
            p1.wait(timeout=8)
        finally:
            if p1.poll() is None:
                p1.terminate()
        seed_noperm(db_path)

        proc, hwnd = login(exe_path, work_dir, env, OWNER_USER, OWNER_PASS)
        try:
            set_profile_touch(hwnd, False)
            for touch in (False, True):
                scenario_profile(proc, hwnd, db_path, data_dir, work, label, touch)
            # La lista de Respaldos muestra las copias previas con su tipo propio
            set_profile_touch(hwnd, False)
            click_sidebar_section(hwnd, "BackOffice")
            click_subnav(hwnd, "Respaldos")
            time.sleep(1.0)
            kinds = []
            for (h, c, _t) in visible(hwnd):
                if c.lower() == "syslistview32":
                    kinds += [r[0] for r in read_list_rows(h, 1)]
            assert "Antes de importar" in kinds, f"Respaldos debe listar «Antes de importar»: {kinds}"
            assert db_one(db_path, "SELECT COUNT(*) FROM backup_files WHERE kind='PRE_IMPORT'") == 4, "Cuatro copias previas (dos por perfil)"
            assert db_one(db_path, "SELECT COUNT(*) FROM backup_files WHERE kind='LOCAL'") == 0, "Ninguna cuenta como manual"
            print(f"  [OK] Respaldos lista {kinds.count('Antes de importar')} copias «Antes de importar»", flush=True)

            # B23 (después de contar las cuatro copias previas de B20)
            seed_taxes(db_path)
            for touch in (False, True):
                scenario_taxes(proc.pid, hwnd, db_path, work, label, touch)
        finally:
            close_proc(proc, hwnd)

        # Sin inventory.manage_products la subsección no aparece
        proc, hwnd = login(exe_path, work_dir, env, NOPERM_USER, OWNER_PASS)
        try:
            click_sidebar_section(hwnd, "BackOffice")
            time.sleep(0.6)
            subs = [" ".join(t.split()) for (h, c, t) in visible(hwnd) if c.lower() == "button"]
            assert any("Usuarios" in t for t in subs) and not any(t == SCREEN for t in subs), f"Subsecciones sin permiso: {subs}"
            print("  [OK] Sin inventory.manage_products no aparece «Importar datos»", flush=True)
        finally:
            close_proc(proc, hwnd)

        for cfg in ("standard", "touch"):
            pass_fullscreen(exe_path, work_dir, env, data_dir, work, cfg, label)


def main():
    dpi, scale = ensure_supported_system_dpi()
    print(f"Sistema verificado con {format_dpi_info(dpi)}", flush=True)
    ensure_no_app_running()
    run_suite("Release", RELEASE_EXE)
    if "--release-only" in sys.argv:
        print("\n[EXITO] Prueba B20 superada en Release (sin Debug por --release-only).", flush=True)
        return
    ensure_no_app_running()
    run_suite("Debug", DEBUG_EXE)
    print("\n[EXITO TOTAL] Prueba B20 superada en Release y Debug.", flush=True)


if __name__ == "__main__":
    main()
