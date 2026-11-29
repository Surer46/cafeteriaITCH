# Auditoría B21b: correcciones tras B21 (2026-11-29)

- **Ejecutor:** Claude Code Terminal, rama `frontend/b21b` (`da074c5`).
- **Entrega:** `..\entregas\entrega-2026-11-29-B21b.md`.
- **Integración:** fusión `10de4fb` en `main`, sin conflictos.
- **Veredicto:** ACEPTADO.

## Lo pedido

1. **`test_b21` sin esperas fijas (cumplido).** Espera el mensaje, o el cierre de los diálogos y la fila en SQLite, hasta 10 s. Corrió tres veces seguidas en Release y Debug con medidas idénticas. Ninguna aserción relajada.
2. **Catálogo visual a 960x600 con promoción (cumplido).** La lista pasa en Táctil, solo con promoción, de 50 px (recortada) a 112 px. Apareció además un caso que no estaba previsto: Estándar con promoción y aviso, que estaba recortada en 83 px y queda en 148 px.
   - **Cómo se corrigió:**
     - `set_compact(compact, low)` usa un umbral de 500 lógicos que solo actúa con promoción y aviso a la vez.
     - Con poca altura, cualquier descuento o aviso oculta el conteo, y el subtotal ya no se muestra en modo compacto.
     - Venta y 1200x720 no cambian.
   - **Holgura:** queda en 0 px en Estándar con promoción y descuento manual. El botón «−» se ve entero, pero se recortan el margen inferior y el separador. Lo acepto: cumple la regla de una línea completa.

## Verificación del orquestador en `main` `10de4fb` (DPI 120, `--parallel 1`, turno con `gui-test.lock`)

- **Compilación:** `build_release` y `build_debug` terminaron en código 0, con 0 advertencias.
- **CTest:** 33/33 en Release. B21b solo toca la interfaz y pruebas GUI; el CTest de Debug lo corrió el ejecutor (33/33).
- **Pruebas GUI:** 7 en código 0: `b21`, `t18`, `t16`, `t19`, `t12`, `t13` e `i2`.

## Hallazgos que reportó el ejecutor

- **`test_t20_barcode_drawer.py` nunca corrió en Táctil (comprobado).**
  - En la línea 399 escribe `profile=touch` en `station_profile.cfg`, pero `theme.cpp:126` solo acepta `touch` o `standard`.
  - Por eso no quedó verificado el ajuste 3 de T20: que con el aviso de escaneo el carrito conserve 3 filas en 960x600 Táctil.
  - Además, la medida de filas supone 40 lógicos por fila sin medirlos.
  - Se corrige en T20b (Neon): `Prompts/prompts-2026-11-29-T20b.md`.
- **Encabezado más alto en Estándar.** Queda 17 px más alto después de cambiar de Táctil a Estándar. Causa sin investigar; queda anotado para un bloque de pulido.
