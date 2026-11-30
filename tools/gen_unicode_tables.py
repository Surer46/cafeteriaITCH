#!/usr/bin/env python3
"""Genera src/contracts/unicode_tables.inc con las tablas de rangos Unicode que usa app::contracts (text_width).

Uso, desde la raíz del repositorio:  python tools/gen_unicode_tables.py
Solo usa la biblioteca estándar (unicodedata); la versión de Unicode es la del intérprete y queda escrita en el
archivo generado. No hace falta ejecutarlo para compilar: el resultado se versiona.
"""

import os
import unicodedata

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "src", "contracts", "unicode_tables.inc")


# Letras y marcas que no se ven (Default_Ignorable_Code_Point entre L* y M*): unión de grafemas U+034F, rellenos del
# Hangul, vocales inherentes jemer, selectores de variación y selectores mongoles.
INVISIBLE_LETTERS_AND_MARKS = (
    (0x034F, 0x034F), (0x115F, 0x1160), (0x17B4, 0x17B5), (0x180B, 0x180F), (0x3164, 0x3164), (0xFE00, 0xFE0F),
    (0xFFA0, 0xFFA0), (0xE0100, 0xE01EF),
)


def visible_letter_or_mark(cp, c):
    return unicodedata.category(c)[0] in "LM" and not any(a <= cp <= b for a, b in INVISIBLE_LETTERS_AND_MARKS)


def ranges(predicate):
    out, start, last = [], None, None
    for cp in range(0x110000):
        if 0xD800 <= cp <= 0xDFFF:
            continue
        if predicate(cp, chr(cp)):
            if start is not None and cp == last + 1:
                last = cp
                continue
            if start is not None:
                out.append((start, last))
            start = last = cp
    if start is not None:
        out.append((start, last))
    return out


def table(name, comment, items):
    lines = [f"// {comment} ({len(items)} rangos).", f"constexpr CodeRange {name}[] = {{"]
    row = []
    for first, last in items:
        row.append(f"{{0x{first:04X}, 0x{last:04X}}},")
        if len(row) == 6:
            lines.append("    " + " ".join(row))
            row = []
    if row:
        lines.append("    " + " ".join(row))
    lines.append("};")
    return "\n".join(lines)


def main():
    letters = ranges(lambda _cp, c: unicodedata.category(c)[0] in "LNM")
    visible = ranges(visible_letter_or_mark)
    # No avanzan en un ticket de ancho fijo: marcas que no ocupan espacio, caracteres de formato y las vocales y
    # consonantes finales del Hangul descompuesto (U+1160..U+11FF).
    zero = ranges(lambda cp, c: unicodedata.category(c) in ("Mn", "Me", "Cf") or 0x1160 <= cp <= 0x11FF)
    # Ocupan dos columnas: ancho East Asian «Wide» o «Fullwidth» (UAX #11).
    wide = ranges(lambda _cp, c: unicodedata.east_asian_width(c) in ("W", "F"))
    text = "\n\n".join((
        "// Generado por tools/gen_unicode_tables.py a partir de Unicode " + unicodedata.unidata_version + ". No editar a mano.",
        table("kLetterNumberMark", "Letras, números y marcas combinantes: categorías L*, N* y M*", letters),
        table("kVisibleLetterMark", "Letras y marcas que se ven: categorías L* y M* sin las invisibles", visible),
        table("kZeroWidth", "Sin avance", zero),
        table("kWide", "Dos columnas", wide),
    )) + "\n"
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    print(f"{OUT}: Unicode {unicodedata.unidata_version}; L/N/M {len(letters)}, L/M visibles {len(visible)}, sin avance {len(zero)}, anchos {len(wide)}")


if __name__ == "__main__":
    main()
