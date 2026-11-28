# Respuesta del orquestador a la entrega T19b (2026-11-28)

Auditoría: `Auditorias/auditoria-2026-11-28-T19b.md`. Se pega en la misma conversación de Neon.

```text
Respuesta del orquestador a la entrega T19b: el diseno queda aprobado (choques 1 y 2, ingredientes, barra lateral), pero no se acepta todavia porque en mi verificacion (binarios recompilados desde el arbol actual, 125 %) fallan dos pruebas. CTest 26/26 y las otras 22 pruebas GUI pasan. No hagas commits.

1. tests/test_t4_numeric_keypad.py: codigo 1 en 3 de 3 corridas, aunque tu entrega dice 0. Linea 572, Release, Venta Tactil 1200x720: "Calculadora POS sin Limpiar: esperado '3', obtenido '31'". Con la cantidad en 1, tocar 3 en el teclado debe reemplazar el valor (regla de calculadora de T5-0); ahora lo agrega al final. En Caja (300.00 -> 500) si funciona, asi que es el campo de cantidad de Venta. Busca la causa en pos_panel.* (fila 3 nueva, cuadros -/+, apply_touch_height_budget que reestiliza y hace Layout, o el foco y la seleccion del campo al hacer clic) y corrigela en el codigo, no en la prueba. Si en tu maquina pasa, di exactamente con que binario y comando lo corriste.

2. tests/test_t7_updates.py: codigo 1. Linea 377, Tactil 1200x720: "Texto de 'Usuarios y cuentas' recortado: client_w=102 < text_w=143+pad". El cuadro de la subnavegacion de BackOffice parte la etiqueta en dos renglones y la prueba la mide como uno solo. Corrige assert_backoffice_subnav_fits igual que hiciste en test_t5 y test_t12: mide cada renglon, y en Tactil aplica la regla de cuadro con icono arriba (icono 18 + 4 + renglones + 2x6 <= alto; renglon mas ancho + 2x6 <= ancho). En Estandar la comprobacion actual queda igual. No quites la comprobacion: muevela.

3. Precision: en ui_helpers.cpp el "FromDIP(12) + 2" mezcla logicos con px; deja un comentario que diga que el 2 son px del borde nativo. Y la proxima vez, reducir iconos de 22 a 18 y de 18 a 16 es un cambio de diseno: reportalo como choque antes de hacerlo (esta vez queda aceptado).

Verificacion: builds build_release y build_debug; python -u tests/test_t4_numeric_keypad.py, test_t7_updates.py, test_fe08_fe09_visual_integration.py, test_t19_touch_tiles.py, test_t12_discounts_stock.py, test_t2_touch_targets.py y test_t16_fullscreen_layout.py, con el turno de C:\Cafeteria_ITCH\gui-test.lock. Reporta cada una con su codigo de salida en un anexo al final de ..\entregas\entrega-2026-11-28-T19b.md (seccion "Correccion 2026-11-28").
```
