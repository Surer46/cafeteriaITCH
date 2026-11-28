# Auditoría T19b — 2026-11-28

Entrega: `..\entregas\entrega-2026-11-28-T19b.md` (Gemini 4 Neon, en `main`, sin commits).

## Veredicto

**No aceptado todavía.** El diseño está bien resuelto y sigue lo aprobado, pero dos pruebas GUI fallan en la verificación del orquestador. La entrega dice que `test_t4` pasó; aquí falla las 3 veces que se corrió.

## Verificación del orquestador (125 %, binarios recompilados desde el árbol actual)

- Builds `build_release` y `build_debug`: 0, sin advertencias.
- CTest: 26/26 en Release y en Debug.
- GUI con código 0: t17, t12, fe08, t19, t2, t1, f2b, f7, b19, i2, t18, t5, t16, f1, f2, t6, i1, t10, t11, t13, t14, t15.
- **`test_t4_numeric_keypad.py`: código 1, 3 de 3 corridas.** `test_t4_numeric_keypad.py:572`: «Calculadora POS sin Limpiar: esperado '3', obtenido '31'» en Release, Venta Táctil 1200x720. Con la cantidad en 1, tocar 3 en el teclado debe reemplazar el valor (regla de calculadora de T5-0) y ahora lo agrega al final. En Caja (300.00 → 500) sí funciona, así que el problema está en el campo de cantidad de Venta. Es probable que venga de la nueva fila 3 de la tarjeta de búsqueda o del cambio de los − y + a cuadros (por ejemplo, el clic ya no selecciona el texto, o el foco llega por otro camino).
- **`test_t7_updates.py`: código 1** (no estaba en la lista de T19b, pero es de la misma familia). `test_t7_updates.py:377`, «[Táctil 1200x720] Texto de 'Usuarios y cuentas' recortado: client_w=102 < text_w=143+pad». La prueba mide la etiqueta de la subnavegación de BackOffice como un solo renglón, pero el cuadro de T19 la parte en dos. La medición está desactualizada: falta medir cada renglón y aplicar la regla de cuadro con ícono arriba, como ya hacen t2, t5 y t12.

## Revisión del código contra lo aprobado

- Choque 1 (1A): aplicado tal cual en `test_fe08_fe09_visual_integration.py:368-389`. En Estándar no cambió nada.
- Choque 2: los − y + miden 64 en pantalla completa y en 1200x720, y 48 solo en 960x600 Táctil (`pos_panel.cpp`, `apply_touch_height_budget`). Se ven 3 filas completas y el umbral de `test_t19_touch_tiles.py:379` no cambió. Para ganar el espacio, en esa ventana se oculta `lbl_cart_line_detail_` (alto útil < 460 lógicos). Se acepta porque la cantidad y la nota siguen en la tabla. Queda anotado como decisión de diseño.
- Ingredientes: la columna Estado usa `stock_status` y muestra «Agotado». El nombre largo se ve completo en dos renglones, sin elipsis. El cambio de expectativa en `test_f7_ingredients_panel.py:728` es correcto: existencia 0 es «Agotado».
- Barra lateral: centrada con un espaciador elástico arriba solo en Táctil. En Estándar sigue con 14 fijos.
- **Cambio no pedido:** los íconos de los cuadros bajaron de 22 a 18 en la subnavegación y de 18 a 16 en la barra de Venta, y se quitó el espacio entre renglones en `ui::style_tile_button`. La tabla `TOP_ICON_TILE_LOGICAL_HEIGHTS` de `test_t2` se actualizó con las nuevas medidas, sin aflojar la regla. Se acepta, pero debió reportarse como choque.
- `ui_helpers.cpp:374` suma `FromDIP(12) + 2` (lógicos más píxeles). Funciona, pero conviene comentar que ese 2 es el borde nativo en px.
- Neon no corrió CTest (no le tocaba); lo corrió el orquestador.

## Lo que sigue

Neon corrige `test_t4` (en el código, no en la prueba) y la medición de `test_t7`, en la misma conversación, sin commits. Después, el orquestador vuelve a correr la batería completa y hace el commit.
