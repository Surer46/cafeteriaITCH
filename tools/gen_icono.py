#!/usr/bin/env python3
"""Generador determinista de 3 propuestas originales de icono para Cafeteria ITCH.

Usa unicamente la biblioteca estandar de Python y Pillow.
Cada tamano (16, 20, 24, 32, 40, 48, 64, 128, 256 px) se dibuja por separado:
- De 16 a 32 px: coordenadas enteras 1:1 en cuadricula de pixeles, formas simplificadas.
- De 40 a 256 px: geometria propia para cada tamano con detalle progresivo y bordes suaves.

Salidas en assets/icono/propuestas/:
- propuesta-{A,B,C}-{tamano}.png
- hoja-propuestas.png
"""

from __future__ import annotations

import math
from pathlib import Path
from typing import Callable

from PIL import Image, ImageChops, ImageDraw, ImageFont

# Paleta oficial tomada de src/frontend/theme.cpp
COLOR_BRAND = (0xB9, 0x1C, 0x1C, 255)          # #B91C1C Red 700
COLOR_BRAND_DEEP = (0x99, 0x1B, 0x1B, 255)     # #991B1B Red 800
COLOR_BRAND_DARK = (0x7F, 0x1D, 0x1D, 255)     # #7F1D1D Red 900 (borde sutil)
COLOR_BRAND_SOFT = (0xFE, 0xF2, 0xF2, 255)     # #FEF2F2 Red 50
COLOR_ACCENT = (0xFA, 0xCC, 0x15, 255)         # #FACC15 Yellow 400
COLOR_ACCENT_DEEP = (0xCA, 0x8A, 0x04, 255)    # #CA8A04 Yellow 600 (sombra calida)
COLOR_WHITE = (0xFF, 0xFF, 0xFF, 255)          # #FFFFFF
COLOR_SLATE_100 = (0xF1, 0xF5, 0xF9, 255)      # #F1F5F9
COLOR_SLATE_200 = (0xE2, 0xE8, 0xF0, 255)      # #E2E8F0
COLOR_SLATE_300 = (0xCB, 0xD5, 0xE1, 255)      # #CBD5E1
COLOR_SLATE_400 = (0x94, 0xA3, 0xB8, 255)      # #94A3B8
COLOR_SLATE_600 = (0x47, 0x55, 0x69, 255)      # #475569
COLOR_SLATE_800 = (0x1F, 0x29, 0x37, 255)      # #1F2937
COLOR_TRANSPARENT = (0, 0, 0, 0)

SIZES = [16, 20, 24, 32, 40, 48, 64, 128, 256]
SHEET_SIZES = [16, 32, 48, 256]


def _r(value: float) -> int:
    """Redondeo determinista (round-half-up) a entero."""
    return int(math.floor(value + 0.5))


def _save_png(img: Image.Image, path: Path) -> None:
    """Guarda PNG RGBA de forma determinista (sin metadatos variables)."""
    path.parent.mkdir(parents=True, exist_ok=True)
    img.save(path, format="PNG", compress_level=9)


def _paste_clipped(canvas: Image.Image, overlay: Image.Image, clip_mask: Image.Image) -> None:
    """Compone overlay sobre canvas respetando clip_mask sin borrar pixeles transparentes."""
    alpha = ImageChops.darker(overlay.getchannel("A"), clip_mask)
    clipped = overlay.copy()
    clipped.putalpha(alpha)
    canvas.alpha_composite(clipped)


def _render_with_aa(size: int, aa: int, draw_fn: Callable[[Image.Image, ImageDraw.ImageDraw, int], None]) -> Image.Image:
    """Dibuja sobre un lienzo local aa*size y reescala solo para suavizar bordes de ese tamano."""
    if aa <= 1:
        img = Image.new("RGBA", (size, size), COLOR_TRANSPARENT)
        draw = ImageDraw.Draw(img)
        draw_fn(img, draw, size)
        return img
    big = size * aa
    canvas = Image.new("RGBA", (big, big), COLOR_TRANSPARENT)
    draw = ImageDraw.Draw(canvas)
    draw_fn(canvas, draw, big)
    return canvas.resize((size, size), Image.Resampling.LANCZOS)


def _draw_wave_polyline(
    draw: ImageDraw.ImageDraw,
    x_center: float,
    y_top: float,
    y_bottom: float,
    amplitude: float,
    width: int,
    color: tuple[int, int, int, int],
    phase: float = 0.0,
    steps: int = 24,
) -> None:
    """Traza una onda de vapor suave con extremos redondeados."""
    pts: list[tuple[float, float]] = []
    for i in range(steps + 1):
        t = i / steps
        y = y_top + (y_bottom - y_top) * t
        x = x_center + math.sin(t * math.pi * 2.0 + phase) * amplitude
        pts.append((x, y))
    draw.line(pts, fill=color, width=width, joint="curve")
    cap_r = width / 2.0
    for px, py in (pts[0], pts[-1]):
        draw.ellipse((px - cap_r, py - cap_r, px + cap_r, py + cap_r), fill=color)


# =============================================================================
# PROPUESTA A: Taza de cafe con vapor sobre escudo cuadrado redondeado rojo
# =============================================================================

def _draw_a_16() -> Image.Image:
    """Version 16x16 dibujada pixel a pixel en enteros."""
    img = Image.new("RGBA", (16, 16), COLOR_TRANSPARENT)
    d = ImageDraw.Draw(img)

    # Fondo cuadrado redondeado rojo con base mas profunda
    d.rounded_rectangle((0, 0, 15, 15), radius=3, fill=COLOR_BRAND, outline=COLOR_BRAND_DEEP, width=1)
    d.rectangle((1, 11, 14, 14), fill=COLOR_BRAND_DEEP)
    # Reafirmar esquinas inferiores limpias
    d.point([(0, 13), (0, 14), (0, 15), (1, 15), (2, 15)], fill=COLOR_TRANSPARENT)
    d.point([(15, 13), (15, 14), (15, 15), (14, 15), (13, 15)], fill=COLOR_TRANSPARENT)
    d.rounded_rectangle((0, 0, 15, 15), radius=3, outline=COLOR_BRAND_DARK, width=1)

    # Vapor amarillo (dos trazos verticales limpios y separados)
    d.rectangle((5, 2, 5, 4), fill=COLOR_ACCENT)
    d.rectangle((8, 2, 8, 4), fill=COLOR_ACCENT)

    # Cuerpo de la taza (blanco)
    d.rounded_rectangle((3, 6, 10, 11), radius=1, fill=COLOR_WHITE)
    d.rectangle((3, 6, 10, 7), fill=COLOR_WHITE)  # boca recta arriba

    # Asa derecha (hueca para lectura nitida)
    d.rectangle((11, 7, 13, 10), fill=COLOR_WHITE)
    d.rectangle((11, 8, 12, 9), fill=COLOR_BRAND)

    # Plato inferior (gris claro para contraste con el cuerpo)
    d.rectangle((2, 13, 12, 13), fill=COLOR_SLATE_200)
    return img


def _draw_a_small(size: int) -> Image.Image:
    """Versiones 20, 24 y 32 px en pixeles enteros 1:1."""
    img = Image.new("RGBA", (size, size), COLOR_TRANSPARENT)
    d = ImageDraw.Draw(img)

    rad = max(4, _r(size * 0.22))
    # Fondo rojo con franja inferior profunda
    d.rounded_rectangle((0, 0, size - 1, size - 1), radius=rad, fill=COLOR_BRAND)
    # Sombra inferior recortada con mascara del mismo fondo
    mask = Image.new("L", (size, size), 0)
    ImageDraw.Draw(mask).rounded_rectangle((0, 0, size - 1, size - 1), radius=rad, fill=255)
    band = Image.new("RGBA", (size, size), COLOR_TRANSPARENT)
    band_y = _r(size * 0.68)
    ImageDraw.Draw(band).rectangle((0, band_y, size - 1, size - 1), fill=COLOR_BRAND_DEEP)
    _paste_clipped(img, band, mask)
    d = ImageDraw.Draw(img)
    d.rounded_rectangle((0, 0, size - 1, size - 1), radius=rad, outline=COLOR_BRAND_DARK, width=1)

    # Vapor amarillo (2 trazos en 20/24 px, 3 en 32 px)
    steam_w = max(1, size // 14)
    steam_top = _r(size * 0.14)
    steam_bot = _r(size * 0.30)
    if size <= 24:
        xs = [_r(size * 0.33), _r(size * 0.54)]
    else:
        xs = [_r(size * 0.28), _r(size * 0.44), _r(size * 0.60)]
    for idx, sx in enumerate(xs):
        y0 = steam_top if idx != 1 else max(2, steam_top - 1)
        d.rectangle((sx, y0, sx + steam_w - 1, steam_bot), fill=COLOR_ACCENT)

    # Taza blanca
    cup_l = _r(size * 0.19)
    cup_r = _r(size * 0.66)
    cup_t = _r(size * 0.38)
    cup_b = _r(size * 0.74)
    cup_rad = max(2, _r(size * 0.10))
    d.rounded_rectangle((cup_l, cup_t, cup_r, cup_b), radius=cup_rad, fill=COLOR_WHITE)
    d.rectangle((cup_l, cup_t, cup_r, cup_t + cup_rad), fill=COLOR_WHITE)

    # Franja sutil amarilla en la taza (solo desde 24 px)
    if size >= 24:
        stripe_y = cup_t + _r((cup_b - cup_t) * 0.22)
        stripe_h = max(1, size // 16)
        d.rectangle((cup_l, stripe_y, cup_r, stripe_y + stripe_h - 1), fill=COLOR_ACCENT)

    # Asa derecha
    h_thick = max(2, _r(size * 0.08))
    h_l = cup_r - 1
    h_r = _r(size * 0.84)
    h_t = cup_t + _r((cup_b - cup_t) * 0.14)
    h_b = cup_b - _r((cup_b - cup_t) * 0.20)
    d.rounded_rectangle((h_l, h_t, h_r, h_b), radius=max(2, (h_b - h_t) // 2), outline=COLOR_WHITE, width=h_thick)

    # Plato
    saucer_t = cup_b + max(2, size // 16)
    saucer_h = max(2, size // 14)
    saucer_l = _r(size * 0.14)
    saucer_r = _r(size * 0.78)
    d.rounded_rectangle((saucer_l, saucer_t, saucer_r, saucer_t + saucer_h - 1), radius=saucer_h // 2, fill=COLOR_SLATE_200)
    return img


def _draw_a_large(size: int) -> Image.Image:
    """Versiones 40, 48, 64, 128 y 256 px con detalle progresivo y curvas suaves."""
    aa = 4

    def draw_fn(canvas: Image.Image, d: ImageDraw.ImageDraw, s: int) -> None:
        pad = _r(s * 0.02)
        rad = _r(s * 0.22)

        # Fondo cuadrado redondeado con borde limpio
        d.rounded_rectangle((pad, pad, s - 1 - pad, s - 1 - pad), radius=rad, fill=COLOR_BRAND)

        # Base profunda inferior dentro del cuadrado redondeado
        base_img = Image.new("RGBA", (s, s), COLOR_TRANSPARENT)
        bd = ImageDraw.Draw(base_img)
        bd.rectangle((0, _r(s * 0.68), s, s), fill=COLOR_BRAND_DEEP)
        mask = Image.new("L", (s, s), 0)
        ImageDraw.Draw(mask).rounded_rectangle((pad, pad, s - 1 - pad, s - 1 - pad), radius=rad, fill=255)
        _paste_clipped(canvas, base_img, mask)

        # Borde exterior e interior sutil para destacar en barras claras y oscuras
        border_w = max(2, _r(s * 0.018))
        d.rounded_rectangle((pad, pad, s - 1 - pad, s - 1 - pad), radius=rad, outline=COLOR_BRAND_DARK, width=border_w)
        if size >= 64:
            in_pad = pad + border_w + _r(s * 0.008)
            d.rounded_rectangle(
                (in_pad, in_pad, s - 1 - in_pad, s - 1 - in_pad),
                radius=max(4, rad - border_w),
                outline=(255, 255, 255, 42),
                width=max(1, _r(s * 0.008)),
            )

        # Tres ondas de vapor amarillas
        steam_w = max(4, _r(s * 0.045))
        amp = s * 0.022
        y_bot = s * 0.315
        waves = [
            (s * 0.31, s * 0.155, 0.2),
            (s * 0.44, s * 0.115, 0.6),
            (s * 0.57, s * 0.165, 1.0),
        ]
        for wx, y_top, phase in waves:
            _draw_wave_polyline(d, wx, y_top, y_bot, amp, steam_w, COLOR_ACCENT, phase=phase)

        # Asa derecha (se dibuja antes del cuerpo para union limpia)
        cup_l = _r(s * 0.19)
        cup_r = _r(s * 0.67)
        cup_t = _r(s * 0.37)
        cup_b = _r(s * 0.74)
        h_thick = max(6, _r(s * 0.068))
        h_l = cup_r - _r(s * 0.08)
        h_r = _r(s * 0.85)
        h_t = cup_t + _r((cup_b - cup_t) * 0.12)
        h_b = cup_b - _r((cup_b - cup_t) * 0.18)
        d.rounded_rectangle((h_l, h_t, h_r, h_b), radius=(h_b - h_t) // 2, outline=COLOR_WHITE, width=h_thick)

        # Cuerpo de la taza con base redondeada y boca plana
        cup_rad = _r(s * 0.13)
        d.rounded_rectangle((cup_l, cup_t, cup_r, cup_b), radius=cup_rad, fill=COLOR_WHITE)
        d.rectangle((cup_l, cup_t, cup_r, cup_t + cup_rad), fill=COLOR_WHITE)

        # Sombra sutil en el borde derecho de la taza (>= 64 px)
        if size >= 64:
            cup_mask = Image.new("L", (s, s), 0)
            cm = ImageDraw.Draw(cup_mask)
            cm.rounded_rectangle((cup_l, cup_t, cup_r, cup_b), radius=cup_rad, fill=255)
            cm.rectangle((cup_l, cup_t, cup_r, cup_t + cup_rad), fill=255)
            shade = Image.new("RGBA", (s, s), COLOR_TRANSPARENT)
            ImageDraw.Draw(shade).rectangle((cup_r - _r(s * 0.065), cup_t, cup_r, cup_b), fill=COLOR_SLATE_200)
            _paste_clipped(canvas, shade, cup_mask)

        # Banda amarilla decorativa en la taza
        band_t = cup_t + _r((cup_b - cup_t) * 0.24)
        band_b = band_t + _r(s * 0.075)
        d.rectangle((cup_l, band_t, cup_r, band_b), fill=COLOR_ACCENT)
        if size >= 64:
            # Borde inferior sutil de la banda amarilla
            d.rectangle((cup_l, band_b - _r(s * 0.012), cup_r, band_b), fill=COLOR_ACCENT_DEEP)

        # Plato inferior
        saucer_t = cup_b + _r(s * 0.035)
        saucer_h = _r(s * 0.065)
        saucer_l = _r(s * 0.13)
        saucer_r = _r(s * 0.77)
        d.rounded_rectangle(
            (saucer_l, saucer_t, saucer_r, saucer_t + saucer_h),
            radius=saucer_h // 2,
            fill=COLOR_SLATE_200,
        )
        if size >= 64:
            # Brillo superior del plato
            d.rounded_rectangle(
                (saucer_l + _r(s * 0.02), saucer_t, saucer_r - _r(s * 0.02), saucer_t + _r(saucer_h * 0.45)),
                radius=max(2, saucer_h // 4),
                fill=COLOR_WHITE,
            )

    return _render_with_aa(size, aa, draw_fn)


def draw_proposal_a(size: int) -> Image.Image:
    if size == 16:
        return _draw_a_16()
    if size <= 32:
        return _draw_a_small(size)
    return _draw_a_large(size)


# =============================================================================
# PROPUESTA B: Ticket de caja + taza (identidad POS) sobre circulo rojo
# =============================================================================

def _draw_b_16() -> Image.Image:
    """Version 16x16 pixel a pixel: circulo rojo, ticket blanco con lineas y taza amarilla."""
    img = Image.new("RGBA", (16, 16), COLOR_TRANSPARENT)
    d = ImageDraw.Draw(img)

    # Circulo rojo con borde profundo
    d.ellipse((0, 0, 15, 15), fill=COLOR_BRAND, outline=COLOR_BRAND_DARK, width=1)

    # Ticket blanco (lado izquierdo-centro)
    d.rectangle((3, 2, 10, 12), fill=COLOR_WHITE)
    # Cabecera amarilla del ticket
    d.rectangle((3, 2, 10, 3), fill=COLOR_ACCENT)
    # Lineas de conceptos del ticket en gris slate
    d.rectangle((4, 5, 9, 5), fill=COLOR_SLATE_600)
    d.rectangle((4, 7, 8, 7), fill=COLOR_SLATE_400)
    d.rectangle((4, 9, 7, 9), fill=COLOR_SLATE_400)

    # Taza amarilla en primer plano (esquina inferior derecha) con separador rojo oscuro
    d.rectangle((7, 8, 13, 13), fill=COLOR_BRAND_DEEP)
    d.rectangle((8, 9, 12, 12), fill=COLOR_ACCENT)
    # Asa de la taza
    d.point([(13, 10), (13, 11)], fill=COLOR_ACCENT)
    return img


def _b_ring_mask(size: int) -> Image.Image:
    """Devuelve mascara L con los pixeles exactos del aro blanco interior de Propuesta B (size >= 32)."""
    if size == 32:
        mask = Image.new("L", (size, size), 0)
        ImageDraw.Draw(mask).ellipse((2, 2, size - 3, size - 3), outline=255, width=1)
        return mask
    aa = 4
    s = size * aa
    pad = _r(s * 0.02)
    border_w = max(4, _r(s * 0.022))
    in_p = pad + border_w + _r(s * 0.022)
    ring_w = max(4, _r(s * 0.016))
    big = Image.new("L", (s, s), 0)
    ImageDraw.Draw(big).ellipse((in_p, in_p, s - 1 - in_p, s - 1 - in_p), outline=255, width=ring_w)
    return big.resize((size, size), Image.Resampling.LANCZOS)


def _draw_b_small(size: int) -> Image.Image:
    """Versiones 20, 24 y 32 px en pixeles enteros 1:1."""
    img = Image.new("RGBA", (size, size), COLOR_TRANSPARENT)
    d = ImageDraw.Draw(img)

    # Circulo rojo con borde oscuro
    d.ellipse((0, 0, size - 1, size - 1), fill=COLOR_BRAND)
    # Media luna inferior mas profunda recortada al circulo
    lower = Image.new("RGBA", (size, size), COLOR_TRANSPARENT)
    ImageDraw.Draw(lower).rectangle((0, _r(size * 0.62), size - 1, size - 1), fill=COLOR_BRAND_DEEP)
    cmask = Image.new("L", (size, size), 0)
    ImageDraw.Draw(cmask).ellipse((0, 0, size - 1, size - 1), fill=255)
    _paste_clipped(img, lower, cmask)
    d = ImageDraw.Draw(img)
    d.ellipse((0, 0, size - 1, size - 1), outline=COLOR_BRAND_DARK, width=1)

    # Aro blanco interior completo en 32 px
    if size >= 32:
        d.ellipse((2, 2, size - 3, size - 3), outline=COLOR_WHITE, width=1)

    if size >= 32:
        # Geometria exacta para 32 px respetando margen >= 1 px rojo respecto al aro blanco
        t_l, t_r, t_t, t_b = 8, 19, 7, 23
        d.rounded_rectangle((t_l, t_t, t_r, t_b), radius=2, fill=COLOR_WHITE)
        for x in range(t_l, t_r - 1, 3):
            d.polygon([(x, t_b), (x + 1, t_b + 1), (min(t_r, x + 3), t_b)], fill=COLOR_WHITE)
        d.rectangle((t_l, t_t, t_r, t_t + 3), fill=COLOR_ACCENT)
        d.rectangle((t_l + 2, 12, t_r - 2, 13), fill=COLOR_SLATE_600)
        d.rectangle((t_l + 2, 15, t_r - 3, 16), fill=COLOR_SLATE_400)
        d.rectangle((t_l + 2, 18, t_r - 5, 19), fill=COLOR_SLATE_400)

        # Halo rojo profundo solo alrededor del cuerpo de la taza (separa taza del ticket)
        c_l, c_r, c_t, c_b = 14, 21, 16, 23
        d.rounded_rectangle((c_l - 1, c_t - 1, c_r + 1, c_b + 1), radius=3, fill=COLOR_BRAND_DEEP)

        # Asa amarilla contenida dentro de x <= 24 (deja >= 2 px rojos antes del aro blanco)
        d.rounded_rectangle((20, 17, 24, 21), radius=2, outline=COLOR_ACCENT, width=2)
        # Cuerpo de la taza amarilla
        d.rounded_rectangle((c_l, c_t, c_r, c_b), radius=2, fill=COLOR_ACCENT)
        d.rectangle((c_l, c_t, c_r, c_t + 2), fill=COLOR_ACCENT)
        d.rectangle((c_l + 1, c_t + 1, c_r - 1, c_t + 1), fill=COLOR_WHITE)
        return img

    # Versiones 20 y 24 px (sin aro blanco)
    t_l = _r(size * 0.22)
    t_r = _r(size * 0.66)
    t_t = _r(size * 0.16)
    t_b = _r(size * 0.78)
    d.rounded_rectangle((t_l, t_t, t_r, t_b), radius=max(1, size // 16), fill=COLOR_WHITE)

    hdr_h = max(2, _r(size * 0.11))
    d.rectangle((t_l, t_t, t_r, t_t + hdr_h - 1), fill=COLOR_ACCENT)

    line_h = max(1, size // 16)
    l_pad = max(2, _r(size * 0.06))
    y1 = t_t + hdr_h + max(2, size // 12)
    y2 = y1 + line_h + max(2, size // 12)
    y3 = y2 + line_h + max(2, size // 12)
    d.rectangle((t_l + l_pad, y1, t_r - l_pad, y1 + line_h - 1), fill=COLOR_SLATE_600)
    d.rectangle((t_l + l_pad, y2, t_r - l_pad - max(2, size // 10), y2 + line_h - 1), fill=COLOR_SLATE_400)
    if y3 + line_h < t_b - 2:
        d.rectangle((t_l + l_pad, y3, t_r - l_pad - max(3, size // 7), y3 + line_h - 1), fill=COLOR_SLATE_400)

    c_l = _r(size * 0.45)
    c_r = _r(size * 0.72)
    c_t = _r(size * 0.50)
    c_b = _r(size * 0.78)
    halo = max(1, size // 16)
    d.rounded_rectangle((c_l - halo, c_t - halo, c_r + halo, c_b + halo), radius=max(2, size // 10), fill=COLOR_BRAND_DEEP)

    h_w = max(1, size // 14)
    d.rounded_rectangle(
        (c_r - 1, c_t + max(1, (c_b - c_t) // 6), min(size - 3, c_r + max(2, size // 9)), c_b - max(1, (c_b - c_t) // 4)),
        radius=max(1, size // 12),
        outline=COLOR_ACCENT,
        width=h_w,
    )
    d.rounded_rectangle((c_l, c_t, c_r, c_b), radius=max(2, size // 12), fill=COLOR_ACCENT)
    d.rectangle((c_l, c_t, c_r, c_t + max(1, size // 12)), fill=COLOR_ACCENT)
    d.rectangle((c_l + 1, c_t + 1, c_r - 1, c_t + max(1, size // 20)), fill=COLOR_WHITE)
    return img


def _draw_b_large(size: int) -> Image.Image:
    """Versiones 40, 48, 64, 128 y 256 px: circulo rojo, aro blanco completo, ticket serrado y taza amarilla."""
    aa = 4

    def draw_fn(canvas: Image.Image, d: ImageDraw.ImageDraw, s: int) -> None:
        pad = _r(s * 0.02)

        # Circulo principal rojo
        d.ellipse((pad, pad, s - 1 - pad, s - 1 - pad), fill=COLOR_BRAND)

        # Media luna inferior mas profunda para volumen sutil
        lower = Image.new("RGBA", (s, s), COLOR_TRANSPARENT)
        ImageDraw.Draw(lower).rectangle((0, _r(s * 0.62), s, s), fill=COLOR_BRAND_DEEP)
        cmask = Image.new("L", (s, s), 0)
        ImageDraw.Draw(cmask).ellipse((pad, pad, s - 1 - pad, s - 1 - pad), fill=255)
        _paste_clipped(canvas, lower, cmask)

        # Borde exterior oscuro y aro blanco interior continuo
        border_w = max(4, _r(s * 0.022))
        d.ellipse((pad, pad, s - 1 - pad, s - 1 - pad), outline=COLOR_BRAND_DARK, width=border_w)
        in_p = pad + border_w + _r(s * 0.022)
        ring_w = max(4, _r(s * 0.016))
        d.ellipse((in_p, in_p, s - 1 - in_p, s - 1 - in_p), outline=COLOR_WHITE, width=ring_w)

        # Ticket blanco con borde inferior dentado (zigzag), contenido dentro del aro blanco
        t_l = _r(s * 0.24)
        t_r = _r(s * 0.62)
        t_t = _r(s * 0.21)
        t_b = _r(s * 0.74)
        tooth_count = 6
        tooth_h = _r(s * 0.032)
        tooth_w = (t_r - t_l) / tooth_count

        # Sombra sutil del ticket
        sh = _r(s * 0.018)
        d.rounded_rectangle((t_l + sh, t_t + sh, t_r + sh, t_b + sh), radius=_r(s * 0.036), fill=(0x7F, 0x1D, 0x1D, 140))

        # Cuerpo del ticket
        pts: list[tuple[float, float]] = [(t_l, t_t), (t_r, t_t), (t_r, t_b)]
        for i in range(tooth_count):
            x_right = t_r - i * tooth_w
            x_mid = x_right - tooth_w / 2.0
            x_left = x_right - tooth_w
            pts.append((x_mid, t_b + tooth_h))
            pts.append((x_left, t_b))
        d.polygon(pts, fill=COLOR_WHITE)
        # Cabecera amarilla del ticket
        d.rounded_rectangle((t_l, t_t, t_r, t_t + _r(s * 0.12)), radius=_r(s * 0.032), fill=COLOR_ACCENT)
        d.rectangle((t_l, t_t + _r(s * 0.06), t_r, t_t + _r(s * 0.105)), fill=COLOR_ACCENT)

        # Lineas de conceptos en gris slate
        l_pad = _r(s * 0.048)
        line_h = _r(s * 0.033)
        rows = [
            (0.36, 0.55, COLOR_SLATE_600),
            (0.45, 0.50, COLOR_SLATE_400),
            (0.54, 0.45, COLOR_SLATE_400),
            (0.63, 0.42, COLOR_SLATE_300),
        ]
        for y_frac, r_frac, col in rows:
            ly = _r(s * y_frac)
            lr = _r(s * r_frac)
            d.rounded_rectangle((t_l + l_pad, ly, lr, ly + line_h), radius=line_h // 2, fill=col)

        # Taza amarilla en primer plano (abajo a la derecha), con margen amplio respecto al aro blanco
        c_l = _r(s * 0.44)
        c_r = _r(s * 0.70)
        c_t = _r(s * 0.49)
        c_b = _r(s * 0.75)
        halo = _r(s * 0.032)

        # Recorte/halo rojo profundo alrededor del cuerpo para separar la taza del ticket
        d.rounded_rectangle(
            (c_l - halo, c_t - halo, c_r + halo, c_b + halo),
            radius=_r(s * 0.085),
            fill=COLOR_BRAND_DEEP,
        )

        # Pequeno vapor amarillo sobre la taza (desde 64 px), separado del ticket y del aro
        if size >= 64:
            sw = max(3, _r(s * 0.024))
            _draw_wave_polyline(d, c_l + (c_r - c_l) * 0.56, c_t - s * 0.10, c_t - s * 0.035, s * 0.010, sw, COLOR_ACCENT, phase=0.2)
            _draw_wave_polyline(d, c_l + (c_r - c_l) * 0.82, c_t - s * 0.12, c_t - s * 0.035, s * 0.010, sw, COLOR_ACCENT, phase=0.9)

        # Asa de la taza amarilla (termina en x = 0.79*s, dejando amplio rojo antes del aro en ~0.92*s)
        h_thick = max(5, _r(s * 0.044))
        d.rounded_rectangle(
            (c_r - _r(s * 0.04), c_t + _r((c_b - c_t) * 0.15), _r(s * 0.79), c_b - _r((c_b - c_t) * 0.22)),
            radius=_r(s * 0.06),
            outline=COLOR_ACCENT,
            width=h_thick,
        )

        # Cuerpo de la taza amarilla
        cup_rad = _r(s * 0.08)
        d.rounded_rectangle((c_l, c_t, c_r, c_b), radius=cup_rad, fill=COLOR_ACCENT)
        d.rectangle((c_l, c_t, c_r, c_t + cup_rad), fill=COLOR_ACCENT)
        # Borde superior blanco y sombra inferior ambar
        d.rectangle((c_l + _r(s * 0.018), c_t + _r(s * 0.020), c_r - _r(s * 0.018), c_t + _r(s * 0.050)), fill=COLOR_WHITE)
        d.rounded_rectangle(
            (c_l + _r(s * 0.018), c_b - _r(s * 0.040), c_r - _r(s * 0.018), c_b),
            radius=_r(s * 0.022),
            fill=COLOR_ACCENT_DEEP,
        )

    return _render_with_aa(size, aa, draw_fn)


def draw_proposal_b(size: int) -> Image.Image:
    if size == 16:
        return _draw_b_16()
    if size <= 32:
        return _draw_b_small(size)
    return _draw_b_large(size)


# =============================================================================
# PROPUESTA C: Monograma geometrico "CI" con acento de vapor/cafe
# =============================================================================

def _draw_c_16() -> Image.Image:
    """Version 16x16 pixel a pixel: escudo slate con marco rojo, 'C' blanca e 'I' amarilla con chispa de vapor."""
    img = Image.new("RGBA", (16, 16), COLOR_TRANSPARENT)
    d = ImageDraw.Draw(img)

    # Marco rojo + interior slate oscuro (contrasta en fondos claros y oscuros)
    d.rounded_rectangle((0, 0, 15, 15), radius=3, fill=COLOR_BRAND)
    d.rounded_rectangle((1, 1, 14, 14), radius=2, fill=COLOR_SLATE_800)

    # Letra "C" geometrica blanca (x=3..8, y=4..11, trazo de 2 px)
    d.rectangle((3, 4, 8, 5), fill=COLOR_WHITE)   # barra superior
    d.rectangle((3, 4, 4, 11), fill=COLOR_WHITE)  # asta izquierda
    d.rectangle((3, 10, 8, 11), fill=COLOR_WHITE) # barra inferior

    # Letra "I" amarilla como taza/pilar (x=10..12, y=6..11) + chispa de vapor arriba (y=3..4)
    d.rectangle((10, 6, 12, 11), fill=COLOR_ACCENT)
    d.rectangle((10, 3, 12, 4), fill=COLOR_ACCENT)
    # Remate blanco en la boca de la "I" para sugerir taza
    d.rectangle((10, 6, 12, 6), fill=COLOR_WHITE)
    return img


def _draw_c_small(size: int) -> Image.Image:
    """Versiones 20, 24 y 32 px en pixeles enteros 1:1."""
    img = Image.new("RGBA", (size, size), COLOR_TRANSPARENT)
    d = ImageDraw.Draw(img)

    rad = max(4, _r(size * 0.22))
    frame = max(2, _r(size * 0.08))

    # Marco exterior rojo + nucleo slate oscuro
    d.rounded_rectangle((0, 0, size - 1, size - 1), radius=rad, fill=COLOR_BRAND)
    d.rounded_rectangle((frame, frame, size - 1 - frame, size - 1 - frame), radius=max(2, rad - frame), fill=COLOR_SLATE_800)

    # Franja inferior roja decorativa dentro del escudo
    if size >= 24:
        bar_h = max(2, size // 12)
        d.rectangle((frame + 1, size - 1 - frame - bar_h, size - 2 - frame, size - 1 - frame), fill=COLOR_BRAND_DEEP)

    # Geometria de "C" blanca
    stroke = max(2, _r(size * 0.125))
    c_l = _r(size * 0.18)
    c_r = _r(size * 0.56)
    c_t = _r(size * 0.24)
    c_b = _r(size * 0.76)

    d.rounded_rectangle((c_l, c_t, c_r, c_b), radius=max(3, _r(size * 0.14)), fill=COLOR_WHITE)
    # Hueco interior de la "C"
    d.rounded_rectangle(
        (c_l + stroke, c_t + stroke, c_r + 2, c_b - stroke),
        radius=max(1, _r(size * 0.06)),
        fill=COLOR_SLATE_800,
    )

    # "I" amarilla estilizada como vaso/taza con vapor arriba
    i_l = _r(size * 0.65)
    i_r = _r(size * 0.81)
    i_t = _r(size * 0.40)
    i_b = c_b
    d.rounded_rectangle((i_l, i_t, i_r, i_b), radius=max(1, stroke // 2), fill=COLOR_ACCENT)
    d.rectangle((i_l, i_t, i_r, i_t + max(1, size // 16)), fill=COLOR_WHITE)

    # Vapor amarillo sobre la "I" (dos trazos en 32 px, un acento limpio en 20-24 px)
    v_t = _r(size * 0.21)
    v_b = i_t - max(2, size // 12)
    if size >= 32:
        vw = max(2, size // 16)
        d.rectangle((i_l, v_t + 1, i_l + vw - 1, v_b), fill=COLOR_ACCENT)
        d.rectangle((i_r - vw + 1, v_t, i_r, v_b), fill=COLOR_ACCENT)
    else:
        d.rounded_rectangle((i_l, v_t, i_r, v_b), radius=1, fill=COLOR_ACCENT)

    return img


def _draw_c_large(size: int) -> Image.Image:
    """Versiones 40, 48, 64, 128 y 256 px: escudo slate con marco rojo, 'C' geometrica e 'I' taza con vapor."""
    aa = 4

    def draw_fn(canvas: Image.Image, d: ImageDraw.ImageDraw, s: int) -> None:
        pad = _r(s * 0.02)
        rad = _r(s * 0.22)
        frame = _r(s * 0.075)

        # Marco exterior rojo + bisel oscuro
        d.rounded_rectangle((pad, pad, s - 1 - pad, s - 1 - pad), radius=rad, fill=COLOR_BRAND)
        d.rounded_rectangle(
            (pad, pad, s - 1 - pad, s - 1 - pad),
            radius=rad,
            outline=COLOR_BRAND_DARK,
            width=max(2, _r(s * 0.016)),
        )

        # Nucleo slate oscuro
        in_p = pad + frame
        in_rad = max(4, rad - frame + _r(s * 0.01))
        d.rounded_rectangle((in_p, in_p, s - 1 - in_p, s - 1 - in_p), radius=in_rad, fill=COLOR_SLATE_800)

        # Detalle inferior rojo oscuro recortado al nucleo
        inner_mask = Image.new("L", (s, s), 0)
        ImageDraw.Draw(inner_mask).rounded_rectangle((in_p, in_p, s - 1 - in_p, s - 1 - in_p), radius=in_rad, fill=255)
        foot = Image.new("RGBA", (s, s), COLOR_TRANSPARENT)
        ImageDraw.Draw(foot).rectangle((0, _r(s * 0.83), s, s), fill=COLOR_BRAND_DEEP)
        _paste_clipped(canvas, foot, inner_mask)

        # Letra "C" geometrica en blanco puro (trazo grueso y moderno)
        stroke = _r(s * 0.118)
        c_l = _r(s * 0.19)
        c_r = _r(s * 0.56)
        c_t = _r(s * 0.24)
        c_b = _r(s * 0.74)
        outer_r = _r(s * 0.16)
        inner_r = max(4, outer_r - stroke + _r(s * 0.02))

        d.rounded_rectangle((c_l, c_t, c_r, c_b), radius=outer_r, fill=COLOR_WHITE)
        d.rounded_rectangle(
            (c_l + stroke, c_t + stroke, c_r + _r(s * 0.05), c_b - stroke),
            radius=inner_r,
            fill=COLOR_SLATE_800,
        )

        # "I" estilizada como vaso/taza de cafe en amarillo (#FACC15) con tapa blanca
        i_l = _r(s * 0.64)
        i_r = _r(s * 0.80)
        i_t = _r(s * 0.40)
        i_b = c_b
        # Cuerpo ligeramente conico de vaso de cafeteria
        taper = _r(s * 0.018)
        cup_poly = [
            (i_l, i_t),
            (i_r, i_t),
            (i_r - taper, i_b),
            (i_l + taper, i_b),
        ]
        d.polygon(cup_poly, fill=COLOR_ACCENT)
        # Base redondeada del vaso
        d.rounded_rectangle((i_l + taper, i_b - _r(s * 0.045), i_r - taper, i_b), radius=_r(s * 0.02), fill=COLOR_ACCENT)
        # Sombra sutil derecha del vaso (>= 64 px)
        if size >= 64:
            d.polygon(
                [(i_r - _r(s * 0.038), i_t), (i_r, i_t), (i_r - taper, i_b), (i_r - taper - _r(s * 0.032), i_b)],
                fill=COLOR_ACCENT_DEEP,
            )

        # Tapa/borde blanco limpio del vaso (da remate horizontal a la "I")
        lid_pad = _r(s * 0.018)
        lid_h = _r(s * 0.052)
        d.rounded_rectangle((i_l - lid_pad, i_t - _r(s * 0.015), i_r + lid_pad, i_t + lid_h), radius=lid_h // 2, fill=COLOR_WHITE)

        # Dos ondas de vapor amarillas elevandose sobre la "I"
        sw = max(4, _r(s * 0.034))
        _draw_wave_polyline(d, i_l + (i_r - i_l) * 0.30, s * 0.21, i_t - s * 0.045, s * 0.015, sw, COLOR_ACCENT, phase=0.2)
        _draw_wave_polyline(d, i_l + (i_r - i_l) * 0.72, s * 0.18, i_t - s * 0.045, s * 0.015, sw, COLOR_ACCENT, phase=0.9)

    return _render_with_aa(size, aa, draw_fn)


def draw_proposal_c(size: int) -> Image.Image:
    if size == 16:
        return _draw_c_16()
    if size <= 32:
        return _draw_c_small(size)
    return _draw_c_large(size)


PROPOSALS: list[tuple[str, str, Callable[[int], Image.Image]]] = [
    ("A", "Taza con vapor", draw_proposal_a),
    ("B", "Ticket y taza", draw_proposal_b),
    ("C", "Monograma CI", draw_proposal_c),
]


def _load_font(repo_root: Path, bold: bool, size: int) -> ImageFont.FreeTypeFont | ImageFont.ImageFont:
    font_name = "Roboto-Bold.ttf" if bold else "Roboto-Regular.ttf"
    font_path = repo_root / "assets" / "fonts" / font_name
    if font_path.exists():
        return ImageFont.truetype(str(font_path), size=size)
    return ImageFont.load_default()


def build_comparison_sheet(
    repo_root: Path,
    icons: dict[str, dict[int, Image.Image]],
) -> Image.Image:
    """Genera hoja-propuestas.png con A, B, C a 16, 32, 48 y 256 px en fondo claro y oscuro."""
    col_w = 340
    margin_x = 40
    header_h = 90
    panel_gap = 28
    panel_pad_y = 28
    panel_title_h = 34
    small_row_h = 74
    large_row_h = 274
    label_row_h = 44
    panel_h = panel_pad_y + panel_title_h + small_row_h + large_row_h + label_row_h + 18

    width = margin_x * 2 + col_w * 3
    height = header_h + panel_h * 2 + panel_gap + 32

    sheet = Image.new("RGBA", (width, height), COLOR_WHITE)
    draw = ImageDraw.Draw(sheet)

    f_title = _load_font(repo_root, bold=True, size=26)
    f_sub = _load_font(repo_root, bold=False, size=15)
    f_panel = _load_font(repo_root, bold=True, size=16)
    f_letter = _load_font(repo_root, bold=True, size=22)
    f_size = _load_font(repo_root, bold=False, size=12)

    # Encabezado general
    draw.text((margin_x, 20), "Cafeteria ITCH — Propuestas de icono", fill=COLOR_SLATE_800, font=f_title)
    draw.text(
        (margin_x, 54),
        "Comparativa a 16, 32, 48 y 256 px sobre fondo claro (#F1F5F9) y oscuro (#1F2937)",
        fill=COLOR_SLATE_600,
        font=f_sub,
    )

    panels = [
        ("Fondo claro (#F1F5F9)", COLOR_SLATE_100, COLOR_SLATE_800, COLOR_SLATE_600, COLOR_SLATE_300),
        ("Fondo oscuro (#1F2937)", COLOR_SLATE_800, COLOR_WHITE, COLOR_SLATE_300, COLOR_SLATE_600),
    ]

    for p_idx, (p_label, bg_col, fg_col, muted_col, border_col) in enumerate(panels):
        py = header_h + p_idx * (panel_h + panel_gap)
        draw.rounded_rectangle(
            (margin_x, py, width - margin_x, py + panel_h),
            radius=14,
            fill=bg_col,
            outline=border_col,
            width=1,
        )
        draw.text((margin_x + 20, py + 16), p_label, fill=fg_col, font=f_panel)

        for c_idx, (code, subtitle, _) in enumerate(PROPOSALS):
            cx_left = margin_x + c_idx * col_w
            cx_center = cx_left + col_w // 2

            # Fila superior: 16, 32 y 48 px alineados por la base
            small_sizes = [16, 32, 48]
            spacing = 36
            total_w = sum(small_sizes) + spacing * (len(small_sizes) - 1)
            cur_x = cx_center - total_w // 2
            base_y = py + panel_pad_y + panel_title_h + 52

            for sz in small_sizes:
                ic = icons[code][sz]
                sheet.alpha_composite(ic, (cur_x, base_y - sz))
                sz_txt = f"{sz}px"
                bbox = draw.textbbox((0, 0), sz_txt, font=f_size)
                tw = bbox[2] - bbox[0]
                draw.text((cur_x + (sz - tw) // 2, base_y + 6), sz_txt, fill=muted_col, font=f_size)
                cur_x += sz + spacing

            # Fila principal: 256 px centrado
            ic_256 = icons[code][256]
            y_256 = py + panel_pad_y + panel_title_h + small_row_h + 8
            sheet.alpha_composite(ic_256, (cx_center - 128, y_256))

            # Etiqueta A / B / C debajo de cada propuesta
            label_y = y_256 + 266
            lbl = f"{code}  —  {subtitle}"
            bbox = draw.textbbox((0, 0), lbl, font=f_letter)
            lw = bbox[2] - bbox[0]
            draw.text((cx_center - lw // 2, label_y), lbl, fill=fg_col, font=f_letter)

    return sheet


VERIFY_RING_SIZES = [32, 48, 64, 128, 256]


def _is_white_ring_pixel(rgba: tuple[int, int, int, int]) -> bool:
    """True si el pixel es blanco puro o antialias de blanco sobre rojo (nunca amarillo ni rojo puro)."""
    r, g, b, a = rgba
    return a >= 250 and r >= 170 and g >= 110 and b >= 110 and abs(g - b) <= 35


def _is_red_bg_pixel(rgba: tuple[int, int, int, int]) -> bool:
    """True si el pixel corresponde al fondo rojo (#B91C1C o #991B1B)."""
    r, g, b, a = rgba
    return a >= 250 and r >= 120 and g <= 70 and b <= 70 and abs(g - b) <= 25


def _is_yellow_cup_pixel(rgba: tuple[int, int, int, int]) -> bool:
    """True si el pixel pertenece a la taza o al asa amarilla (#FACC15 / #CA8A04)."""
    r, g, b, a = rgba
    return a >= 200 and r >= 180 and g >= 120 and b <= 95 and (g - b) >= 60


def verify_proposal_b_ring_and_gap(icons_b: dict[int, Image.Image]) -> dict[int, dict[str, int]]:
    """Verifica pixel a pixel en 32, 48, 64, 128 y 256 px:
    1) El aro blanco interior es continuo en los 360 grados (todos sus pixeles son blancos o antialias del aro).
    2) Entre el asa amarilla (lado derecho) y el aro blanco hay al menos 1 px rojo en toda fila del asa.
    Falla con AssertionError descriptivo si cualquier tamano incumple.
    """
    report: dict[int, dict[str, int]] = {}
    for size in VERIFY_RING_SIZES:
        if size not in icons_b:
            raise AssertionError(f"Propuesta B: falta el tamano {size} px para verificar el aro blanco.")
        img = icons_b[size]
        px = img.load()
        ring_mask = _b_ring_mask(size)
        rm_px = ring_mask.load()

        # 1) Recorrer todos los pixeles del aro blanco y comprobar que siguen blancos o antialias del aro
        checked_ring_pixels = 0
        for y in range(size):
            for x in range(size):
                if rm_px[x, y] >= 128:
                    rgba = px[x, y]
                    if not _is_white_ring_pixel(rgba):
                        raise AssertionError(
                            f"Propuesta B ({size} px): el aro blanco esta alterado/tapado en pixel ({x}, {y}) "
                            f"con RGBA={rgba} (esperado blanco o antialias del aro)."
                        )
                    checked_ring_pixels += 1
        if checked_ring_pixels == 0:
            raise AssertionError(f"Propuesta B ({size} px): no se detecto ningun pixel del aro blanco.")

        # 2) Medir el espacio rojo entre el extremo derecho del asa amarilla y el aro blanco
        #    Restringimos a las filas de la taza/asa (mitad inferior y lado derecho)
        y_start = int(size * 0.48)
        y_end = int(size * 0.85)
        min_red_gap: int | None = None
        min_gap_row = -1
        handle_rightmost_x = -1
        ring_leftmost_x_at_min = -1

        for y in range(y_start, min(size, y_end + 1)):
            # Buscar el pixel amarillo mas a la derecha en la mitad derecha
            x_handle = -1
            for x in range(size - 1, size // 2 - 1, -1):
                if _is_yellow_cup_pixel(px[x, y]):
                    x_handle = x
                    break
            if x_handle < 0:
                continue

            # Desde x_handle + 1 hacia la derecha, localizar el inicio del aro blanco
            x_ring = -1
            red_count = 0
            for x in range(x_handle + 1, size):
                rgba = px[x, y]
                if _is_white_ring_pixel(rgba):
                    x_ring = x
                    break
                if _is_red_bg_pixel(rgba):
                    red_count += 1

            if x_ring < 0:
                raise AssertionError(
                    f"Propuesta B ({size} px): no se encontro el aro blanco a la derecha del asa en fila y={y} "
                    f"(asa termina en x={x_handle})."
                )
            if red_count < 1:
                raise AssertionError(
                    f"Propuesta B ({size} px): el asa (x={x_handle}) toca o invade el aro blanco (x={x_ring}) "
                    f"en fila y={y}; pixeles rojos entre ambos={red_count} (minimo requerido: 1 px)."
                )

            if min_red_gap is None or red_count < min_red_gap:
                min_red_gap = red_count
                min_gap_row = y
                handle_rightmost_x = x_handle
                ring_leftmost_x_at_min = x_ring

        if min_red_gap is None:
            raise AssertionError(f"Propuesta B ({size} px): no se detectaron pixeles del asa amarilla.")

        report[size] = {
            "checked_ring_samples": checked_ring_pixels,
            "min_red_gap_px": min_red_gap,
            "min_gap_row": min_gap_row,
            "handle_x": handle_rightmost_x,
            "ring_x": ring_leftmost_x_at_min,
        }
    return report


def _save_ico(icons_b: dict[int, Image.Image], path: Path) -> None:
    """Guarda .ico multi-tamano usando las imagenes propias de cada tamano (sin reescalar 256)."""
    path.parent.mkdir(parents=True, exist_ok=True)
    largest = icons_b[256]
    append = [icons_b[sz] for sz in SIZES if sz != 256]
    largest.save(
        path,
        format="ICO",
        sizes=[(sz, sz) for sz in SIZES],
        append_images=append,
    )


def main() -> int:
    repo_root = Path(__file__).resolve().parent.parent
    icon_root = repo_root / "assets" / "icono"
    out_dir = icon_root / "propuestas"
    out_dir.mkdir(parents=True, exist_ok=True)

    icons: dict[str, dict[int, Image.Image]] = {}
    for code, _, fn in PROPOSALS:
        icons[code] = {}
        for size in SIZES:
            img = fn(size)
            icons[code][size] = img
            _save_png(img, out_dir / f"propuesta-{code}-{size}.png")

    # Comprobacion obligatoria de pixeles en Propuesta B (aro blanco continuo y espacio >= 1 px rojo)
    metrics = verify_proposal_b_ring_and_gap(icons["B"])
    for size in VERIFY_RING_SIZES:
        m = metrics[size]
        print(
            f"[OK] Propuesta B {size}px: aro continuo ({m['checked_ring_samples']} muestras), "
            f"espacio minimo asa-aro = {m['min_red_gap_px']} px rojos "
            f"(fila y={m['min_gap_row']}, asa x={m['handle_x']}, aro x={m['ring_x']})"
        )

    sheet = build_comparison_sheet(repo_root, icons)
    _save_png(sheet, out_dir / "hoja-propuestas.png")

    # Salidas finales de la propuesta elegida (B)
    _save_ico(icons["B"], icon_root / "cafeteria.ico")
    _save_png(icons["B"][256], icon_root / "cafeteria-256.png")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
