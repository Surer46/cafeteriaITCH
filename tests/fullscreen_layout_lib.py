#!/usr/bin/env python3
"""
fullscreen_layout_lib.py - Módulo compartido de medición de aprovechamiento de espacio (T16 / I7).

Usado por tests/measure_fullscreen_space.py (reporte + capturas en qa_visual/fullscreen/)
y por tests/test_t16_fullscreen_layout.py (prueba permanente con aserciones).
"""

import ctypes
from ctypes import wintypes
import datetime
import os
import shutil
import sqlite3
import subprocess
import sys
import tempfile
import time
from PIL import Image

sys.stdout.reconfigure(encoding="utf-8", errors="replace")
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from gui_dpi import (
    user32,
    gdi32,
    enable_per_monitor_dpi,
    ensure_supported_system_dpi,
    format_dpi_info,
    get_window_dpi,
    get_window_scale,
    measure_text_extent,
    min_px,
    select_list_row,
    set_window_logical_size,
)

kernel32 = ctypes.WinDLL("kernel32", use_last_error=True)
WNDENUMPROC = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)

user32.EnumWindows.argtypes = [WNDENUMPROC, wintypes.LPARAM]
user32.EnumWindows.restype = wintypes.BOOL
user32.EnumChildWindows.argtypes = [wintypes.HWND, WNDENUMPROC, wintypes.LPARAM]
user32.EnumChildWindows.restype = wintypes.BOOL
user32.GetWindowThreadProcessId.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.DWORD)]
user32.GetWindowThreadProcessId.restype = wintypes.DWORD
user32.GetWindowRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
user32.GetWindowRect.restype = wintypes.BOOL
user32.GetClientRect.argtypes = [wintypes.HWND, ctypes.POINTER(wintypes.RECT)]
user32.GetClientRect.restype = wintypes.BOOL
user32.GetParent.argtypes = [wintypes.HWND]
user32.GetParent.restype = wintypes.HWND
user32.IsWindowVisible.argtypes = [wintypes.HWND]
user32.IsWindowVisible.restype = wintypes.BOOL
user32.GetWindowLongW.argtypes = [wintypes.HWND, ctypes.c_int]
user32.GetWindowLongW.restype = ctypes.c_long
user32.GetWindowDC.argtypes = [wintypes.HWND]
user32.GetWindowDC.restype = wintypes.HDC
user32.PrintWindow.argtypes = [wintypes.HWND, wintypes.HDC, wintypes.UINT]
user32.PrintWindow.restype = wintypes.BOOL
user32.MonitorFromWindow.argtypes = [wintypes.HWND, wintypes.DWORD]
user32.MonitorFromWindow.restype = wintypes.HMONITOR

gdi32.CreateCompatibleBitmap.argtypes = [wintypes.HDC, ctypes.c_int, ctypes.c_int]
gdi32.CreateCompatibleBitmap.restype = wintypes.HBITMAP
gdi32.GetDIBits.argtypes = [
    wintypes.HDC, wintypes.HBITMAP, wintypes.UINT, wintypes.UINT,
    ctypes.c_void_p, ctypes.c_void_p, wintypes.UINT,
]
gdi32.GetDIBits.restype = ctypes.c_int

kernel32.OpenProcess.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.DWORD]
kernel32.OpenProcess.restype = wintypes.HANDLE
kernel32.CloseHandle.argtypes = [wintypes.HANDLE]
kernel32.CloseHandle.restype = wintypes.BOOL
kernel32.VirtualAllocEx.argtypes = [wintypes.HANDLE, ctypes.c_void_p, ctypes.c_size_t, wintypes.DWORD, wintypes.DWORD]
kernel32.VirtualAllocEx.restype = ctypes.c_void_p
kernel32.VirtualFreeEx.argtypes = [wintypes.HANDLE, ctypes.c_void_p, ctypes.c_size_t, wintypes.DWORD]
kernel32.VirtualFreeEx.restype = wintypes.BOOL
kernel32.WriteProcessMemory.argtypes = [wintypes.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
kernel32.WriteProcessMemory.restype = wintypes.BOOL
kernel32.ReadProcessMemory.argtypes = [wintypes.HANDLE, ctypes.c_void_p, ctypes.c_void_p, ctypes.c_size_t, ctypes.POINTER(ctypes.c_size_t)]
kernel32.ReadProcessMemory.restype = wintypes.BOOL

GWL_STYLE = -16
WS_CAPTION = 0x00C00000
WS_VSCROLL = 0x00200000
WS_HSCROLL = 0x00100000
WM_SETTEXT = 0x000C
WM_CLOSE = 0x0010
WM_COMMAND = 0x0111
BM_CLICK = 0x00F5
MONITOR_DEFAULTTONEAREST = 2

LVM_FIRST = 0x1000
LVM_GETITEMCOUNT = LVM_FIRST + 4
LVM_GETITEMRECT = LVM_FIRST + 14
LVM_GETCOLUMNWIDTH = LVM_FIRST + 29
LVM_GETHEADER = LVM_FIRST + 31
LVM_GETITEMTEXTW = LVM_FIRST + 115
LVIR_BOUNDS = 0

HDM_FIRST = 0x1200
HDM_GETITEMCOUNT = HDM_FIRST + 0
HDM_GETITEMW = HDM_FIRST + 11
HDI_TEXT = 0x0002

PROCESS_VM_OPERATION = 0x0008
PROCESS_VM_READ = 0x0010
PROCESS_VM_WRITE = 0x0020
MEM_COMMIT = 0x1000
MEM_RESERVE = 0x2000
MEM_RELEASE = 0x8000
PAGE_READWRITE = 0x04

BG_RGB = (245, 245, 247)
BG_TOL = 6

# Umbrales de la sección 3 de Prompts/plan-2026-11-21-T16-neon.md (no relajar).
MIN_UNION_W_PCT = 93.0
MIN_UNION_H_PCT = 88.0
MAX_H_GAP_PCT = 5.0
MAX_V_GAP_PCT = 8.0


class MONITORINFO(ctypes.Structure):
    _fields_ = [
        ("cbSize", wintypes.DWORD),
        ("rcMonitor", wintypes.RECT),
        ("rcWork", wintypes.RECT),
        ("dwFlags", wintypes.DWORD),
    ]


class BITMAPINFOHEADER(ctypes.Structure):
    _fields_ = [
        ("biSize", wintypes.DWORD),
        ("biWidth", wintypes.LONG),
        ("biHeight", wintypes.LONG),
        ("biPlanes", wintypes.WORD),
        ("biBitCount", wintypes.WORD),
        ("biCompression", wintypes.DWORD),
        ("biSizeImage", wintypes.DWORD),
        ("biXPelsPerMeter", wintypes.LONG),
        ("biYPelsPerMeter", wintypes.LONG),
        ("biClrUsed", wintypes.DWORD),
        ("biClrImportant", wintypes.DWORD),
    ]


class BITMAPINFO(ctypes.Structure):
    _fields_ = [
        ("bmiHeader", BITMAPINFOHEADER),
        ("bmiColors", wintypes.DWORD * 3),
    ]


class LVITEMW(ctypes.Structure):
    _fields_ = [
        ("mask", wintypes.UINT),
        ("iItem", ctypes.c_int),
        ("iSubItem", ctypes.c_int),
        ("state", wintypes.UINT),
        ("stateMask", wintypes.UINT),
        ("pszText", ctypes.c_void_p),
        ("cchTextMax", ctypes.c_int),
        ("iImage", ctypes.c_int),
        ("lParam", ctypes.c_ssize_t),
        ("iIndent", ctypes.c_int),
        ("iGroupId", ctypes.c_int),
        ("cColumns", wintypes.UINT),
        ("puColumns", ctypes.c_void_p),
        ("piColFmt", ctypes.c_void_p),
        ("iGroup", ctypes.c_int),
    ]


class HDITEMW(ctypes.Structure):
    _fields_ = [
        ("mask", wintypes.UINT),
        ("cxy", ctypes.c_int),
        ("pszText", ctypes.c_void_p),
        ("hbm", wintypes.HANDLE),
        ("cchTextMax", ctypes.c_int),
        ("fmt", ctypes.c_int),
        ("lParam", ctypes.c_ssize_t),
        ("iImage", ctypes.c_int),
        ("iOrder", ctypes.c_int),
        ("type", wintypes.UINT),
        ("pvFilter", ctypes.c_void_p),
        ("state", wintypes.UINT),
    ]


def get_window_pid(hwnd):
    pid = wintypes.DWORD()
    user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
    return pid.value


def get_rect(hwnd):
    rc = wintypes.RECT()
    user32.GetWindowRect(hwnd, ctypes.byref(rc))
    return (rc.left, rc.top, rc.right, rc.bottom)


def get_text(hwnd):
    ln = user32.GetWindowTextLengthW(hwnd)
    if ln <= 0:
        return ""
    buf = ctypes.create_unicode_buffer(ln + 2)
    user32.GetWindowTextW(hwnd, buf, ln + 2)
    return buf.value


def get_class(hwnd):
    buf = ctypes.create_unicode_buffer(128)
    user32.GetClassNameW(hwnd, buf, 128)
    return buf.value


def find_windows_by_pid(pid, title_sub="", exclude=None):
    found = []

    def cb(hwnd, _):
        if user32.IsWindowVisible(hwnd) and get_window_pid(hwnd) == pid:
            t = get_text(hwnd)
            if exclude and any(ex.lower() in t.lower() for ex in exclude):
                return True
            if not title_sub or title_sub.lower() in t.lower():
                found.append((hwnd, t))
        return True

    user32.EnumWindows(WNDENUMPROC(cb), 0)
    return found


def wait_window(pid, title_sub, exclude=None, timeout=12.0):
    deadline = time.time() + timeout
    while time.time() < deadline:
        wins = find_windows_by_pid(pid, title_sub, exclude)
        if wins:
            return wins[0]
        time.sleep(0.15)
    raise TimeoutError(f"Timeout esperando ventana '{title_sub}' (PID {pid})")


def enum_children(parent_hwnd):
    out = []

    def cb(hwnd, _):
        out.append((hwnd, get_class(hwnd), get_text(hwnd)))
        return True

    user32.EnumChildWindows(parent_hwnd, WNDENUMPROC(cb), 0)
    return out


def set_text(hwnd, text):
    buf = ctypes.create_unicode_buffer(text)
    user32.SendMessageW(hwnd, WM_SETTEXT, 0, ctypes.addressof(buf))


def send_click(hwnd):
    user32.SendMessageW(hwnd, BM_CLICK, 0, 0)


def post_click(hwnd):
    user32.PostMessageW(hwnd, BM_CLICK, 0, 0)


def get_monitor_size(hwnd):
    hmon = user32.MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST)
    mi = MONITORINFO()
    mi.cbSize = ctypes.sizeof(MONITORINFO)
    user32.GetMonitorInfoW(hmon, ctypes.byref(mi))
    r = mi.rcMonitor
    return (r.right - r.left, r.bottom - r.top, (r.left, r.top, r.right, r.bottom))


def capture_window_img(hwnd, out_path=None):
    user32.SetForegroundWindow(hwnd)
    time.sleep(0.25)
    l, t, r, b = get_rect(hwnd)
    w, h = r - l, b - t
    assert w > 0 and h > 0, f"Rect inválido {w}x{h}"
    hdc = user32.GetWindowDC(hwnd)
    mem_dc = gdi32.CreateCompatibleDC(hdc)
    bmp = gdi32.CreateCompatibleBitmap(hdc, w, h)
    old = gdi32.SelectObject(mem_dc, bmp)
    user32.PrintWindow(hwnd, mem_dc, 2)
    bmi = BITMAPINFO()
    bmi.bmiHeader.biSize = ctypes.sizeof(BITMAPINFOHEADER)
    bmi.bmiHeader.biWidth = w
    bmi.bmiHeader.biHeight = -h
    bmi.bmiHeader.biPlanes = 1
    bmi.bmiHeader.biBitCount = 32
    bmi.bmiHeader.biCompression = 0
    buf = ctypes.create_string_buffer(w * h * 4)
    gdi32.GetDIBits(mem_dc, bmp, 0, h, buf, ctypes.byref(bmi), 0)
    gdi32.SelectObject(mem_dc, old)
    gdi32.DeleteObject(bmp)
    gdi32.DeleteDC(mem_dc)
    user32.ReleaseDC(hwnd, hdc)
    img = Image.frombuffer("RGBA", (w, h), buf, "raw", "BGRA", 0, 1).convert("RGB")
    if out_path:
        os.makedirs(os.path.dirname(out_path), exist_ok=True)
        img.save(out_path)
    return img, (l, t, r, b)


def find_content_container(hwnd_main):
    """Localiza content_container_ (hijo directo de MainWindow a la derecha de sidebar y debajo de subnav)."""
    ml, mt, mr, mb = get_rect(hwnd_main)
    direct = []
    for h, cls, txt in enum_children(hwnd_main):
        if user32.GetParent(h) == hwnd_main and user32.IsWindowVisible(h):
            r = get_rect(h)
            w, hh = r[2] - r[0], r[3] - r[1]
            if w > 0 and hh > 0:
                direct.append((h, cls, r, w * hh))
    # Geometría real, sin umbrales en píxeles (la barra lateral mide distinto según la escala):
    # - barra lateral: hijo pegado al borde izquierdo y más alto que ancho;
    # - barras superiores (cabecera y subnav): hijos más anchos que altos que llegan al borde
    #   derecho y no son el de mayor área (ese es el contenido); cuenta su borde inferior más bajo;
    # - contenido: hijos a la derecha de la barra lateral y debajo de la barra superior.
    assert direct, "No hay hijos directos visibles en la ventana principal"
    left_edge = min(d[2][0] for d in direct)
    right_edge = max(d[2][2] for d in direct)
    side_bars = [d for d in direct if d[2][0] == left_edge and (d[2][3] - d[2][1]) > (d[2][2] - d[2][0])]
    assert side_bars, f"No se encontró la barra lateral entre hijos directos: {direct}"
    side_right = max(d[2][2] for d in side_bars)
    largest = max(direct, key=lambda d: d[3])
    top_bars = [d for d in direct
                if d is not largest and d[2][2] == right_edge
                and (d[2][2] - d[2][0]) > (d[2][3] - d[2][1])
                and d[2][0] <= side_right]
    assert top_bars, f"No se encontró la barra superior entre hijos directos: {direct}"
    top_bottom = max(d[2][3] for d in top_bars)
    candidates = [d for d in direct if d[2][0] >= side_right and d[2][1] >= top_bottom]
    assert candidates, f"No se encontró content_container_ entre hijos directos: {direct}"
    best = max(candidates, key=lambda d: d[3])
    return best[0], best[2]


def read_listview_texts(hwnd_list, max_rows=15):
    """Lee encabezados y celdas de un SysListView32 en otro proceso."""
    pid = get_window_pid(hwnd_list)
    h_proc = kernel32.OpenProcess(PROCESS_VM_OPERATION | PROCESS_VM_READ | PROCESS_VM_WRITE, False, pid)
    if not h_proc:
        return [], [], []
    try:
        hdr = user32.SendMessageW(hwnd_list, LVM_GETHEADER, 0, 0)
        col_count = user32.SendMessageW(hdr, HDM_GETITEMCOUNT, 0, 0) if hdr else 0
        row_count = user32.SendMessageW(hwnd_list, LVM_GETITEMCOUNT, 0, 0)

        buf_sz = 1024
        remote_struct = kernel32.VirtualAllocEx(h_proc, None, 256, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE)
        remote_text = kernel32.VirtualAllocEx(h_proc, None, buf_sz * 2, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE)
        if not remote_struct or not remote_text:
            return [], [], []

        headers = []
        col_widths = []
        try:
            for c in range(col_count):
                col_widths.append(user32.SendMessageW(hwnd_list, LVM_GETCOLUMNWIDTH, c, 0))
                hdi = HDITEMW()
                hdi.mask = HDI_TEXT
                hdi.pszText = remote_text
                hdi.cchTextMax = buf_sz
                written = ctypes.c_size_t(0)
                kernel32.WriteProcessMemory(h_proc, remote_struct, ctypes.byref(hdi), ctypes.sizeof(hdi), ctypes.byref(written))
                user32.SendMessageW(hdr, HDM_GETITEMW, c, remote_struct)
                local_buf = ctypes.create_unicode_buffer(buf_sz)
                read_n = ctypes.c_size_t(0)
                kernel32.ReadProcessMemory(h_proc, remote_text, local_buf, buf_sz * 2, ctypes.byref(read_n))
                headers.append(local_buf.value)

            rows = []
            for r in range(min(row_count, max_rows)):
                row_vals = []
                for c in range(col_count):
                    lvi = LVITEMW()
                    lvi.iSubItem = c
                    lvi.pszText = remote_text
                    lvi.cchTextMax = buf_sz
                    written = ctypes.c_size_t(0)
                    kernel32.WriteProcessMemory(h_proc, remote_struct, ctypes.byref(lvi), ctypes.sizeof(lvi), ctypes.byref(written))
                    user32.SendMessageW(hwnd_list, LVM_GETITEMTEXTW, r, remote_struct)
                    local_buf = ctypes.create_unicode_buffer(buf_sz)
                    read_n = ctypes.c_size_t(0)
                    kernel32.ReadProcessMemory(h_proc, remote_text, local_buf, buf_sz * 2, ctypes.byref(read_n))
                    row_vals.append(local_buf.value)
                rows.append(row_vals)

            # Medir alto de fila 0 vía LVM_GETITEMRECT
            row_h = 0
            if row_count > 0:
                rc = wintypes.RECT()
                rc.left = LVIR_BOUNDS
                written = ctypes.c_size_t(0)
                kernel32.WriteProcessMemory(h_proc, remote_struct, ctypes.byref(rc), ctypes.sizeof(rc), ctypes.byref(written))
                if user32.SendMessageW(hwnd_list, LVM_GETITEMRECT, 0, remote_struct):
                    read_n = ctypes.c_size_t(0)
                    kernel32.ReadProcessMemory(h_proc, remote_struct, ctypes.byref(rc), ctypes.sizeof(rc), ctypes.byref(read_n))
                    row_h = rc.bottom - rc.top
            return headers, col_widths, rows, row_count, row_h, hdr
        finally:
            kernel32.VirtualFreeEx(h_proc, remote_struct, 0, MEM_RELEASE)
            kernel32.VirtualFreeEx(h_proc, remote_text, 0, MEM_RELEASE)
    finally:
        kernel32.CloseHandle(h_proc)


SB_HORZ = 0
SB_VERT = 1
SIF_RANGE = 0x0001
SIF_PAGE = 0x0002


class SCROLLINFO(ctypes.Structure):
    _fields_ = [
        ("cbSize", wintypes.UINT),
        ("fMask", wintypes.UINT),
        ("nMin", ctypes.c_int),
        ("nMax", ctypes.c_int),
        ("nPage", wintypes.UINT),
        ("nPos", ctypes.c_int),
        ("nTrackPos", ctypes.c_int),
    ]


user32.GetScrollInfo.argtypes = [wintypes.HWND, ctypes.c_int, ctypes.POINTER(SCROLLINFO)]
user32.GetScrollInfo.restype = wintypes.BOOL


def detect_panel_scrollbars(content_hwnd):
    """Detecta si algún contenedor desplazable (wxWindowNR) en content_hwnd tiene barra horizontal o vertical."""
    has_h = False
    has_v = False
    for h, cls, _txt in enum_children(content_hwnd):
        if cls.lower() != "wxwindownr" or not user32.IsWindowVisible(h):
            continue
        st = user32.GetWindowLongW(h, GWL_STYLE)
        if st & WS_HSCROLL:
            has_h = True
        else:
            si_h = SCROLLINFO()
            si_h.cbSize = ctypes.sizeof(SCROLLINFO)
            si_h.fMask = SIF_RANGE | SIF_PAGE
            if user32.GetScrollInfo(h, SB_HORZ, ctypes.byref(si_h)):
                if si_h.nMax > si_h.nMin and (si_h.nPage == 0 or (si_h.nMax - si_h.nMin + 1) > int(si_h.nPage)):
                    has_h = True
        if st & WS_VSCROLL:
            has_v = True
        else:
            si_v = SCROLLINFO()
            si_v.cbSize = ctypes.sizeof(SCROLLINFO)
            si_v.fMask = SIF_RANGE | SIF_PAGE
            if user32.GetScrollInfo(h, SB_VERT, ctypes.byref(si_v)):
                if si_v.nMax > si_v.nMin and (si_v.nPage == 0 or (si_v.nMax - si_v.nMin + 1) > int(si_v.nPage)):
                    has_v = True
    return has_h, has_v


def detect_clipped_static_texts(content_hwnd):
    """Detecta wxStaticText visibles dentro de content_hwnd cuyo alto no alcanza para sus líneas."""
    clipped = []
    c_rect = get_rect(content_hwnd)
    cl, ct, cr, cb = c_rect
    for h, cls, txt in enum_children(content_hwnd):
        if cls.lower() != "static" or not user32.IsWindowVisible(h):
            continue
        if not txt or not txt.strip():
            continue
        r = get_rect(h)
        win_w = r[2] - r[0]
        win_h = r[3] - r[1]
        if win_w <= 2 or win_h <= 2:
            continue
        # Ignorar etiquetas completamente fuera del área de contenido
        if r[2] <= cl or r[0] >= cr or r[3] <= ct or r[1] >= cb:
            continue
        _sample_w, line_h = measure_text_extent(h, "Ág")
        if line_h <= 0:
            continue
        norm = txt.replace("\r\n", "\n").replace("\r", "\n")
        raw_lines = norm.split("\n")
        if len(raw_lines) > 1 and raw_lines[-1] == "":
            raw_lines = raw_lines[:-1]
        total_lines = 0
        for ln in raw_lines:
            if not ln:
                total_lines += 1
                continue
            tw, _th = measure_text_extent(h, ln)
            if tw <= win_w + 2:
                total_lines += 1
            else:
                # Simular envoltura por palabras que realiza el control Static de Windows
                words = ln.split(" ")
                cur = ""
                wrapped_cnt = 1
                for w in words:
                    cand = w if not cur else f"{cur} {w}"
                    if cur and measure_text_extent(h, cand)[0] > win_w + 2:
                        wrapped_cnt += 1
                        cur = w
                    else:
                        cur = cand
                total_lines += wrapped_cnt
        need_h = total_lines * line_h
        if need_h > win_h + 2:
            snippet = " ".join(norm.split())
            if len(snippet) > 30:
                snippet = snippet[:27] + "..."
            clipped.append(f'"{snippet}"({need_h}>{win_h}px,{total_lines}L)')
    return "; ".join(clipped) if clipped else "-"


def is_descendant(hwnd, ancestor):
    cur = user32.GetParent(hwnd)
    while cur:
        if cur == ancestor:
            return True
        cur = user32.GetParent(cur)
    return False


def longest_false_run(arr):
    best = 0
    cur = 0
    for v in arr:
        if not v:
            cur += 1
            if cur > best:
                best = cur
        else:
            cur = 0
    return best


def measure_view(hwnd_main, img, win_rect, profile, screen_id, scale):
    content_hwnd, c_rect = find_content_container(hwnd_main)
    cl, ct, cr, cb = c_rect
    cw, ch = cr - cl, cb - ct

    all_children = enum_children(content_hwnd)
    # Determinar qué controles tienen hijos visibles (contenedores puros)
    parents_with_vis_child = set()
    vis_children = []
    for h, cls, txt in all_children:
        if user32.IsWindowVisible(h):
            r = get_rect(h)
            if r[2] > r[0] and r[3] > r[1]:
                vis_children.append((h, cls, txt, r))
                parents_with_vis_child.add(user32.GetParent(h))

    LEAF_CLASSES = {
        "button", "edit", "static", "syslistview32", "combobox", "listbox",
        "msctls_progress32", "sysdatetimepick32", "sysheader32",
    }

    leaf_rects = []
    list_summaries = []
    scrolled_summaries = []

    for h, cls, txt, r in vis_children:
        cls_l = cls.lower()
        # Recortar al rectángulo de content_container_
        xl = max(cl, r[0])
        yt = max(ct, r[1])
        xr = min(cr, r[2])
        yb = min(cb, r[3])
        if xr <= xl or yb <= yt:
            continue

        is_leaf = cls_l in LEAF_CLASSES
        if not is_leaf and cls_l == "wxwindownr":
            has_kids = h in parents_with_vis_child
            w, hh = r[2] - r[0], r[3] - r[1]
            # Controles personalizados hoja (ToggleSwitch, TouchComboBox, preview de imagen)
            if not has_kids and w < cw * 0.6 and hh < ch * 0.6:
                is_leaf = True
        if is_leaf:
            leaf_rects.append((xl - cl, yt - ct, xr - cl, yb - ct))

        # Medir SysListView32
        if cls_l == "syslistview32":
            res = read_listview_texts(h)
            if len(res) == 6:
                headers, col_ws, rows, item_cnt, row_h, hdr_hwnd = res
                hdr_h = 0
                if hdr_hwnd:
                    hr = get_rect(hdr_hwnd)
                    hdr_h = max(0, hr[3] - hr[1])
                crc = wintypes.RECT()
                user32.GetClientRect(h, ctypes.byref(crc))
                body_h = max(0, (crc.bottom - crc.top) - hdr_h)
                eff_row_h = row_h if row_h > 0 else min_px(24, scale)
                vis_rows = body_h // eff_row_h if eff_row_h > 0 else 0

                pad = min_px(12, scale)
                spare_thr = min_px(40, scale)
                clipped_cols = []
                spare_cols = []
                for idx, cw_col in enumerate(col_ws):
                    h_txt = headers[idx] if idx < len(headers) else f"c{idx}"
                    max_tw = measure_text_extent(hdr_hwnd, h_txt)[0] + pad if (hdr_hwnd and h_txt) else 0
                    for row in rows:
                        if idx < len(row) and row[idx]:
                            tw = measure_text_extent(h, row[idx])[0] + pad
                            if tw > max_tw:
                                max_tw = tw
                    if max_tw > cw_col:
                        clipped_cols.append(f"{h_txt}({max_tw}>{cw_col})")
                    elif cw_col - max_tw >= spare_thr:
                        spare_cols.append(f"{h_txt}(+{cw_col - max_tw})")

                clip_vs_spare = ""
                if clipped_cols and spare_cols:
                    clip_vs_spare = f"CLIP[{','.join(clipped_cols)}]/SOBRA[{','.join(spare_cols)}]"
                elif clipped_cols:
                    clip_vs_spare = f"CLIP[{','.join(clipped_cols)}]"
                else:
                    clip_vs_spare = "OK"
                list_cw = crc.right - crc.left
                sum_col_w = sum(col_ws)
                fill_pct = (100.0 * sum_col_w / list_cw) if list_cw > 0 else 0.0
                list_summaries.append(f"LV({body_h}px,{vis_rows}f/{item_cnt}it,cols={fill_pct:.0f}%,{clip_vs_spare})")

        # Medir contenedores con scroll vertical (p.ej. lista de permisos en Roles)
        if cls_l == "wxwindownr":
            st = user32.GetWindowLongW(h, GWL_STYLE)
            if st & WS_VSCROLL:
                # Contar controles hijos visibles dentro del viewport de este scroll
                sh = yb - yt
                in_view = 0
                total_toggle = 0
                for ch_h, ch_cls, _ch_t, ch_r in vis_children:
                    if is_descendant(ch_h, h) and ch_cls.lower() == "wxwindownr" and ch_h not in parents_with_vis_child:
                        cw_k = ch_r[2] - ch_r[0]
                        ch_k = ch_r[3] - ch_r[1]
                        if 24 <= cw_k <= 120 and 16 <= ch_k <= 80:
                            total_toggle += 1
                            if ch_r[1] >= yt and ch_r[3] <= yb:
                                in_view += 1
                if total_toggle > 0:
                    scrolled_summaries.append(f"SCROLL({sh}px,{in_view}/{total_toggle}toggles)")

    # Unión de rectángulos y franjas vacías (control-rect)
    if leaf_rects:
        u_l = min(x0 for (x0, _, _, _) in leaf_rects)
        u_t = min(y0 for (_, y0, _, _) in leaf_rects)
        u_r = max(x1 for (_, _, x1, _) in leaf_rects)
        u_b = max(y1 for (_, _, _, y1) in leaf_rects)
        uw, uh = u_r - u_l, u_b - u_t
    else:
        uw, uh = 0, 0

    uw_pct = 100.0 * uw / cw if cw > 0 else 0.0
    uh_pct = 100.0 * uh / ch if ch > 0 else 0.0
    u_area_pct = 100.0 * (uw * uh) / (cw * ch) if (cw > 0 and ch > 0) else 0.0

    x_cov = [False] * cw
    y_cov = [False] * ch
    for x0, y0, x1, y1 in leaf_rects:
        for x in range(max(0, x0), min(cw, x1)):
            x_cov[x] = True
        for y in range(max(0, y0), min(ch, y1)):
            y_cov[y] = True

    max_h_gap = longest_false_run(x_cov)
    max_v_gap = longest_false_run(y_cov)
    max_h_gap_pct = 100.0 * max_h_gap / cw if cw > 0 else 0.0
    max_v_gap_pct = 100.0 * max_v_gap / ch if ch > 0 else 0.0

    # Medición PIL en el área de contenido
    wl, wt, _wr, _wb = win_rect
    crop_box = (max(0, cl - wl), max(0, ct - wt), min(img.width, cr - wl), min(img.height, cb - wt))
    crop = img.crop(crop_box)
    pw, ph = crop.size
    px = crop.load()
    non_bg = 0
    col_has_fg = [False] * pw
    row_has_fg = [False] * ph
    # Muestreo con paso 2 para rapidez y determinismo exacto
    step = 2
    sampled = 0
    for y in range(0, ph, step):
        for x in range(0, pw, step):
            sampled += 1
            r0, g0, b0 = px[x, y]
            if abs(r0 - BG_RGB[0]) > BG_TOL or abs(g0 - BG_RGB[1]) > BG_TOL or abs(b0 - BG_RGB[2]) > BG_TOL:
                non_bg += 1
                col_has_fg[x] = True
                if x + 1 < pw:
                    col_has_fg[x + 1] = True
                row_has_fg[y] = True
                if y + 1 < ph:
                    row_has_fg[y + 1] = True

    pil_non_bg_pct = 100.0 * non_bg / sampled if sampled > 0 else 0.0
    pil_h_bg = longest_false_run(col_has_fg)
    pil_v_bg = longest_false_run(row_has_fg)

    extra_lists = "; ".join(list_summaries + scrolled_summaries) if (list_summaries or scrolled_summaries) else "-"
    has_hscroll, has_vscroll = detect_panel_scrollbars(content_hwnd)
    texto_cortado = detect_clipped_static_texts(content_hwnd)
    cumple = (
        uw_pct >= MIN_UNION_W_PCT
        and uh_pct >= MIN_UNION_H_PCT
        and max_h_gap_pct <= MAX_H_GAP_PCT
        and max_v_gap_pct <= MAX_V_GAP_PCT
    )

    return {
        "profile": profile,
        "screen": screen_id,
        "content_w": cw,
        "content_h": ch,
        "union_w": uw,
        "union_h": uh,
        "union_w_pct": uw_pct,
        "union_h_pct": uh_pct,
        "union_area_pct": u_area_pct,
        "max_h_gap": max_h_gap,
        "max_h_gap_pct": max_h_gap_pct,
        "max_v_gap": max_v_gap,
        "max_v_gap_pct": max_v_gap_pct,
        "pil_non_bg_pct": pil_non_bg_pct,
        "pil_h_bg": pil_h_bg,
        "pil_v_bg": pil_v_bg,
        "hscroll": "SI" if has_hscroll else "NO",
        "vscroll": "SI" if has_vscroll else "NO",
        "cumple": "SI" if cumple else "NO",
        "lists": extra_lists,
        "texto_cortado": texto_cortado,
    }


_SEEDED_DATES = {"today": None, "yesterday": None}


def seed_rich_data(db_path):
    """Siembra datos deterministas suficientes para llenar todas las listas y pantallas."""
    today = datetime.date.today().strftime("%Y-%m-%d")
    yesterday = (datetime.date.today() - datetime.timedelta(days=1)).strftime("%Y-%m-%d")
    _SEEDED_DATES["today"] = today
    _SEEDED_DATES["yesterday"] = yesterday
    con = sqlite3.connect(db_path)
    cur = con.cursor()

    owner_row = cur.execute("SELECT id, password_hash FROM users LIMIT 1").fetchone()
    owner_id, owner_hash = owner_row[0], owner_row[1]

    # Usuarios y rol personalizado
    cur.execute(
        """
        INSERT OR IGNORE INTO roles (id, name, description, is_system)
        VALUES ('role-encargado', 'Encargado de Turno', 'Supervisa inventario y cortes', 0);
        """
    )
    cur.execute(
        """
        INSERT OR IGNORE INTO users (id, username, display_name, email, password_hash, role_id, is_active, created_at)
        VALUES
            ('usr-cajero-fs', 'cajero_fs', 'Carlos Cajero Matutino', 'cajero@itch.edu.mx', ?, 'role-cashier', 1, '2026-11-01 08:00:00'),
            ('usr-enc-fs', 'encargado_fs', 'Elena Encargada Barra', 'elena@itch.edu.mx', ?, 'role-encargado', 1, '2026-11-01 08:05:00');
        """,
        (owner_hash, owner_hash),
    )

    # Ingredientes (8)
    ingredients = [
        ("ing-01", "Pan Baguette Artesanal Grande", "COUNT", "pz", 40, 10, 400000000),
        ("ing-02", "Jamón Serrano Seleccionado", "MASS", "mg", 4000000, 500000, 1200000000),
        ("ing-03", "Queso Gouda Madurado", "MASS", "mg", 3000000, 300000, 900000000),
        ("ing-04", "Café Pluma Hidalgo de Grano", "MASS", "mg", 5000000, 500000, 1500000000),
        ("ing-05", "Leche Deslactosada Entera", "VOLUME", "ml", 12000, 2000, 360000000),
        ("ing-06", "Jarabe de Vainilla Francesa", "VOLUME", "ml", 3000, 500, 450000000),
        ("ing-07", "Pechuga de Pollo Asada", "MASS", "mg", 2500000, 400000, 750000000),
        ("ing-08", "Limón Persa Fresco", "MASS", "mg", 1000000, 200000, 50000000),
    ]
    for iid, name, dim, unit, stk, thr, val in ingredients:
        cur.execute(
            """
            INSERT OR IGNORE INTO ingredients
                (id, name, unit_dimension, base_unit, current_stock, low_stock_threshold, stock_value_micro)
            VALUES (?, ?, ?, ?, ?, ?, ?);
            """,
            (iid, name, dim, unit, stk, thr, val),
        )

    # Productos (8: preparados, directos y combos)
    products = [
        ("prod-01", "BAG-01", "750100002001", "Baguette Serrano y Queso Gouda", "Alimentos", 6500, 1, 1, 0),
        ("prod-02", "CAF-01", "750100002002", "Café Americano Pluma 12oz", "Bebidas", 3500, 1, 1, 0),
        ("prod-03", "CAP-01", "750100002003", "Capuchino Vainilla Deslactosado 16oz", "Bebidas", 4800, 1, 1, 0),
        ("prod-04", "TOR-01", "750100002004", "Torta Especial de Pollo Asado", "Alimentos", 5800, 1, 1, 0),
        ("prod-05", "AGU-01", "750100002005", "Agua Embotellada Natural 600ml", "Bebidas", 1800, 0, 1, 0),
        ("prod-06", "GAL-01", "750100002006", "Galleta Artesanal Chispas Chocolate", "Postres", 2500, 0, 1, 0),
        ("prod-07", "CMB-01", "750100002007", "Combo Desayuno Baguette y Café", "Combos", 8900, 0, 1, 1),
        ("prod-08", "CMB-02", "750100002008", "Combo Tarde Capuchino y Galleta", "Combos", 6500, 0, 1, 1),
        # Catálogo realista para llenar una página completa de Catálogo visual (pantalla 18, T19)
        ("prod-09", "BEB-01", "750100002009", "Té Verde Frío 16oz", "Bebidas", 3200, 0, 1, 0),
        ("prod-10", "BEB-02", "750100002010", "Latte Clásico 12oz", "Bebidas", 4200, 0, 1, 0),
        ("prod-11", "BEB-03", "750100002011", "Moka Helado 16oz", "Bebidas", 5200, 0, 1, 0),
        ("prod-12", "BEB-04", "750100002012", "Jugo de Naranja Natural", "Bebidas", 3600, 0, 1, 0),
        ("prod-13", "BEB-05", "750100002013", "Chocolate Caliente 12oz", "Bebidas", 4000, 0, 1, 0),
        ("prod-14", "BEB-06", "750100002014", "Limonada Mineral 16oz", "Bebidas", 2800, 0, 1, 0),
        ("prod-15", "ALI-01", "750100002015", "Sándwich Jamón y Queso", "Alimentos", 4500, 0, 1, 0),
        ("prod-16", "ALI-02", "750100002016", "Chapata de Atún", "Alimentos", 5400, 0, 1, 0),
        ("prod-17", "ALI-03", "750100002017", "Ensalada César Pollo", "Alimentos", 6200, 0, 1, 0),
        ("prod-18", "ALI-04", "750100002018", "Molletes con Pico de Gallo", "Alimentos", 4800, 0, 1, 0),
        ("prod-19", "ALI-05", "750100002019", "Croissant Jamón y Queso", "Alimentos", 4600, 0, 1, 0),
        ("prod-20", "POS-01", "750100002020", "Brownie de Nuez", "Postres", 3000, 0, 1, 0),
        ("prod-21", "POS-02", "750100002021", "Panqué de Limón", "Postres", 2800, 0, 1, 0),
        ("prod-22", "POS-03", "750100002022", "Pay de Queso Zarzamora", "Postres", 4200, 0, 1, 0),
        ("prod-23", "POS-04", "750100002023", "Muffin de Arándano", "Postres", 2900, 0, 1, 0),
        ("prod-24", "POS-05", "750100002024", "Dona Glaseada Clásica", "Postres", 2200, 0, 1, 0),
    ]
    for pid, sku, bc, name, cat, price, prep, act, combo in products:
        cur.execute(
            """
            INSERT OR IGNORE INTO products
                (id, sku, barcode, name, category, price_cents, is_prepared, is_active, is_combo, created_at)
            VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, '2026-11-01 08:00:00');
            """,
            (pid, sku, bc, name, cat, price, prep, act, combo),
        )

    # Recetas
    cur.execute(
        """
        INSERT OR IGNORE INTO recipes (id, product_id, version, created_at)
        VALUES
            ('rec-01', 'prod-01', 1, '2026-11-01 08:00:00'),
            ('rec-02', 'prod-02', 1, '2026-11-01 08:00:00'),
            ('rec-03', 'prod-03', 1, '2026-11-01 08:00:00'),
            ('rec-04', 'prod-04', 1, '2026-11-01 08:00:00');
        """
    )
    cur.execute(
        """
        INSERT OR IGNORE INTO recipe_items (id, recipe_id, ingredient_id, quantity_base_units)
        VALUES
            ('ri-01', 'rec-01', 'ing-01', 1),
            ('ri-02', 'rec-01', 'ing-02', 60000),
            ('ri-03', 'rec-01', 'ing-03', 40000),
            ('ri-04', 'rec-02', 'ing-04', 18000),
            ('ri-05', 'rec-03', 'ing-04', 18000),
            ('ri-06', 'rec-03', 'ing-05', 250),
            ('ri-07', 'rec-03', 'ing-06', 30),
            ('ri-08', 'rec-04', 'ing-01', 1),
            ('ri-09', 'rec-04', 'ing-07', 80000);
        """
    )

    # Combos
    cur.execute(
        """
        INSERT OR IGNORE INTO combo_items (combo_product_id, component_product_id, quantity)
        VALUES
            ('prod-07', 'prod-01', 1),
            ('prod-07', 'prod-02', 1),
            ('prod-08', 'prod-03', 1),
            ('prod-08', 'prod-06', 1);
        """
    )

    # Promociones (4)
    cur.execute(
        """
        INSERT OR IGNORE INTO promotions
            (id, name, kind, percent_bp, fixed_off_cents, buy_qty, pay_qty, scope_kind, priority, is_active, created_at, updated_at)
        VALUES
            ('promo-01', '15% en Bebidas Calientes', 'PERCENT', 1500, 0, 0, 0, 'CATEGORY', 10, 1, '2026-11-01 08:00:00', '2026-11-01 08:00:00'),
            ('promo-02', '2x1 en Galletas Artesanales', 'NXM', 0, 0, 2, 1, 'PRODUCT', 20, 1, '2026-11-01 08:00:00', '2026-11-01 08:00:00'),
            ('promo-03', '$10 menos en Baguette Serrano', 'FIXED', 0, 1000, 0, 0, 'PRODUCT', 15, 1, '2026-11-01 08:00:00', '2026-11-01 08:00:00'),
            ('promo-04', '10% en Alimentos de Barra', 'PERCENT', 1000, 0, 0, 0, 'CATEGORY', 5, 0, '2026-11-01 08:00:00', '2026-11-01 08:00:00');
        """
    )
    cur.execute(
        """
        INSERT OR IGNORE INTO promotion_targets (promotion_id, product_id, category)
        VALUES
            ('promo-01', NULL, 'Bebidas'),
            ('promo-02', 'prod-06', NULL),
            ('promo-03', 'prod-01', NULL),
            ('promo-04', NULL, 'Alimentos');
        """
    )

    # Caja y turnos: 3 cerrados ayer (uno cuadrado, uno con diferencia y motivo largo, uno con sobrante) + 1 abierto hoy
    reg_row = cur.execute("SELECT id FROM cash_registers LIMIT 1").fetchone()
    reg_id = reg_row[0] if reg_row else "reg-main"
    long_diff_reason = (
        "Faltante detectado al arqueo vespertino por entrega de cambio incorrecto en hora pico "
        "y pago en efectivo de garrafones de agua sin comprobante impreso del proveedor"
    )
    cur.execute(
        """
        INSERT OR IGNORE INTO shifts
            (id, register_id, cashier_user_id, opened_at, closed_at, initial_cash_cents, final_cash_cents, is_open,
             closed_by_user_id, closeout_saved, snap_sales_count, snap_gross_cents, snap_discount_cents,
             snap_cash_sales_cents, snap_card_sales_cents, snap_transfer_sales_cents,
             snap_inflow_cents, snap_outflow_cents, expected_cash_cents, difference_cents, difference_reason)
        VALUES
            ('shift-closed-01', ?, ?, ?, ?, 50000, 78000, 0,
             ?, 1, 3, 24000, 1000,
             23000, 0, 0,
             10000, 5000, 78000, 0, ''),
            ('shift-closed-02', ?, ?, ?, ?, 40000, 82500, 0,
             ?, 1, 8, 65000, 2500,
             55000, 7500, 0,
             5000, 5000, 95000, -12500, ?),
            ('shift-closed-03', ?, ?, ?, ?, 30000, 68500, 0,
             ?, 1, 5, 42000, 0,
             35000, 7000, 0,
             0, 0, 65000, 3500, 'Sobrante por monedas sueltas acumuladas en caja'),
            ('shift-open-01', ?, ?, ?, NULL, 50000, NULL, 1,
             NULL, 0, 0, 0, 0,
             0, 0, 0,
             0, 0, NULL, NULL, '');
        """,
        (
            reg_id, owner_id, f"{yesterday} 07:00:00", f"{yesterday} 12:00:00", owner_id,
            reg_id, owner_id, f"{yesterday} 16:00:00", f"{yesterday} 21:00:00", owner_id, long_diff_reason,
            reg_id, owner_id, f"{yesterday} 12:05:00", f"{yesterday} 15:55:00", owner_id,
            reg_id, owner_id, f"{today} 08:00:00",
        ),
    )

    # Movimientos de caja en turnos cerrados (incluyendo el más reciente con diferencia) y turno abierto
    cur.execute(
        """
        INSERT OR IGNORE INTO cash_movements (id, shift_id, movement_type, amount_cents, description, created_at)
        VALUES
            ('cm-01', 'shift-closed-01', 'INFLOW', 10000, 'Fondo adicional cambio billetes', ?),
            ('cm-02', 'shift-closed-01', 'OUTFLOW', 5000, 'Compra de hielo y servilletas', ?),
            ('cm-06', 'shift-closed-02', 'INFLOW', 5000, 'Refuerzo de cambio vespertino', ?),
            ('cm-07', 'shift-closed-02', 'OUTFLOW', 5000, 'Pago de garrafones de agua purificada', ?),
            ('cm-03', 'shift-open-01', 'INFLOW', 15000, 'Cambio matutino monedas', ?),
            ('cm-04', 'shift-open-01', 'OUTFLOW', 4000, 'Compra de insumos urgentes', ?),
            ('cm-05', 'shift-open-01', 'SALE', 10000, 'Venta V-C1-00001', ?);
        """,
        (
            f"{yesterday} 09:00:00", f"{yesterday} 11:00:00",
            f"{yesterday} 17:30:00", f"{yesterday} 19:15:00",
            f"{today} 08:30:00", f"{today} 09:15:00", f"{today} 09:30:00",
        ),
    )

    # Ventas hoy para Reportes
    cur.execute(
        """
        INSERT OR IGNORE INTO sales
            (id, folio, shift_id, user_id, discount_cents, total_cents, created_at, idempotency_key, cashier_name)
        VALUES
            ('sale-01', 'V-C1-00001', 'shift-open-01', ?, 0, 10000, ?, 'idem-fs-01', 'Administrador General'),
            ('sale-02', 'V-C1-00002', 'shift-open-01', ?, 0, 9600, ?, 'idem-fs-02', 'Administrador General');
        """,
        (owner_id, f"{today} 09:30:00", owner_id, f"{today} 10:15:00"),
    )
    cur.execute(
        """
        INSERT OR IGNORE INTO sale_items (id, sale_id, product_id, product_name, quantity, unit_price_cents, subtotal_cents, discount_cents)
        VALUES
            ('si-01', 'sale-01', 'prod-01', 'Baguette Serrano y Queso Gouda', 1, 6500, 6500, 0),
            ('si-02', 'sale-01', 'prod-02', 'Café Americano Pluma 12oz', 1, 3500, 3500, 0),
            ('si-03', 'sale-02', 'prod-03', 'Capuchino Vainilla Deslactosado 16oz', 2, 4800, 9600, 0);
        """
    )
    cur.execute(
        """
        INSERT OR IGNORE INTO payment_records (id, sale_id, payment_method, amount_cents, cash_received_cents, change_cents, created_at)
        VALUES
            ('pay-01', 'sale-01', 'EFECTIVO', 10000, 10000, 0, ?),
            ('pay-02', 'sale-02', 'TARJETA', 9600, 0, 0, ?);
        """,
        (f"{today} 09:30:00", f"{today} 10:15:00"),
    )

    # B21: una venta con descuento autorizado, para medir Reportes con la columna «Autorizado» visible
    cur.execute(
        """
        INSERT OR IGNORE INTO sales
            (id, folio, shift_id, user_id, discount_cents, total_cents, created_at, idempotency_key, cashier_name,
             manual_discount_cents, manual_discount_kind, manual_discount_value, manual_discount_reason,
             manual_discount_applied_by, manual_discount_authorized_by, manual_discount_authorized_name)
        VALUES
            ('sale-03', 'V-C1-00003', 'shift-open-01', ?, 500, 3000, ?, 'idem-fs-03', 'Administrador General',
             500, 'AMOUNT', 500, 'Cliente frecuente', ?, ?, 'Administrador General');
        """,
        (owner_id, f"{today} 10:30:00", owner_id, owner_id),
    )
    cur.execute(
        """
        INSERT OR IGNORE INTO sale_items (id, sale_id, product_id, product_name, quantity, unit_price_cents, subtotal_cents,
                                          discount_cents, manual_discount_cents)
        VALUES ('si-04', 'sale-03', 'prod-02', 'Café Americano Pluma 12oz', 1, 3500, 3500, 500, 500);
        """
    )
    cur.execute(
        """
        INSERT OR IGNORE INTO payment_records (id, sale_id, payment_method, amount_cents, cash_received_cents, change_cents, created_at)
        VALUES ('pay-03', 'sale-03', 'EFECTIVO', 3000, 3000, 0, ?);
        """,
        (f"{today} 10:30:00",),
    )
    cur.execute(
        """
        INSERT OR IGNORE INTO cash_movements (id, shift_id, movement_type, amount_cents, description, created_at)
        VALUES ('cm-06', 'shift-open-01', 'SALE', 3000, 'Venta V-C1-00003', ?);
        """,
        (f"{today} 10:30:00",),
    )

    # B22: datos fiscales e impuestos, con desglose en las ventas, para medir Reportes con «Base» e «Impuesto», el corte
    # con sus impuestos y los datos del negocio. El capuchino queda sin desglose.
    cur.execute(
        """
        UPDATE business_fiscal SET tax_id_label = 'RFC', tax_id = 'ÑAÑ&010101AB1', legal_name = 'Cafetería Tecnológica, S.A.',
            tax_regime = '601 General', address = 'Av. Tecnológico 1', postal_code = '96536' WHERE id = 1;
        """
    )
    cur.execute(
        """
        INSERT OR IGNORE INTO taxes (id, name, rate_bp, is_active, created_at, updated_at)
        VALUES ('tax-fs-16', 'IVA', 1600, 1, ?, ?), ('tax-fs-825', 'Impuesto turístico', 825, 1, ?, ?);
        """,
        (f"{today} 07:00:00",) * 4,
    )
    cur.execute("INSERT OR IGNORE INTO category_tax_defaults (category, tax_id) SELECT category, 'tax-fs-16' FROM products WHERE id = 'prod-01'")
    for item_id, name, rate, base, tax in (("si-01", "IVA", 1600, 5603, 897), ("si-02", "Impuesto turístico", 825, 3233, 267),
                                           ("si-04", "IVA", 1600, 2586, 414)):
        cur.execute("UPDATE sale_items SET tax_name = ?, tax_rate_bp = ?, tax_base_cents = ?, tax_cents = ? WHERE id = ?",
                    (name, rate, base, tax, item_id))

    # Stock movements y compras para Existencias / Barra / Reabastecimiento
    cur.execute(
        """
        INSERT OR IGNORE INTO stock_movements (id, ingredient_id, movement_type, quantity_base_units, reason, created_at, actor_user_id)
        VALUES
            ('sm-01', 'ing-01', 'PURCHASE', 20, 'Compra panadería', ?, ?),
            ('sm-02', 'ing-04', 'PURCHASE', 1000000, 'Compra café grano', ?, ?);
        """,
        (f"{today} 08:10:00", owner_id, f"{today} 08:15:00", owner_id),
    )
    cur.execute(
        """
        INSERT OR IGNORE INTO purchase_entries
            (id, ingredient_id, quantity_purchased, purchase_unit, total_cost_cents, base_units_purchased, created_at, actor_user_id)
        VALUES
            ('pe-01', 'ing-01', 20, 'pz', 18000, 20, ?, ?),
            ('pe-02', 'ing-04', 1, 'kg', 32000, 1000000, ?, ?),
            ('pe-03', 'ing-05', 6, 'l', 18000, 6000, ?, ?);
        """,
        (f"{today} 08:10:00", owner_id, f"{today} 08:15:00", owner_id, f"{today} 08:20:00", owner_id),
    )

    con.commit()
    con.close()


def click_button_text(hwnd_main, text_match, exact=False, timeout=5.0):
    norm_match = " ".join(text_match.split())
    deadline = time.time() + timeout
    while time.time() < deadline:
        for h, cls, txt in enum_children(hwnd_main):
            if cls.lower() == "button" and user32.IsWindowVisible(h):
                norm_txt = " ".join(txt.split())
                if (norm_txt == norm_match) if exact else (norm_match in norm_txt):
                    send_click(h)
                    time.sleep(0.35)
                    return h
        time.sleep(0.1)
    raise RuntimeError(f"Botón '{text_match}' no encontrado en {timeout}s")


def select_report_kind(hwnd_main, index, count):
    """Elige el tipo de reporte `index` de `count`: la lista nativa (Estándar) con mensajes de Windows; la de Táctil
    abriéndola con un clic y tocando el renglón (todos visibles)."""
    content, _ = find_content_container(hwnd_main)
    combos = [h for (h, c, t) in enum_children(content) if user32.IsWindowVisible(h) and ("combobox" in c.lower() or t == "comboBox")]
    assert combos, "reportes: no hay lista de tipos de reporte"
    combo = combos[0]
    if get_class(combo).lower() == "combobox":
        assert user32.SendMessageW(combo, 0x0146, 0, 0) == count, "reportes: la lista no tiene los tipos esperados"
        user32.SendMessageW(combo, 0x014E, index, 0)   # CB_SETCURSEL
        assert user32.SendMessageW(combo, 0x0147, 0, 0) == index
        time.sleep(0.3)
        return
    pid = get_window_pid(hwnd_main)
    known = {w for (w, _t) in find_windows_by_pid(pid, "")}
    rc = get_rect(combo)
    point = (((rc[3] - rc[1]) // 2) << 16) | (max(4, (rc[2] - rc[0]) - 12) & 0xFFFF)
    user32.PostMessageW(combo, 0x0201, 1, point)
    time.sleep(0.05)
    user32.PostMessageW(combo, 0x0202, 0, point)
    popup = None
    for _ in range(40):
        popup = next((w for (w, _t) in find_windows_by_pid(pid, "") if w not in known), None)
        if popup is not None:
            break
        time.sleep(0.05)
    assert popup is not None, "reportes: la lista de tipos no abrió"
    time.sleep(0.2)
    target = next((h for (h, _c, _t) in enum_children(popup) if user32.IsWindowVisible(h)), popup)
    client = wintypes.RECT()
    user32.GetClientRect(target, ctypes.byref(client))
    width, height = max(10, client.right - client.left), max(30, client.bottom - client.top)
    point = (int((index + 0.5) * height / count) << 16) | ((width // 2) & 0xFFFF)
    for message, wparam in ((0x0200, 0), (0x0201, 1), (0x0202, 0)):
        user32.PostMessageW(target, message, wparam, point)
        time.sleep(0.05)
    for _ in range(30):
        if not user32.IsWindowVisible(popup):
            break
        time.sleep(0.05)
    time.sleep(0.4)


def wait_content_list(hwnd_main, timeout=4.0):
    c_hwnd, _ = find_content_container(hwnd_main)
    deadline = time.time() + timeout
    while time.time() < deadline:
        lists = [h for (h, cls, _t) in enum_children(c_hwnd) if cls.lower() == "syslistview32" and user32.IsWindowVisible(h)]
        if lists:
            return lists
        time.sleep(0.1)
    return []


def iterate_all_17_screens(hwnd_main, on_screen, add_cart_item=True):
    """Recorre las 19 subsecciones reales (incluye Catálogo visual desde T19 e Importar datos desde B20) en orden
    determinista e invoca on_screen(slug)."""
    # 1. Punto de Venta -> Venta
    click_button_text(hwnd_main, "Punto de Venta")
    click_button_text(hwnd_main, "Venta", exact=True)
    if add_cart_item:
        try:
            click_button_text(hwnd_main, "Agregar al Carrito", timeout=3.0)
        except Exception:
            pass
    on_screen("venta")

    # 1b (pantalla 18, T19). Punto de Venta -> Catálogo visual con 3 líneas en el carrito
    click_button_text(hwnd_main, "Catálogo visual", exact=True)
    time.sleep(0.45)
    c_hwnd, _ = find_content_container(hwnd_main)
    add_btns = [
        h for (h, cls, txt) in enum_children(c_hwnd)
        if cls.lower() == "button" and user32.IsWindowVisible(h) and user32.IsWindowEnabled(h)
        and " ".join(txt.split()) == "Agregar"
    ]
    # Agregar 3 productos distintos (o hasta 3 tarjetas visibles) para tener 3 líneas en el carrito
    for h_add in add_btns[:3]:
        send_click(h_add)
        time.sleep(0.2)
    time.sleep(0.3)
    on_screen("catalogo_visual")

    # 2-8. Inventario
    click_button_text(hwnd_main, "Inventario")
    click_button_text(hwnd_main, "Existencias", exact=True)
    on_screen("existencias")

    click_button_text(hwnd_main, "Reabastecimiento", exact=True)
    on_screen("reabastecimiento")

    click_button_text(hwnd_main, "Productos y recetas", exact=True)
    lvs = wait_content_list(hwnd_main)
    if lvs:
        select_list_row(lvs[0], 1, settle=0.25)
    on_screen("productos_y_recetas")

    click_button_text(hwnd_main, "Ingredientes", exact=True)
    lvs = wait_content_list(hwnd_main)
    if lvs:
        select_list_row(lvs[0], 0, settle=0.25)
    on_screen("ingredientes")

    click_button_text(hwnd_main, "Promociones y combos", exact=True)
    click_button_text(hwnd_main, "Promociones", exact=True)
    lvs = wait_content_list(hwnd_main)
    if lvs:
        select_list_row(lvs[0], 0, settle=0.25)
    on_screen("promociones")

    click_button_text(hwnd_main, "Combos", exact=True)
    lvs = wait_content_list(hwnd_main)
    if lvs:
        select_list_row(lvs[0], 0, settle=0.25)
    on_screen("combos")

    click_button_text(hwnd_main, "Barra", exact=True)
    on_screen("barra")

    # 9-12. Caja y Reportes
    click_button_text(hwnd_main, "Caja y Reportes")
    click_button_text(hwnd_main, "Caja y turnos", exact=True)
    on_screen("caja_corte")

    click_button_text(hwnd_main, "Cortes anteriores", exact=True)
    hist_from = _SEEDED_DATES["yesterday"]
    hist_to = _SEEDED_DATES["today"]
    assert hist_from and hist_to, (
        "caja_historial: no hay fechas sembradas en _SEEDED_DATES; ejecuta seed_rich_data antes de recorrer pantallas."
    )
    c_hist, _ = find_content_container(hwnd_main)
    hist_edits = sorted(
        [
            (h, get_rect(h))
            for (h, cls, _t) in enum_children(c_hist)
            if cls.lower() == "edit" and user32.IsWindowVisible(h)
        ],
        key=lambda x: (x[1][1], x[1][0]),
    )
    assert len(hist_edits) >= 2, (
        f"caja_historial: se esperaban campos Desde/Hasta visibles y solo se encontraron {len(hist_edits)}."
    )
    set_text(hist_edits[0][0], hist_from)
    set_text(hist_edits[1][0], hist_to)
    time.sleep(0.15)
    click_button_text(hwnd_main, "Buscar", exact=True)
    lvs = sorted(wait_content_list(hwnd_main), key=lambda h: get_rect(h)[1])
    assert lvs, (
        f"caja_historial: la lista de cortes no apareció tras buscar el rango {hist_from}..{hist_to}."
    )
    hist_cnt = user32.SendMessageW(lvs[0], LVM_GETITEMCOUNT, 0, 0)
    assert hist_cnt >= 3, (
        f"caja_historial: se esperaban >= 3 cortes sembrados para el rango {hist_from}..{hist_to}, obtenidos {hist_cnt}."
    )
    # Fila 0 es shift-closed-02 (cierre más reciente: 21:00, con diferencia -$125.00 y motivo largo)
    select_list_row(lvs[0], 0, settle=0.35)
    on_screen("caja_historial")

    click_button_text(hwnd_main, "Bitácora", exact=True)
    lvs = wait_content_list(hwnd_main)
    if lvs:
        select_list_row(lvs[0], 0, settle=0.25)
    on_screen("bitacora")

    click_button_text(hwnd_main, "Reportes", exact=True)
    click_button_text(hwnd_main, "Hoy", exact=True)
    click_button_text(hwnd_main, "Consultar", exact=True)
    on_screen("reportes")

    # B22b: el reporte «Impuestos» (octavo tipo), con los impuestos sembrados
    select_report_kind(hwnd_main, 7, 8)
    click_button_text(hwnd_main, "Consultar", exact=True)
    lvs = wait_content_list(hwnd_main)
    assert lvs and user32.SendMessageW(lvs[0], LVM_GETITEMCOUNT, 0, 0) >= 3, "reportes_impuestos: el reporte quedó vacío"
    on_screen("reportes_impuestos")

    # 13-17. BackOffice
    click_button_text(hwnd_main, "BackOffice")
    click_button_text(hwnd_main, "Usuarios y cuentas", exact=True)
    on_screen("usuarios")

    click_button_text(hwnd_main, "Roles y permisos", exact=True)
    lvs = wait_content_list(hwnd_main)
    if lvs:
        select_list_row(lvs[0], 0, settle=0.25)
    on_screen("roles")

    click_button_text(hwnd_main, "Configuración", exact=True)
    on_screen("configuracion")

    click_button_text(hwnd_main, "Respaldos", exact=True)
    on_screen("respaldos")

    click_button_text(hwnd_main, "Actualizaciones", exact=True)
    on_screen("actualizaciones")

    # 19 (B20). BackOffice -> Importar datos con una vista previa cargada (12 filas con error), no vacía
    click_button_text(hwnd_main, "Importar datos", exact=True)
    time.sleep(0.45)
    csv_path = os.path.join(tempfile.mkdtemp(prefix="cafeteria_t16_csv_"), "productos_t16.csv")
    with open(csv_path, "w", encoding="utf-8", newline="") as f:
        f.write("sku,nombre,categoria,precio,tipo,controla_existencia\r\n")
        for i in range(1, 13):
            f.write(f"T16-{i:02d},Producto de prueba {i:02d},Pruebas,,directo,no\r\n")
    c_hwnd, _ = find_content_container(hwnd_main)
    path_edits = sorted(
        [(h, get_rect(h)) for (h, cls, _t) in enum_children(c_hwnd) if cls.lower() == "edit" and user32.IsWindowVisible(h)],
        key=lambda x: (x[1][1], x[1][0]),
    )
    assert len(path_edits) >= 3, f"importar_datos: se esperaban tres campos de ruta y hay {len(path_edits)}"
    set_text(path_edits[0][0], csv_path)
    time.sleep(0.2)
    click_button_text(hwnd_main, "Validar", exact=True)
    lvs = wait_content_list(hwnd_main)
    assert lvs and user32.SendMessageW(lvs[0], LVM_GETITEMCOUNT, 0, 0) >= 10, "importar_datos: la vista previa quedó vacía"
    time.sleep(0.4)
    on_screen("importar_datos")


def bootstrap_isolated_db(exe_path, work_dir, data_dir, username, password):
    """Crea la cuenta Dueño en el SQLite aislado y siembra los datos deterministas."""
    db_path = os.path.join(data_dir, "cafeteria.db")
    env = os.environ.copy()
    env["PATH"] = work_dir + ";" + env.get("PATH", "")
    env["CAFETERIA_DATA_DIR"] = data_dir
    env["CAFETERIA_UPDATE_CHECK"] = "0"

    p1 = subprocess.Popen([exe_path], cwd=work_dir, env=env)
    try:
        hwnd_init, _ = wait_window(p1.pid, "Primer Inicio", timeout=12.0)
        ctrls = enum_children(hwnd_init)
        edits = [h for (h, cls, _t) in ctrls if cls.lower() == "edit"]
        btns = [h for (h, cls, _t) in ctrls if cls.lower() == "button"]
        set_text(edits[0], "Administrador General")
        set_text(edits[1], username)
        set_text(edits[2], "admin@itch.edu.mx")
        set_text(edits[3], password)
        set_text(edits[4], password)
        time.sleep(0.2)
        post_click(btns[0])
        hwnd_m1, _ = wait_window(p1.pid, "Cafetería ITCH II", exclude=["Primer Inicio", "Iniciar Sesión"], timeout=12.0)
        user32.PostMessageW(hwnd_m1, WM_CLOSE, 0, 0)
        p1.wait(timeout=6.0)
    finally:
        if p1.poll() is None:
            p1.kill()
            p1.wait(timeout=3.0)

    seed_rich_data(db_path)
    return db_path


def run_profile_pass(exe_path, work_dir, data_dir, out_dir, profile_cfg, profile_label, username, password, verbose=True):
    with open(os.path.join(data_dir, "station_fullscreen.cfg"), "w", encoding="utf-8") as f:
        f.write("fullscreen\n")
    with open(os.path.join(data_dir, "station_profile.cfg"), "w", encoding="utf-8") as f:
        f.write(f"{profile_cfg}\n")

    env = os.environ.copy()
    env["PATH"] = work_dir + ";" + env.get("PATH", "")
    env["CAFETERIA_DATA_DIR"] = data_dir
    env["CAFETERIA_UPDATE_CHECK"] = "0"

    proc = subprocess.Popen([exe_path], cwd=work_dir, env=env)
    rows = []
    mon_info = None
    try:
        hwnd_login, _ = wait_window(proc.pid, "Iniciar Sesión", timeout=12.0)
        l_ctrls = enum_children(hwnd_login)
        l_edits = [h for (h, cls, _t) in l_ctrls if cls.lower() == "edit"]
        l_btns = [h for (h, cls, _t) in l_ctrls if cls.lower() == "button"]
        set_text(l_edits[0], username)
        set_text(l_edits[1], password)
        time.sleep(0.2)
        post_click(l_btns[0])

        hwnd_main, _ = wait_window(proc.pid, "Cafetería ITCH II", exclude=["Primer Inicio", "Iniciar Sesión"], timeout=12.0)
        time.sleep(0.6)

        style = user32.GetWindowLongW(hwnd_main, GWL_STYLE)
        assert (style & WS_CAPTION) == 0, f"[{profile_label}] La ventana no arrancó en pantalla completa (WS_CAPTION activo)"
        mon_w, mon_h, mon_rc = get_monitor_size(hwnd_main)
        scale = get_window_scale(hwnd_main)
        dpi = get_window_dpi(hwnd_main)
        mon_info = (mon_w, mon_h, dpi, scale)

        idx = 0

        def snap(slug):
            nonlocal idx
            idx += 1
            time.sleep(0.25)
            png_path = os.path.join(out_dir, f"{profile_cfg}_{idx:02d}_{slug}.png") if out_dir else None
            img, w_rc = capture_window_img(hwnd_main, png_path)
            m = measure_view(hwnd_main, img, w_rc, profile_label, slug, scale)
            rows.append(m)
            if verbose:
                print(
                    f"  [{profile_label:8s}] {slug:20s} cumple={m['cumple']:2s} vscroll={m['vscroll']:2s} content={m['content_w']}x{m['content_h']} "
                    f"union={m['union_w_pct']:5.1f}%x{m['union_h_pct']:5.1f}%({m['union_area_pct']:5.1f}%) "
                    f"gapH={m['max_h_gap']:4d}px({m['max_h_gap_pct']:4.1f}%) gapV={m['max_v_gap']:4d}px({m['max_v_gap_pct']:4.1f}%) "
                    f"PIL_fg={m['pil_non_bg_pct']:5.1f}% | {m['lists']} | txt={m['texto_cortado']}",
                    flush=True,
                )

        iterate_all_17_screens(hwnd_main, snap, add_cart_item=True)

        user32.PostMessageW(hwnd_main, WM_CLOSE, 0, 0)
        proc.wait(timeout=6.0)
        return rows, mon_info
    finally:
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=3.0)
            except Exception:
                proc.kill()
                proc.wait(timeout=2.0)


def run_windowed_scroll_pass(
    exe_path,
    work_dir,
    data_dir,
    profile_cfg,
    profile_label,
    username,
    password,
    verbose=True,
    check_dynamic_fullscreen_toggle=False,
):
    """Pasada en ventana normal (1200x720 y 960x600) recorriendo las 17 subsecciones."""
    with open(os.path.join(data_dir, "station_fullscreen.cfg"), "w", encoding="utf-8") as f:
        f.write("windowed\n")
    with open(os.path.join(data_dir, "station_profile.cfg"), "w", encoding="utf-8") as f:
        f.write(f"{profile_cfg}\n")

    env = os.environ.copy()
    env["PATH"] = work_dir + ";" + env.get("PATH", "")
    env["CAFETERIA_DATA_DIR"] = data_dir
    env["CAFETERIA_UPDATE_CHECK"] = "0"

    proc = subprocess.Popen([exe_path], cwd=work_dir, env=env)
    rows = []
    try:
        hwnd_login, _ = wait_window(proc.pid, "Iniciar Sesión", timeout=12.0)
        l_ctrls = enum_children(hwnd_login)
        l_edits = [h for (h, cls, _t) in l_ctrls if cls.lower() == "edit"]
        l_btns = [h for (h, cls, _t) in l_ctrls if cls.lower() == "button"]
        set_text(l_edits[0], username)
        set_text(l_edits[1], password)
        time.sleep(0.2)
        post_click(l_btns[0])

        hwnd_main, _ = wait_window(proc.pid, "Cafetería ITCH II", exclude=["Primer Inicio", "Iniciar Sesión"], timeout=12.0)
        time.sleep(0.5)

        first_size = True
        for w_log, h_log in [(1200, 720), (960, 600)]:
            set_window_logical_size(hwnd_main, w_log, h_log)
            time.sleep(0.35)

            def measure_win(slug):
                time.sleep(0.25)
                c_hwnd, _ = find_content_container(hwnd_main)
                has_h, has_v = detect_panel_scrollbars(c_hwnd)
                txt_clip = detect_clipped_static_texts(c_hwnd)
                row = {
                    "profile": profile_label,
                    "size": f"{w_log}x{h_log}",
                    "screen": slug,
                    "hscroll": "SI" if has_h else "NO",
                    "vscroll": "SI" if has_v else "NO",
                    "texto_cortado": txt_clip,
                }
                rows.append(row)
                if verbose:
                    print(
                        f"  [VENTANA {w_log}x{h_log}][{profile_label:8s}] {slug:20s} hscroll={row['hscroll']:2s} vscroll={row['vscroll']:2s} texto_cortado={row['texto_cortado']}",
                        flush=True,
                    )
                if check_dynamic_fullscreen_toggle and w_log == 1200 and slug == "configuracion":
                    click_button_text(hwnd_main, "Usar pantalla completa", exact=True)
                    time.sleep(0.45)
                    c_fs, _ = find_content_container(hwnd_main)
                    fs_h, fs_v = detect_panel_scrollbars(c_fs)
                    fs_txt = detect_clipped_static_texts(c_fs)
                    rows.append({
                        "profile": profile_label,
                        "size": "toggle_fullscreen",
                        "screen": "configuracion",
                        "hscroll": "SI" if fs_h else "NO",
                        "vscroll": "SI" if fs_v else "NO",
                        "texto_cortado": fs_txt,
                    })
                    click_button_text(hwnd_main, "Salir de pantalla completa", exact=True)
                    time.sleep(0.4)

            iterate_all_17_screens(hwnd_main, measure_win, add_cart_item=first_size)
            first_size = False

        user32.PostMessageW(hwnd_main, WM_CLOSE, 0, 0)
        proc.wait(timeout=6.0)
        return rows
    finally:
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=3.0)
            except Exception:
                proc.kill()
                proc.wait(timeout=2.0)
