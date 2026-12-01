#!/usr/bin/env python3
"""
test_t21_unicode_fiscal.py - Prueba GUI de texto no latino en «Datos fiscales e impuestos» (T21b).

Ejecutable real, SQLite aislado (CAFETERIA_DATA_DIR), CAFETERIA_UPDATE_CHECK=0, en Release y Debug.
Usa únicamente SendInput con KEYEVENTF_UNICODE (sin Alt ni teclas sintéticas de sistema) y exige
antes de CADA llamada a SendInput que:
  - GetForegroundWindow() pertenezca al PID del app_desktop.exe bajo prueba, y
  - GetGUIThreadInfo(tid).hwndFocus sea exactamente el control Edit destino.
Si no se cumple tras reintentar hasta 2 s, falla sin enviar ninguna tecla.

Cobertura:
 1. Capturar razón social en árabe, identificador con dígitos en chino y nombre de impuesto en coreano.
 2. Verificar igualdad exacta del Edit tras cada escritura y esperar el aviso de guardado con timeout.
 3. Guardar, cerrar el diálogo, volver a abrir y verificar igualdad exacta byte a byte en los controles.
 4. Probar rechazo de U+200B (espacio de ancho cero) dentro del identificador esperando el mensaje de
    caracteres no permitidos y conservando intacto el identificador guardado previamente en SQLite.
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

sys.stdout.reconfigure(encoding="utf-8", errors="replace")
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from gui_dpi import (
    RELEASE_EXE,
    DEBUG_EXE,
    user32,
    WM_CLOSE,
    WM_LBUTTONDOWN,
    WM_LBUTTONUP,
    LVM_GETITEMCOUNT,
    enable_per_monitor_dpi,
    ensure_supported_system_dpi,
    ensure_no_app_running,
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
)
from fullscreen_layout_lib import select_list_row, read_listview_texts
from test_t18_visual_catalog import visible, statics_of, find_button, get_edit_text

INPUT_KEYBOARD = 1
KEYEVENTF_KEYUP = 0x0002
KEYEVENTF_UNICODE = 0x0004
GA_ROOT = 2
PROCESS_QUERY_LIMITED_INFORMATION = 0x1000
ULONG_PTR = ctypes.c_size_t


class MOUSEINPUT(ctypes.Structure):
    _fields_ = [
        ("dx", wintypes.LONG),
        ("dy", wintypes.LONG),
        ("mouseData", wintypes.DWORD),
        ("dwFlags", wintypes.DWORD),
        ("time", wintypes.DWORD),
        ("dwExtraInfo", ULONG_PTR),
    ]


class KEYBDINPUT(ctypes.Structure):
    _fields_ = [
        ("wVk", wintypes.WORD),
        ("wScan", wintypes.WORD),
        ("dwFlags", wintypes.DWORD),
        ("time", wintypes.DWORD),
        ("dwExtraInfo", ULONG_PTR),
    ]


class HARDWAREINPUT(ctypes.Structure):
    _fields_ = [
        ("uMsg", wintypes.DWORD),
        ("wParamL", wintypes.WORD),
        ("wParamH", wintypes.WORD),
    ]


class INPUT_UNION(ctypes.Union):
    _fields_ = [
        ("mi", MOUSEINPUT),
        ("ki", KEYBDINPUT),
        ("hi", HARDWAREINPUT),
    ]


class INPUT(ctypes.Structure):
    _fields_ = [
        ("type", wintypes.DWORD),
        ("union", INPUT_UNION),
    ]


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


_user32_err = ctypes.WinDLL("user32", use_last_error=True)
_user32_err.SendInput.argtypes = [wintypes.UINT, ctypes.POINTER(INPUT), ctypes.c_int]
_user32_err.SendInput.restype = wintypes.UINT

user32.SetForegroundWindow.argtypes = [wintypes.HWND]
user32.SetForegroundWindow.restype = wintypes.BOOL
user32.GetForegroundWindow.argtypes = []
user32.GetForegroundWindow.restype = wintypes.HWND
user32.BringWindowToTop.argtypes = [wintypes.HWND]
user32.BringWindowToTop.restype = wintypes.BOOL
user32.AllowSetForegroundWindow.argtypes = [wintypes.DWORD]
user32.AllowSetForegroundWindow.restype = wintypes.BOOL
user32.GetAncestor.argtypes = [wintypes.HWND, wintypes.UINT]
user32.GetAncestor.restype = wintypes.HWND
user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
user32.GetWindowThreadProcessId.restype = wintypes.DWORD
user32.GetGUIThreadInfo.argtypes = [wintypes.DWORD, ctypes.POINTER(GUITHREADINFO)]
user32.GetGUIThreadInfo.restype = wintypes.BOOL

_kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
_kernel32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
_kernel32.OpenProcess.restype = wintypes.HANDLE
_kernel32.QueryFullProcessImageNameW.argtypes = [
    wintypes.HANDLE,
    wintypes.DWORD,
    wintypes.LPWSTR,
    ctypes.POINTER(wintypes.DWORD),
]
_kernel32.QueryFullProcessImageNameW.restype = wintypes.BOOL
_kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
_kernel32.CloseHandle.restype = wintypes.BOOL

ARABIC_LEGAL_NAME = "مقهى القمة للقهوة المختصة"
CHINESE_TAX_ID = "税号一二三四五六"
KOREAN_TAX_NAME = "부가가치세"
REJECTED_TAX_ID = "RFC\u200b123456"

OWNER_USER = "dueno_t21"
OWNER_PASS = "ClaveT21!2026"
FISCAL_BUTTON = "Datos fiscales e impuestos..."


def _process_name_for_pid(pid):
    if not pid:
        return "<sin proceso>"
    handle = _kernel32.OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, False, pid)
    if not handle:
        return f"<pid={pid}, sin acceso>"
    try:
        buf = ctypes.create_unicode_buffer(1024)
        size = wintypes.DWORD(len(buf))
        if _kernel32.QueryFullProcessImageNameW(handle, 0, buf, ctypes.byref(size)):
            return os.path.basename(buf.value)
        return f"<pid={pid}, nombre desconocido>"
    finally:
        _kernel32.CloseHandle(handle)


def _inspect_foreground_and_focus():
    fg = user32.GetForegroundWindow()
    fg_pid = wintypes.DWORD(0)
    fg_tid = user32.GetWindowThreadProcessId(fg, ctypes.byref(fg_pid)) if fg else 0
    focus_hwnd = 0
    if fg_tid:
        gti = GUITHREADINFO()
        gti.cbSize = ctypes.sizeof(GUITHREADINFO)
        if user32.GetGUIThreadInfo(fg_tid, ctypes.byref(gti)):
            focus_hwnd = gti.hwndFocus or 0
    return fg or 0, fg_pid.value, fg_tid, focus_hwnd


def _format_focus_diag(expected_pid, expected_edit):
    fg, fg_pid, _fg_tid, focus_hwnd = _inspect_foreground_and_focus()
    fg_title = get_text(fg) if fg else ""
    fg_proc = _process_name_for_pid(fg_pid)
    return (
        f"esperado pid={expected_pid} edit=0x{expected_edit:X}; "
        f"actual GetForegroundWindow=0x{fg:X} (titulo={fg_title!r}, pid={fg_pid}, proceso={fg_proc!r}), "
        f"hwndFocus=0x{focus_hwnd:X}"
    )


def _check_foreground_and_focus(pid, hwnd_edit):
    fg, fg_pid, _fg_tid, focus_hwnd = _inspect_foreground_and_focus()
    return fg != 0 and fg_pid == pid and focus_hwnd == hwnd_edit


def _click_edit_for_focus(hwnd_edit):
    rc = get_rect(hwnd_edit)
    cx = max(2, (rc[2] - rc[0]) // 2)
    cy = max(2, (rc[3] - rc[1]) // 2)
    lparam = (cy << 16) | (cx & 0xFFFF)
    user32.PostMessageW(hwnd_edit, WM_LBUTTONDOWN, 1, lparam)
    time.sleep(0.02)
    user32.PostMessageW(hwnd_edit, WM_LBUTTONUP, 0, lparam)


def _ensure_edit_focus(pid, hwnd_edit, timeout=2.0):
    """Lleva al primer plano la ventana del proceso bajo prueba y enfoca hwnd_edit sin teclas sintéticas."""
    hwnd_top = user32.GetAncestor(hwnd_edit, GA_ROOT) or hwnd_edit
    deadline = time.time() + timeout
    while True:
        user32.AllowSetForegroundWindow(pid)
        user32.BringWindowToTop(hwnd_top)
        user32.SetForegroundWindow(hwnd_top)
        _click_edit_for_focus(hwnd_edit)
        time.sleep(0.06)
        if _check_foreground_and_focus(pid, hwnd_edit):
            return
        if time.time() >= deadline:
            raise AssertionError(
                "No se pudo confirmar primer plano y foco en el Edit destino tras 2 s; "
                "abortado SIN enviar ninguna tecla por SendInput. "
                + _format_focus_diag(pid, hwnd_edit)
            )


def safe_send_unicode(pid, hwnd_edit, text, focus_timeout=2.0, readback_timeout=2.0):
    """
    Limpia hwnd_edit, verifica primer plano del proceso pid y foco exacto en hwnd_edit,
    envía el texto mediante SendInput + KEYEVENTF_UNICODE y exige lectura idéntica.
    """
    # Limpieza previa del campo (el texto bajo prueba nunca se envía con WM_SETTEXT/WM_CHAR).
    set_edit_text(hwnd_edit, "")
    _ensure_edit_focus(pid, hwnd_edit, timeout=focus_timeout)

    utf16 = text.encode("utf-16-le")
    code_units = [int.from_bytes(utf16[i:i + 2], "little") for i in range(0, len(utf16), 2)]
    events = []
    for cu in code_units:
        ev_down = INPUT()
        ev_down.type = INPUT_KEYBOARD
        ev_down.union.ki = KEYBDINPUT(0, cu, KEYEVENTF_UNICODE, 0, 0)
        events.append(ev_down)

        ev_up = INPUT()
        ev_up.type = INPUT_KEYBOARD
        ev_up.union.ki = KEYBDINPUT(0, cu, KEYEVENTF_UNICODE | KEYEVENTF_KEYUP, 0, 0)
        events.append(ev_up)

    if events:
        # Comprobación obligatoria justo antes de llamar a SendInput.
        if not _check_foreground_and_focus(pid, hwnd_edit):
            raise AssertionError(
                "Se perdió el primer plano o el foco justo antes de SendInput; "
                "abortado SIN enviar ninguna tecla. "
                + _format_focus_diag(pid, hwnd_edit)
            )
        arr = (INPUT * len(events))(*events)
        sent = _user32_err.SendInput(len(events), arr, ctypes.sizeof(INPUT))
        if sent != len(events):
            err = ctypes.get_last_error()
            raise AssertionError(
                f"SendInput envió {sent}/{len(events)} eventos (GetLastError={err}; "
                + _format_focus_diag(pid, hwnd_edit)
                + ")"
            )

    # Esperar y exigir igualdad exacta en el Edit antes de continuar.
    deadline = time.time() + readback_timeout
    last_val = ""
    while True:
        last_val = get_edit_text(hwnd_edit)
        if last_val == text and last_val.encode("utf-8") == text.encode("utf-8"):
            return
        if time.time() >= deadline:
            raise AssertionError(
                f"El Edit destino no reflejó el texto escrito por SendInput: "
                f"esperado={text!r} ({text.encode('utf-8')!r}), "
                f"leido={last_val!r} ({last_val.encode('utf-8')!r})"
            )
        time.sleep(0.05)


def edits_in_order(hwnd):
    items = [(get_rect(h), h) for (h, c, _t) in visible(hwnd) if c.lower() == "edit"]
    items.sort(key=lambda x: (round(x[0][1] / 20), x[0][0]))
    return [h for _r, h in items]


def wait_dialog(pid, title, timeout=8.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        for w, t in find_windows_by_pid(pid):
            if t == title:
                time.sleep(0.35)
                return w
        time.sleep(0.1)
    raise AssertionError(f"No apareció el diálogo '{title}'")


def wait_closed(pid, title, timeout=8.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        if not any(t == title for _w, t in find_windows_by_pid(pid)):
            time.sleep(0.3)
            return
        time.sleep(0.1)
    raise AssertionError(f"El diálogo '{title}' no se cerró")


def all_static_text(hwnd):
    return " ".join(" ".join(statics_of(hwnd)).split())


def wait_for_dialog_message(hwnd_dlg, expected_substrings, label, timeout=5.0):
    """Espera con tiempo límite a que aparezca alguno de los mensajes esperados en el diálogo."""
    deadline = time.time() + timeout
    lowered_expected = [s.lower() for s in expected_substrings]
    last_text = ""
    while True:
        last_text = all_static_text(hwnd_dlg)
        low = last_text.lower()
        if any(sub in low for sub in lowered_expected):
            return last_text
        if time.time() >= deadline:
            raise AssertionError(
                f"[{label}] No apareció ninguno de los mensajes esperados {expected_substrings!r} "
                f"en {timeout:.1f} s. Textos visibles: {last_text!r}"
            )
        time.sleep(0.08)


def run_build(build_label, exe_path):
    ensure_no_app_running()
    assert os.path.exists(exe_path), f"No existe binario: {exe_path}"
    temp_dir = tempfile.mkdtemp(prefix=f"cafeteria_t21_unicode_{build_label.lower()}_")
    db_path = os.path.join(temp_dir, "cafeteria.db")
    env = os.environ.copy()
    env["CAFETERIA_DATA_DIR"] = temp_dir
    env["CAFETERIA_UPDATE_CHECK"] = "0"

    proc = subprocess.Popen([exe_path], cwd=os.path.dirname(exe_path), env=env)
    user32.AllowSetForegroundWindow(proc.pid)
    try:
        # 1. Alta inicial del Dueño
        hwnd_init, _ = wait_for_window(proc.pid, "Primer Inicio", timeout=15.0)
        eds = [h for (h, c, _t) in enum_children(hwnd_init) if c.lower() == "edit" and user32.IsWindowVisible(h)]
        set_edit_text(eds[0], "Dueño T21")
        set_edit_text(eds[1], OWNER_USER)
        set_edit_text(eds[2], "t21@itch.local")
        set_edit_text(eds[3], OWNER_PASS)
        set_edit_text(eds[4], OWNER_PASS)
        btns = [h for (h, c, _t) in enum_children(hwnd_init) if c.lower() == "button" and user32.IsWindowVisible(h)]
        post_click_button(btns[0])

        hwnd_main, _ = wait_for_window(
            proc.pid, "Cafetería ITCH II", exclude=["Primer Inicio", "Iniciar Sesión"], timeout=15.0
        )
        set_client_logical_size(hwnd_main, 1200, 720, x_log=16, y_log=16)
        time.sleep(0.4)

        # 2. Ir a BackOffice > Configuración y abrir «Datos fiscales e impuestos»
        click_sidebar_section(hwnd_main, "BackOffice")
        time.sleep(0.3)
        click_subnav(hwnd_main, "Configuración")
        time.sleep(0.45)

        post_click_button(find_button(hwnd_main, FISCAL_BUTTON))
        dlg = wait_dialog(proc.pid, "Datos fiscales e impuestos")

        # 3. Escribir datos fiscales no latinos con SendInput + KEYEVENTF_UNICODE (con verificación de foco y lectura)
        edits = edits_in_order(dlg)
        assert len(edits) == 6, f"[{build_label}] Se esperaban 6 campos en Negocio, encontrados {len(edits)}"
        safe_send_unicode(proc.pid, edits[0], "NIF")
        safe_send_unicode(proc.pid, edits[1], CHINESE_TAX_ID)
        safe_send_unicode(proc.pid, edits[2], ARABIC_LEGAL_NAME)
        safe_send_unicode(proc.pid, edits[3], "General")
        safe_send_unicode(proc.pid, edits[4], "Av. Tecnologico 1")
        safe_send_unicode(proc.pid, edits[5], "31000")

        click_button(find_button(dlg, "Guardar datos fiscales"))
        wait_for_dialog_message(dlg, ["datos fiscales guardados"], f"{build_label}:guardar_fiscal", timeout=5.0)

        # 4. Crear impuesto con nombre en coreano vía SendInput + KEYEVENTF_UNICODE
        click_button(find_button(dlg, "Impuestos"))
        time.sleep(0.4)
        click_button(find_button(dlg, "Nuevo"))
        time.sleep(0.2)
        tax_edits = edits_in_order(dlg)
        safe_send_unicode(proc.pid, tax_edits[0], KOREAN_TAX_NAME)
        safe_send_unicode(proc.pid, tax_edits[1], "16")
        click_button(find_button(dlg, "Agregar"))
        wait_for_dialog_message(dlg, ["impuesto agregado"], f"{build_label}:agregar_impuesto", timeout=5.0)

        # 5. Cerrar el diálogo y volver a abrirlo para verificar lectura exacta byte a byte desde controles
        user32.PostMessageW(dlg, WM_CLOSE, 0, 0)
        wait_closed(proc.pid, "Datos fiscales e impuestos")

        post_click_button(find_button(hwnd_main, FISCAL_BUTTON))
        dlg2 = wait_dialog(proc.pid, "Datos fiscales e impuestos")

        edits2 = edits_in_order(dlg2)
        read_id = get_edit_text(edits2[1])
        read_legal = get_edit_text(edits2[2])
        assert read_id.encode("utf-8") == CHINESE_TAX_ID.encode("utf-8"), (
            f"[{build_label}] Identificador chino alterado: esperado={CHINESE_TAX_ID.encode('utf-8')!r} "
            f"obtenido={read_id.encode('utf-8')!r}"
        )
        assert read_legal.encode("utf-8") == ARABIC_LEGAL_NAME.encode("utf-8"), (
            f"[{build_label}] Razón social árabe alterada: esperado={ARABIC_LEGAL_NAME.encode('utf-8')!r} "
            f"obtenido={read_legal.encode('utf-8')!r}"
        )

        # Verificar impuesto coreano en pestaña Impuestos (control Edit tras seleccionar fila 0 y lista)
        click_button(find_button(dlg2, "Impuestos"))
        time.sleep(0.4)
        lvs = [h for (h, c, _t) in visible(dlg2) if c.lower() == "syslistview32"]
        assert lvs and send_msg(lvs[0], LVM_GETITEMCOUNT, 0, 0) == 1, f"[{build_label}] Impuesto coreano no listado"
        _hdrs, _w, rows_txt, _rc, _rh, _h = read_listview_texts(lvs[0])
        assert rows_txt[0][0].encode("utf-8") == KOREAN_TAX_NAME.encode("utf-8"), (
            f"[{build_label}] Impuesto coreano en lista alterado: esperado={KOREAN_TAX_NAME.encode('utf-8')!r} "
            f"obtenido={rows_txt[0][0].encode('utf-8')!r}"
        )
        select_list_row(lvs[0], 0, settle=0.35)
        read_tax_edit = get_edit_text(edits_in_order(dlg2)[0])
        assert read_tax_edit.encode("utf-8") == KOREAN_TAX_NAME.encode("utf-8"), (
            f"[{build_label}] Impuesto coreano en Edit alterado: esperado={KOREAN_TAX_NAME.encode('utf-8')!r} "
            f"obtenido={read_tax_edit.encode('utf-8')!r}"
        )

        # 6. Caso rechazado: U+200B dentro del identificador
        click_button(find_button(dlg2, "Negocio"))
        time.sleep(0.35)
        edits3 = edits_in_order(dlg2)
        safe_send_unicode(proc.pid, edits3[1], REJECTED_TAX_ID)
        click_button(find_button(dlg2, "Guardar datos fiscales"))
        wait_for_dialog_message(
            dlg2,
            ["caracteres no permitidos", "no permitid"],
            f"{build_label}:rechazo_u200b",
            timeout=5.0,
        )

        # Confirmar en SQLite que el identificador chino válido sigue intacto
        con = sqlite3.connect(db_path)
        try:
            saved_id = con.execute("SELECT tax_id FROM business_fiscal WHERE id = 1").fetchone()[0]
        finally:
            con.close()
        assert saved_id.encode("utf-8") == CHINESE_TAX_ID.encode("utf-8"), (
            f"[{build_label}] El rechazo de U+200B alteró SQLite: {saved_id!r}"
        )

        user32.PostMessageW(dlg2, WM_CLOSE, 0, 0)
        wait_closed(proc.pid, "Datos fiscales e impuestos")
        user32.PostMessageW(hwnd_main, WM_CLOSE, 0, 0)
        proc.wait(timeout=8.0)

        print(
            f"[OK] {build_label}: árabe ({len(ARABIC_LEGAL_NAME.encode('utf-8'))} B), "
            f"chino ({len(CHINESE_TAX_ID.encode('utf-8'))} B), "
            f"coreano ({len(KOREAN_TAX_NAME.encode('utf-8'))} B) idénticos byte a byte y U+200B rechazado.",
            flush=True,
        )
    finally:
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=4.0)
            except Exception:
                proc.kill()
                proc.wait(timeout=2.0)
        shutil.rmtree(temp_dir, ignore_errors=True)


def main():
    enable_per_monitor_dpi()
    dpi, scale = ensure_supported_system_dpi()
    print(f"[INFO] test_t21_unicode_fiscal ejecutándose en DPI={dpi} (escala={scale})", flush=True)
    run_build("Release", RELEASE_EXE)
    run_build("Debug", DEBUG_EXE)
    print("\n[EXITO TOTAL] Prueba T21 Unicode fiscal superada en Release y Debug.", flush=True)


if __name__ == "__main__":
    main()
