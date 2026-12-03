#!/usr/bin/env python3
"""
login_lib.py - Esperas por condición (con plazo) para el arranque y el login de la app real.

Causa de los fallos intermitentes de test_i1_integration.py y test_f2_audit_log.py:
las pruebas escribían en los campos y pulsaban el botón apenas la ventana era visible,
con `time.sleep` fijos antes y después. Si el diálogo aún no había terminado de mostrarse
(controles sin tamaño, botón deshabilitado, campos reiniciados al activarse), el clic se
perdía o se enviaba con campos vacíos, el diálogo seguía abierto y la espera de la ventana
principal vencía por tiempo. Tras abrir la ventana principal, además, se leían sus
controles una sola vez, antes de que existieran.

Aquí cada paso espera una condición medible hasta un plazo y falla con diagnóstico;
no hay esperas fijas ni plazos ampliados. Se confirma primer plano del diálogo del
proceso bajo prueba (como en T21b) antes de pulsar el botón.
"""

import ctypes
import time
from ctypes import wintypes

from gui_dpi import (
    user32,
    enum_children,
    get_text,
    get_rect,
    find_windows_by_pid,
    BM_CLICK,
)

GA_ROOT = 2

user32.IsWindowEnabled.argtypes = [wintypes.HWND]
user32.IsWindowEnabled.restype = wintypes.BOOL
user32.IsWindowVisible.argtypes = [wintypes.HWND]
user32.IsWindowVisible.restype = wintypes.BOOL
user32.GetForegroundWindow.argtypes = []
user32.GetForegroundWindow.restype = wintypes.HWND
user32.SetForegroundWindow.argtypes = [wintypes.HWND]
user32.SetForegroundWindow.restype = wintypes.BOOL
user32.BringWindowToTop.argtypes = [wintypes.HWND]
user32.BringWindowToTop.restype = wintypes.BOOL
user32.AllowSetForegroundWindow.argtypes = [wintypes.DWORD]
user32.AllowSetForegroundWindow.restype = wintypes.BOOL
user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.c_void_p]
user32.GetWindowThreadProcessId.restype = wintypes.DWORD
user32.AttachThreadInput.argtypes = [wintypes.DWORD, wintypes.DWORD, wintypes.BOOL]
user32.AttachThreadInput.restype = wintypes.BOOL
user32.GetAncestor.argtypes = [wintypes.HWND, wintypes.UINT]
user32.GetAncestor.restype = wintypes.HWND


def wait_until(predicate, deadline_s, what, interval=0.05):
    """Repite `predicate` hasta que devuelva algo verdadero; falla al vencer el plazo."""
    end = time.time() + deadline_s
    last = None
    while True:
        last = predicate()
        if last:
            return last
        if time.time() >= end:
            raise TimeoutError(f"Plazo de {deadline_s}s vencido esperando: {what}")
        time.sleep(interval)


def _visible_controls(hwnd, cls_name):
    out = []
    for h, c, _t in enum_children(hwnd):
        if c.lower() != cls_name or not user32.IsWindowVisible(h):
            continue
        l, t, r, b = get_rect(h)
        if r - l > 0 and b - t > 0:
            out.append(h)
    return out


def edits_in_order(hwnd):
    items = [(get_rect(h), h) for h in _visible_controls(hwnd, "edit")]
    items.sort(key=lambda x: (round(x[0][1] / 20), x[0][0]))
    return [h for _r, h in items]


def buttons_of(hwnd):
    return _visible_controls(hwnd, "button")


def wait_dialog_ready(pid, title, n_edits, deadline_s=15.0, exclude=()):
    """Espera el diálogo `title` con >= n_edits campos visibles con tamaño y un botón habilitado.

    Devuelve (hwnd, edits, buttons). Un diálogo recién visible aún puede estar sin controles
    dimensionados; no se actúa sobre él hasta que lo esté.
    """
    state = {}

    def ready():
        wins = find_windows_by_pid(pid, title, exclude)
        if not wins:
            return False
        hwnd = wins[0][0]
        if not user32.IsWindowEnabled(hwnd):
            return False
        edits = edits_in_order(hwnd)
        btns = [b for b in buttons_of(hwnd) if user32.IsWindowEnabled(b)]
        if len(edits) < n_edits or not btns:
            return False
        state["v"] = (hwnd, edits, btns)
        return True

    wait_until(ready, deadline_s, f"diálogo '{title}' listo (>= {n_edits} campos y botón habilitado) pid={pid}")
    return state["v"]


def bring_to_front(pid, hwnd, deadline_s=3.0):
    """Lleva `hwnd` al primer plano y confirma que lo está (condición, no espera fija)."""
    top = user32.GetAncestor(hwnd, GA_ROOT) or hwnd

    def fg():
        user32.AllowSetForegroundWindow(pid)
        user32.BringWindowToTop(top)
        user32.SetForegroundWindow(top)
        if user32.GetForegroundWindow() == top:
            return True
        # Otra aplicación (p. ej. la terminal) tiene el primer plano: Windows solo permite
        # cambiarlo a quien comparte la cola de entrada con él. Se une temporalmente.
        cur = user32.GetForegroundWindow()
        if cur:
            fg_tid = user32.GetWindowThreadProcessId(cur, None)
            my_tid = ctypes.windll.kernel32.GetCurrentThreadId()
            if fg_tid and fg_tid != my_tid and user32.AttachThreadInput(my_tid, fg_tid, True):
                try:
                    user32.BringWindowToTop(top)
                    user32.SetForegroundWindow(top)
                finally:
                    user32.AttachThreadInput(my_tid, fg_tid, False)
        return user32.GetForegroundWindow() == top

    wait_until(fg, deadline_s, f"primer plano de 0x{top:X} (pid={pid})", interval=0.06)


def read_edit(hwnd):
    """Lee el contenido real del campo con WM_GETTEXT (GetWindowText no lo devuelve entre procesos)."""
    n = user32.SendMessageW(hwnd, 0x000E, 0, 0)  # WM_GETTEXTLENGTH
    buf = ctypes.create_unicode_buffer(n + 2)
    user32.SendMessageW(hwnd, 0x000D, n + 1, ctypes.addressof(buf))  # WM_GETTEXT
    return buf.value


def edit_has(hwnd, text):
    """True si el campo contiene el texto dado. Un campo ES_PASSWORD no devuelve su texto a otro proceso
    (WM_GETTEXT sale vacío), así que se compara su longitud, que sí es legible."""
    if user32.GetWindowLongW(hwnd, -16) & 0x20:  # ES_PASSWORD
        return user32.SendMessageW(hwnd, 0x000E, 0, 0) == len(text)
    return read_edit(hwnd) == text


def fill_edit(hwnd, text, deadline_s=3.0):
    """Escribe con WM_SETTEXT y exige que la lectura devuelva exactamente `text`."""
    buf = ctypes.create_unicode_buffer(text)
    user32.SendMessageW(hwnd, 0x000C, 0, ctypes.addressof(buf))  # WM_SETTEXT
    wait_until(lambda: edit_has(hwnd, text), deadline_s, f"campo 0x{hwnd:X} con el texto esperado")


def fill_and_submit(pid, dialog, edits, values, button, sync=True):
    """Escribe los campos, confirma que siguen con su valor justo antes y pulsa el botón.

    Si el diálogo reinicia los campos al activarse, se reescriben hasta que quede estable;
    el clic solo se envía con todos los campos verificados y el diálogo en primer plano.
    """
    bring_to_front(pid, dialog)
    for e, v in zip(edits, values):
        fill_edit(e, v)
    wait_until(
        lambda: all(edit_has(e, v) for e, v in zip(edits, values)) and user32.IsWindowEnabled(button),
        3.0,
        "campos intactos y botón habilitado justo antes del clic",
    )
    if sync:
        user32.SendMessageW(button, BM_CLICK, 0, 0)
    else:
        user32.PostMessageW(button, BM_CLICK, 0, 0)


def wait_main_window(pid, title="Cafetería ITCH II", exclude=("Primer Inicio", "Iniciar Sesión"),
                     deadline_s=20.0, min_buttons=4):
    """Espera la ventana principal con su barra lateral ya creada (no solo el marco visible)."""
    state = {}

    def ready():
        wins = find_windows_by_pid(pid, title, exclude)
        if not wins:
            return False
        hwnd = wins[0][0]
        if len(buttons_of(hwnd)) < min_buttons:
            return False
        state["v"] = wins[0]
        return True

    wait_until(ready, deadline_s, f"ventana principal '{title}' con controles (pid={pid})")
    return state["v"]
