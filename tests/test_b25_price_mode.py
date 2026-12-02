#!/usr/bin/env python3
"""
test_b25_price_mode.py - Prueba GUI del bloque B25: precios con impuesto agregado.

Ejecutable real, SQLite aislado (CAFETERIA_DATA_DIR), CAFETERIA_UPDATE_CHECK=0, en Release y Debug y en los perfiles
Estándar y Táctil. Estados medidos (los diálogos a 960x600 lógicos, sin texto cortado ni barras, controles dentro):
 1. «Datos fiscales e impuestos», página «Precios», con el modo incluido (el de siempre).
 2. La misma página con «sin impuesto» elegido: ejemplo con el producto real y confirmación; el modo queda guardado.
 3. «Cuenta actual» con renglón «Impuesto:» y el total con impuesto (70.00 + 11.20 = 81.20).
 4. «Cobro de Venta» en efectivo: Productos, Impuesto y Total a cobrar.
 5. «Cobro de Venta» con tarjeta: el cargo se calcula sobre el total con impuesto.
 6. Ticket: subtotal, impuesto y total (sin «incluido»), y con turno abierto el modo no se puede cambiar.
Las capturas quedan en qa_visual/b25/ (o en B25_QA_DIR). No se imprime nada real.
"""

import os
import subprocess
import sqlite3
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
    ensure_supported_system_dpi,
    ensure_no_app_running,
    format_dpi_info,
    set_client_logical_size,
    wait_for_window,
    set_edit_text,
    click_button,
    post_click_button,
)
from test_t18_visual_catalog import (
    visible,
    find_button,
    db_one,
    wait_messagebox_and_read,
    login_window,
    set_profile_touch,
    add_from_card,
)
import test_t18_visual_catalog as t18
import test_b21_manual_discount as b21
import test_b22_taxes_invoice_data as b22

QA_DIR = os.environ.get("B25_QA_DIR") or os.path.join(REPO_ROOT, "qa_visual", "b25")
b21.QA_DIR = QA_DIR

OWNER_USER, OWNER_PASS = "dueno_b25", "ClaveB25!2026"
FISCAL_BUTTON = "Datos fiscales e impuestos..."


def seed(db_path, now_str):
    con = sqlite3.connect(db_path)
    try:
        cur = con.cursor()
        for pid, sku, name, cat, price in (("p-cafe", "B25-CA", "Café B25", "Bebidas", 3500), ("p-pan", "B25-PA", "Pan B25", "Panadería", 1850)):
            cur.execute("INSERT INTO products (id, sku, barcode, name, category, price_cents, is_prepared, is_active, is_combo, created_at) "
                        "VALUES (?, ?, NULL, ?, ?, ?, 0, 1, 0, ?)", (pid, sku, name, cat, price, now_str))
        cur.execute("INSERT INTO taxes (id, name, rate_bp, is_active, created_at, updated_at) VALUES ('t-iva', 'IVA', 1600, 1, ?, ?)", (now_str, now_str))
        cur.execute("INSERT INTO category_tax_defaults (category, tax_id) VALUES ('Bebidas', 't-iva')")
        cur.execute("UPDATE payment_settings SET card_surcharge_bp = 406, card_surcharge_fixed_cents = 400 WHERE id = 1")
        con.commit()
    finally:
        con.close()


def pick_mode(pid, dlg, index):
    """Elige el modo como el usuario. Estándar: flecha arriba o abajo sobre la lista (la lista avisa sola con su
    notificación, que es la que escucha la pantalla); Táctil: el desplegable de filas altas."""
    combo = b22.combos_of(dlg)[0]
    if b22.get_class(combo).lower() == "combobox":
        current = b22.send_msg(combo, 0x0147, 0, 0)   # CB_GETCURSEL
        key = 0x28 if index > current else 0x26        # VK_DOWN / VK_UP
        for _ in range(abs(index - current)):
            b22.send_msg(combo, 0x0100, key, 0)        # WM_KEYDOWN
            b22.send_msg(combo, 0x0101, key, 0)        # WM_KEYUP
        assert b22.send_msg(combo, 0x0147, 0, 0) == index, "La lista no quedó en la opción pedida"
        time.sleep(0.5)
    else:
        b22.choose_item(pid, combo, index, 2)


def read_confirmation(pid):
    """Texto del diálogo propio de confirmación del modo de precios (ConfirmActionDialog)."""
    return b22.all_text(b22.dialog(pid, "Modo de precios"))


def answer_confirmation(pid, label):
    dlg = b22.dialog(pid, "Modo de precios")
    click_button(find_button(dlg, label))
    b22.closed(pid, "Modo de precios")


def open_prices_page(pid, hwnd):
    set_client_logical_size(hwnd, 960, 600, x_log=16, y_log=16)
    time.sleep(0.5)
    b22.goto(hwnd, "BackOffice", "Configuración")
    post_click_button(find_button(hwnd, FISCAL_BUTTON))
    dlg = b22.dialog(pid, "Datos fiscales e impuestos")
    click_button(find_button(dlg, "Precios"))
    time.sleep(0.5)
    return dlg


def close_dialog(pid, hwnd, dlg):
    click_button(find_button(dlg, "Cerrar"))
    b22.closed(pid, "Datos fiscales e impuestos")
    set_client_logical_size(hwnd, 1200, 720, x_log=16, y_log=16)
    time.sleep(0.4)


def run_profile(label, exe_path, touch):
    prof = "Táctil" if touch else "Estándar"
    tag = f"{label.lower()}_{'tactil' if touch else 'estandar'}"
    print(f"\n=== B25 en {label}, perfil {prof} ===", flush=True)
    assert os.path.exists(exe_path), f"No existe ejecutable: {exe_path}"
    work_dir = os.path.dirname(exe_path)
    with tempfile.TemporaryDirectory(prefix=f"cafeteria_b25_{label.lower()}_", ignore_cleanup_errors=True) as data_dir:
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
            for h, text in zip(b21.sorted_edits(hwnd_init), ["Dueno B25", OWNER_USER, "dueno@b25.local", OWNER_PASS, OWNER_PASS]):
                set_edit_text(h, text)
            click_button(next(h for (h, c, _t) in visible(hwnd_init) if c.lower() == "button"))
            hwnd_m1, _ = wait_for_window(p1.pid, "Cafetería ITCH II", exclude=("Primer Inicio",), timeout=15.0)
            user32.PostMessageW(hwnd_m1, WM_CLOSE, 0, 0)
            p1.wait(timeout=8)
            seed(db_path, now_str)
            with open(os.path.join(data_dir, "station_printer.cfg"), "w", encoding="utf-8") as f:
                f.write("\n".join(("profile=80mm", "nominal_width_mm=80", "characters_per_line=42",
                                   "printer_name=Impresora B25 inexistente", "")))

            p2, hwnd = login_window(exe_path, work_dir, env, OWNER_USER, OWNER_PASS)
            procs.append(p2)
            pid = p2.pid
            set_profile_touch(hwnd, touch)
            set_client_logical_size(hwnd, 1200, 720, x_log=16, y_log=16)
            time.sleep(0.4)
            assert db_one(db_path, "SELECT price_tax_mode FROM tax_settings") == "INCLUDED", "El modo inicial es incluido"

            # 1. Página «Precios» con el modo incluido
            dlg = open_prices_page(pid, hwnd)
            text = b22.all_text(dlg)
            assert "Modo actual: precios con el impuesto incluido" in text, f"Modo actual: {text}"
            b21.assert_dialog_ok(dlg, f"Precios, incluido {prof}", f"{tag}_precios_incluido.png")

            # 2. Elegir «sin impuesto»: ejemplo y confirmación; queda guardado
            pick_mode(pid, dlg, 1)
            time.sleep(0.5)
            text = b22.all_text(dlg)
            assert "Ejemplo: Café B25 (IVA 16 %)" in text and "$35.00" in text and "$40.60" in text, f"Ejemplo: {text}"
            b21.assert_dialog_ok(dlg, f"Precios, sin impuesto {prof}", f"{tag}_precios_agregado.png")
            post_click_button(find_button(dlg, "Guardar modo de precios"))
            asked = read_confirmation(pid)
            assert "Café B25" in asked and "$40.60" in asked and "ventas ya hechas no cambian" in asked, f"Confirmación: {asked}"
            answer_confirmation(pid, "Cancelar")
            time.sleep(0.6)
            assert db_one(db_path, "SELECT price_tax_mode FROM tax_settings") == "INCLUDED", "Cancelar no cambia el modo"
            post_click_button(find_button(dlg, "Guardar modo de precios"))
            read_confirmation(pid)
            answer_confirmation(pid, "Cambiar")
            time.sleep(0.6)
            assert db_one(db_path, "SELECT price_tax_mode FROM tax_settings") == "ADDED", "El modo quedó guardado"
            assert "Modo actual: precios sin impuesto" in b22.all_text(dlg), b22.all_text(dlg)
            close_dialog(pid, hwnd, dlg)

            b22.goto(hwnd, "Caja y Reportes", "Caja y turnos")
            set_edit_text(b21.sorted_edits(hwnd)[0], "500.00")
            post_click_button(next(h for (h, c, t) in visible(hwnd) if c.lower() == "button" and "Abrir Turno de Caja" in t))
            wait_messagebox_and_read(pid, "Turno Abierto", "Aceptar")

            # 3. Cuenta actual: Café × 2 = 70.00 + 11.20
            b22.goto(hwnd, "Punto de Venta", "Catálogo visual")
            add_from_card(hwnd, "Café B25")
            add_from_card(hwnd, "Café B25")
            set_edit_text(t18.search_field(hwnd), "")
            time.sleep(0.6)
            text = b22.all_text(hwnd)
            for part in ("Impuesto:", "$70.00", "$11.20", "$81.20"):
                assert part in text, f"Cuenta actual sin «{part}»: {text}"
            os.makedirs(QA_DIR, exist_ok=True)
            t18.capture_window_img(hwnd, os.path.join(QA_DIR, f"{tag}_cuenta.png"))

            # 4. Cobro en efectivo
            chk = b21.checkout(pid, hwnd, "Efectivo")
            text = b22.all_text(chk)
            for part in ("Productos", "$70.00", "Impuesto", "$11.20", "$81.20"):
                assert part in text, f"Cobro sin «{part}»: {text}"
            b21.assert_dialog_ok(chk, f"Cobro agregado {prof}", f"{tag}_cobro_efectivo.png")

            # 5. Con tarjeta: el cargo se calcula sobre 81.20
            b21.choose_method(pid, chk, "Tarjeta")
            time.sleep(0.4)
            text = b22.all_text(chk)
            assert "Cargo por pago con tarjeta" in text and "Impuesto" in text and "$11.20" in text, f"Cobro con tarjeta: {text}"
            surcharge = (8120 * 406 + 5000) // 10000 + 400   # el servicio es quien calcula; aquí solo se comprueba lo mostrado
            shown = f"${(8120 + surcharge) // 100}.{(8120 + surcharge) % 100:02d}"
            assert shown in text, f"Total con cargo {shown} no está en: {text}"
            b21.assert_dialog_ok(chk, f"Cobro agregado con tarjeta {prof}", f"{tag}_cobro_tarjeta.png")
            b21.choose_method(pid, chk, "Efectivo")
            time.sleep(0.4)

            # 6. Ticket: subtotal, impuesto y total; sin «incluido»
            ticket = b21.confirm_checkout(pid, chk)
            for part in ("Subtotal:", "$70.00", "IVA 16 %:", "$11.20", "TOTAL:", "$81.20"):
                assert part in ticket, f"Ticket sin «{part}»:\n{ticket}"
            assert "incluido" not in ticket and "Sin desglose" not in ticket, ticket
            assert ticket.index("Subtotal:") < ticket.index("IVA 16 %:") < ticket.index("TOTAL:"), ticket
            assert db_one(db_path, "SELECT total_cents FROM sales") == 8120 and db_one(db_path, "SELECT tax_added_cents FROM sales") == 1120
            assert db_one(db_path, "SELECT price_tax_mode FROM sales") == "ADDED"

            # Con turno abierto el modo no se puede cambiar
            dlg = open_prices_page(pid, hwnd)
            pick_mode(pid, dlg, 0)
            post_click_button(find_button(dlg, "Guardar modo de precios"))
            read_confirmation(pid)
            answer_confirmation(pid, "Cambiar")
            time.sleep(0.6)
            assert "turno abierto" in b22.all_text(dlg), b22.all_text(dlg)
            assert db_one(db_path, "SELECT price_tax_mode FROM tax_settings") == "ADDED"
            b21.assert_dialog_ok(dlg, f"Precios, con turno abierto {prof}", f"{tag}_precios_turno.png")
            close_dialog(pid, hwnd, dlg)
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
    for label, exe in (("Release", RELEASE_EXE), ("Debug", DEBUG_EXE)):
        for touch in (False, True):
            ensure_no_app_running()
            run_profile(label, exe, touch)
        if "--release-only" in sys.argv:
            print("\n[EXITO] Prueba B25 superada en Release (sin Debug por --release-only).", flush=True)
            return
    print("\n[EXITO TOTAL] Prueba B25 superada en Release y Debug.", flush=True)


if __name__ == "__main__":
    main()
