# B22b: segunda respuesta, invisibles y unificadores (Claude Code Terminal)

```text
Respuesta del orquestador a tus 3 preguntas de B22b (c81f41e revisado, bien):

1. Si, limita U+200C y U+200D a escrituras que los usan: se aceptan solo si los dos vecinos son letra o marca de la MISMA escritura y esa escritura esta en una lista fija (arabe, siriaco, nko, mongol, devanagari, bengali, gurmukhi, gujarati, oriya, tamil, telugu, kannada, malayalam, cingales, y las que la tabla de Unicode marque igual; documenta la lista en el codigo). Para la escritura, usa la propiedad Script de Unicode generada en unicode_tables.inc con tools/gen_unicode_tables.py (si unicodedata no la trae, genera la tabla desde Scripts.txt versionado en tools/, sin descargar en la compilacion). Entre latinas, cirilicas, CJK, etc. se rechazan.
2. Si, rechaza en los textos fiscales todos los puntos de codigo Default_Ignorable_Code_Point de Unicode (incluye U+3164, U+FFA0, U+115F, U+1160, selectores de variacion U+FE00..U+FE0F y U+E0100..U+E01EF, U+034F, U+00AD, U+180B..U+180F, U+2060..U+206F), con la unica excepcion del punto 1. Igual que arriba: lista generada y versionada, no a mano.
3. Aceptado: la grafia antigua del malayalam con U+200D al final queda rechazada; se usa el chillu. Anotalo en docs/specs.md como limite conocido.

Commit nuevo en frontend/b22b (sin amend). Verificacion: CTest en build_be_release y build_be_debug y test_b22_taxes_invoice_data.py; t16 no hace falta si no cambia la interfaz. Agrega casos CTest: "AB‌C" rechazado, persa y devanagari siguen aceptados, U+3164/U+FE0F/U+034F/U+00AD sueltos rechazados. Actualiza la entrega con codigos de salida y horas.
```
