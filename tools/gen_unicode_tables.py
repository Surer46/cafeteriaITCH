#!/usr/bin/env python3
"""Genera src/contracts/unicode_tables.inc con las tablas de rangos Unicode que usa app::contracts (text_width).

Uso, desde la raíz del repositorio:  python tools/gen_unicode_tables.py
Usa la biblioteca estándar (unicodedata) y, para las propiedades que no trae (Script y Default_Ignorable_Code_Point),
los archivos de Unicode versionados en tools/unicode/ (licencia en tools/unicode/UNICODE_LICENSE.txt). Ambas fuentes
deben ser de la misma versión de Unicode. No usa la red. No hace falta ejecutarlo para compilar: el resultado se
versiona.
"""

import os
import unicodedata

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, "src", "contracts", "unicode_tables.inc")
UCD = os.path.join(ROOT, "tools", "unicode")

# Escrituras en las que U+200C y U+200D forman parte de la ortografía (UAX #31, reglas A1, A2 y B). Son:
#  1. las pedidas;
REQUESTED_SCRIPTS = ("Arabic", "Syriac", "Nko", "Mongolian", "Devanagari", "Bengali", "Gurmukhi", "Gujarati", "Oriya",
                     "Tamil", "Telugu", "Kannada", "Malayalam", "Sinhala")
#  2. las demás de letra enlazada, como el árabe (ArabicShaping.txt no está en el repositorio: se nombran aquí);
CURSIVE_SCRIPTS = ("Adlam", "Chorasmian", "Hanifi_Rohingya", "Mandaic", "Manichaean", "Old_Uyghur", "Phags_Pa",
                   "Psalter_Pahlavi", "Sogdian")
#  3. las que tienen virama (carácter con Canonical_Combining_Class 9), calculadas a partir de Unicode.
# Estas nunca deben quedar en la lista: en ellas un unificador solo sirve para que dos textos distintos se vean iguales.
NEVER_SCRIPTS = ("Latin", "Greek", "Cyrillic", "Armenian", "Georgian", "Hebrew", "Han", "Hiragana", "Katakana", "Hangul",
                 "Bopomofo", "Ethiopic", "Common", "Inherited")


def read_ucd(name):
    """Filas (primero, último, valor) de un archivo de Unicode; comprueba que sea de la versión del intérprete."""
    rows = []
    with open(os.path.join(UCD, name), encoding="utf-8") as f:
        header = f.readline()
        expected = f"{name[:-4]}-{unicodedata.unidata_version}.txt"
        assert expected in header, f"{name}: se esperaba {expected} y dice {header.strip()}"
        for line in f:
            data = line.split("#", 1)[0].strip()
            if not data:
                continue
            fields = [x.strip() for x in data.split(";")]
            first, _, last = fields[0].partition("..")
            rows.append((int(first, 16), int(last or first, 16), fields[1]))
    return rows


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


def script_table(name, comment, items, ids):
    lines = [f"// {comment} ({len(items)} rangos).", f"constexpr ScriptRange {name}[] = {{"]
    row = []
    for first, last, script in items:
        row.append(f"{{0x{first:04X}, 0x{last:04X}, {ids[script]}}},")
        if len(row) == 4:
            lines.append("    " + " ".join(row))
            row = []
    if row:
        lines.append("    " + " ".join(row))
    lines.append("};")
    return "\n".join(lines)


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
    ignorable_set = set()
    for first, last, value in read_ucd("DerivedCoreProperties.txt"):
        if value == "Default_Ignorable_Code_Point":
            ignorable_set.update(range(first, last + 1))
    ignorable = ranges(lambda cp, _c: cp in ignorable_set)
    visible = ranges(lambda cp, c: unicodedata.category(c)[0] in "LM" and cp not in ignorable_set)

    script_of = {}
    for first, last, value in read_ucd("Scripts.txt"):
        for cp in range(first, last + 1):
            script_of[cp] = value
    virama = {s for cp, s in script_of.items() if unicodedata.combining(chr(cp)) == 9} - {"Common", "Inherited"}
    allowed = sorted(set(REQUESTED_SCRIPTS) | set(CURSIVE_SCRIPTS) | virama)
    assert set(allowed) <= set(script_of.values()), "Hay un nombre de escritura que Scripts.txt no conoce"
    assert not set(allowed) & set(NEVER_SCRIPTS), set(allowed) & set(NEVER_SCRIPTS)
    ids = {s: i + 1 for i, s in enumerate(allowed)}
    ids["Inherited"] = -1
    scripts = []
    for cp in sorted(script_of):
        s = script_of[cp]
        if s not in ids:
            continue
        if scripts and scripts[-1][1] == cp - 1 and scripts[-1][2] == s:
            scripts[-1][1] = cp
        else:
            scripts.append([cp, cp, s])
    # No avanzan en un ticket de ancho fijo: marcas que no ocupan espacio, caracteres de formato y las vocales y
    # consonantes finales del Hangul descompuesto (U+1160..U+11FF).
    zero = ranges(lambda cp, c: unicodedata.category(c) in ("Mn", "Me", "Cf") or 0x1160 <= cp <= 0x11FF)
    # Ocupan dos columnas: ancho East Asian «Wide» o «Fullwidth» (UAX #11).
    wide = ranges(lambda _cp, c: unicodedata.east_asian_width(c) in ("W", "F"))
    text = "\n\n".join((
        "// Generado por tools/gen_unicode_tables.py a partir de Unicode " + unicodedata.unidata_version + ". No editar a mano.",
        table("kLetterNumberMark", "Letras, números y marcas combinantes: categorías L*, N* y M*", letters),
        table("kVisibleLetterMark", "Letras y marcas que se ven: categorías L* y M* sin Default_Ignorable_Code_Point", visible),
        table("kDefaultIgnorable", "Default_Ignorable_Code_Point: no se ven", ignorable),
        "\n".join(["// Escrituras que admiten U+200C y U+200D (identificador: nombre en Scripts.txt):"] +
                  [f"//   {ids[s]:2d}: {s}" for s in allowed]),
        script_table("kJoinerScripts", "Script de esos caracteres; -1 = Inherited (toma la del carácter anterior)", scripts, ids),
        table("kZeroWidth", "Sin avance", zero),
        table("kWide", "Dos columnas", wide),
    )) + "\n"
    os.makedirs(os.path.dirname(OUT), exist_ok=True)
    with open(OUT, "w", encoding="utf-8", newline="\n") as f:
        f.write(text)
    print(f"{OUT}: Unicode {unicodedata.unidata_version}; L/N/M {len(letters)}, L/M visibles {len(visible)}, ignorables {len(ignorable)}, escrituras {len(allowed)} en {len(scripts)} rangos, sin avance {len(zero)}, anchos {len(wide)}")


if __name__ == "__main__":
    main()
