# Auditoría B22b: textos fiscales en cualquier escritura (2026-11-30)

- **Ejecutor:** Claude Code Terminal, rama `frontend/b22b`, con tres commits:
  - `185392e`: textos fiscales en cualquier escritura.
  - `c81f41e`: U+200C y U+200D solo entre letras.
  - `afcbf44`: los unificadores solo en las escrituras que los usan, y rechazo de los caracteres invisibles.
- **Entrega:** `..\entregas\entrega-2026-11-29-B22b.md`.
- **Prompts:**
  - `Prompts/prompts-2026-11-29-B22b.md`;
  - `Prompts/prompts-2026-11-29-B22b-respuesta.md`;
  - `Prompts/prompts-2026-11-30-B22b-respuesta2.md`.
- **Integración:** fusión `e4c756e` en `main`, sin conflictos.
- **Veredicto:** ACEPTADO.

## Revisión

1. **Identificador y textos fiscales.**
   - Se aceptan letras, números y marcas de cualquier escritura (Unicode L*, N* y M*), más los signos permitidos.
   - Se rechazan los controles y los separadores, y todo carácter `Default_Ignorable_Code_Point`.
   - Única excepción: U+200C y U+200D, entre dos letras o marcas de la misma escritura, y solo si esa escritura los usa.
   - Las tablas se generan con `tools/gen_unicode_tables.py` a partir de los archivos de Unicode 15.1.0 versionados en `tools/unicode/`, con su licencia. Son datos de texto y la compilación no usa la red.
2. **Ticket.**
   - Los caracteres anchos (chino, japonés y coreano) cuentan 2 columnas, y las marcas y los caracteres de formato, 0. El cálculo está en un solo lugar (`display_columns`).
   - Un renglón que no cabe al imprimirse sale con letra menor, nunca cortado.
   - Los golden de B18 quedan idénticos.
3. **Reporte «Impuestos».** Se midió en los 6 estados en `t16` sin cambiar la interfaz.
4. **«Impuesto y claves» desde Combos.** Se abre, se mide a 960x600 en Táctil y en Estándar, y guarda.
5. **Pruebas.**
   - Ninguna aserción existente se relajó.
   - La espera del aviso de guardado en `test_b22` ahora exige el nombre del archivo nuevo, así que es más estricta.

## Decisiones del orquestador sobre las preguntas finales

1. **Lista de 63 escrituras (se queda así).** Además de las 14 que nombré, la entrega incluye las de letra enlazada y las que tienen virama. El criterio sale de las propiedades de Unicode y no de un país.
2. **Marca heredada antes del unificador.** Toma la escritura de su letra. Es correcto: sin eso se rechazaría el persa.
3. **Ortografía mongola y variantes de emoji o de ideogramas.** Quedan como límite conocido, anotado en `docs/specs.md`. Lo mismo vale para la grafía antigua del malayalam con U+200D al final.
4. **Datos guardados antes con estos caracteres.** Se siguen mostrando, pero para volver a guardarlos hay que quitar el carácter. Lo acepto, porque el programa no ha llegado a ningún negocio.

## Verificación del orquestador en `main` `e4c756e` (DPI 120, `--parallel 1`, turno con `gui-test.lock`)

- **Compilación:** `build_release` y `build_debug` terminaron en código 0, con 0 advertencias.
- **CTest:** 38/38 en Release y 38/38 en Debug.
- **Pruebas GUI:** `test_b22_taxes_invoice_data` y `test_t16_fullscreen_layout` terminaron en código 0.
- **Por qué es una batería reducida:** era de madrugada y B22b solo toca validación, ticket y pruebas. La batería completa de 28 pruebas pasó sobre `c1a7a64`.
- **Capturas:** las de `qa_visual` se descartaron.

## Observaciones (no bloquean)

- No se probó teclear texto no latino ni los unificadores en los diálogos desde la GUI.
- No se probó la impresión física.
- `tools/unicode/` agrega unas 16 000 líneas de datos al repo, con la licencia de Unicode incluida.
