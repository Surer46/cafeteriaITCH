# Prompts para pegar

## 1. T19b - pegar AHORA en AntiGravity con Claude Sonnet 5.5 (conversacion nueva). Antes: anota % de cuota y hora; al terminar, otra vez

```text
Bloque T19b: correcciones de T19 (auditoria Auditorias/auditoria-2026-11-24-T19.md). Eres el agente de frontend. Trabaja en <copia principal>, rama main (1ed3b5f o posterior, con T19 y B19 integrados). Lee AGENTS.md. No hagas commits. No compiles ni corras pruebas antes de editar. Anota la hora de inicio y la de fin en la entrega. Bloque corto, sin plan previo: implementa directo, pero si algo de abajo choca con un minimo de las pruebas, detente y reporta las medidas.

1. Cuatro pruebas GUI en rojo en main (la causa esta medida en la auditoria). Corrigelas sin relajar ninguna asercion:
   a) tests/test_t4_numeric_keypad.py y tests/test_t17_refunds_surcharge.py (linea 373) buscan "Editar cantidad" y "Más acciones" con el texto exacto; ahora los botones tactiles dicen "Editar\ncantidad" y "Más\nacciones". Normaliza con " ".join(t.split()) == etiqueta (igualdad exacta tras normalizar), como ya hace tests/gui_dpi.py. Busca en tests/ otros localizadores de botones de Venta, del catalogo o de la subnav con texto exacto o con "in t" que puedan fallar igual y corrigelos tambien; lista cuales en la entrega.
   b) tests/test_t12_discounts_stock.py (assert_controls_inside_no_overlap, linea 329) mide "Editar\ncantidad" como un solo renglon (tw=119 > cw=86). Para botones con varios renglones mide cada renglon por separado; para cuadros con icono arriba, el icono suma al alto, igual que la regla aprobada en tests/test_t2_touch_targets.py (TOP_ICON_TILE_LOGICAL_HEIGHTS). La comprobacion se mueve, no se quita.
   c) tests/test_fe08_fe09_visual_integration.py: retroceso real. En Tactil 1200x720 el campo de notas de Venta mide 358 px y el minimo es 350 logicos (438 px). Corrige pos_panel.* (por ejemplo, notas en su propia fila de la tarjeta de busqueda en Tactil), no la prueba. Comprueba despues que Venta en 960x600 Tactil sigue mostrando al menos 3 lineas completas del carrito y que Venta sigue terminada en test_t16_fullscreen_layout.py.

2. Barra lateral en Tactil (sidebar_panel.*): los 4 cuadros de seccion van centrados en vertical en la columna (decision del usuario 2026-11-24); hoy quedan arriba y el resto de la columna queda vacio. Mismo tamano de cuadro y misma separacion entre ellos. En Estandar nada cambia.

3. Venta en Tactil (pos_panel.*): los botones "−" y "+" de cantidad de la tarjeta de busqueda pasan al cuadro de ui::style_tile_button (al menos 64 logicos de lado), como pedia el punto 3b de T19. Quita el "touch ? 18 : 18" redundante de pos_panel.cpp:176.

4. Ingredientes (inventory_ingredients_panel.*):
   a) La columna Estado solo distingue "Poco inventario" y "Suficiente" (linea 547): un ingrediente con stock_status "OUT" debe decir "Agotado", como Existencias y la lista de compras. Usa stock_status del servicio; la interfaz no recalcula. Incluye "Agotado" en la medicion del ancho de la columna (linea 733).
   b) En Tactil 960x600, con los datos de tests/test_b19_shopping_list.py, la lista mostraba "Leche ..." (nombre cortado en la columna Nombre) y el campo Nombre del formulario se veia cortado ("Fruta T1"). Comprueba si siguen despues de T19, que dio mas ancho. Si siguen, corrigelos con el reparto de columnas y del formulario medido (relleno de 16, ningun texto a menos de 6 de un borde, sin reducir margenes). Guardar sigue visible (test_f7).

Reglas de siempre: FromDIP una sola vez; tests/gui_dpi.py; minimos tactiles de T1/T2; destruccion segura de T6d; prohibido relajar una asercion; compila con --parallel 1; turno con C:\Cafeteria_ITCH\gui-test.lock antes de cada prueba GUI (comprueba que no exista y que no haya app_desktop.exe ni ctest.exe en tasklist; crealo con tu nombre y la hora y borralo al terminar, tambien si falla); no instales nada, no accedas a la red, no cambies el escalado.

Verificacion (en Release y Debug cuando la prueba lo permita): builds build_release y build_debug; python -u tests/test_t4_numeric_keypad.py, test_t17_refunds_surcharge.py, test_t12_discounts_stock.py, test_fe08_fe09_visual_integration.py, test_t16_fullscreen_layout.py, test_t19_touch_tiles.py, test_t2_touch_targets.py, test_t1_touch_profile.py, test_f2b_subnav.py, test_f7_ingredients_panel.py, test_b19_shopping_list.py, test_i2_integration.py, test_t18_visual_catalog.py, test_t5_fullscreen.py y capture_visual_qa.py. Reporta cada una con su codigo de salida; no omitas ninguna. Describe touch_01_venta.png e Ingredientes Tactil 960x600 con medidas en px. Entrega corta en ..\entregas\entrega-AAAA-MM-DD-T19b.md con archivos, comandos y codigos, hora de inicio y de fin, y cuantas compilaciones y corridas de prueba hiciste.
```
