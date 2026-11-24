# Respuesta del orquestador al plan T19 (2026-11-24)

Plan de Neon en `Prompts/plan-2026-11-23-T19-neon.md`: componente `style_tile_button` en ui_helpers, barra Táctil de 108 lógicos con cuadros de 84, subnav de 72 con íconos del juego actual, botones de pago con `initial_method` en `run_checkout` y `CheckoutDialog`, propuesta de quitar «Cobrar» en Táctil, barra de acciones con − y +, pendientes de T18 y reloj en el encabezado. Se aprueba con ajustes; el de fondo es conservar «Cobrar».

```text
Respuesta del orquestador al plan T19: APROBADO con estos ajustes. El 1 es de fondo; lo demas son precisiones. Implementa.

1. "Cobrar" se queda en Tactil (opcion B), en Venta y en el Catalogo visual, con el mismo CartSummaryCard: "Cobrar" en cuadro a lo ancho y debajo la fila de Efectivo, Tarjeta y Transferencia. Motivos: Cobrar abre el cobro con el metodo por omision y se puede cambiar dentro del dialogo (es el camino general); 12 pruebas GUI lo buscan por su texto (i2, t12, t13, t14, t15, t17, t18, fe08, capture_visual_qa...) y cambiarlas a "Efectivo" altera lo que prueban; y Venta y Catalogo deben verse iguales para el cajero. Mide que en 960x600 Tactil del Catalogo con 8 lineas Cobrar y Cancelar pedido siguen visibles (lo exige test_t18) ajustando el reparto de la lista de lineas, no los minimos.

2. Nombres del enum: PaymentMethod::Efectivo, ::Tarjeta y ::Transferencia (sale_service.hpp:15), no Cash, Card ni Transfer. Con initial_method el dialogo abre con ese metodo elegido, la vista previa ya muestra el cargo si es Tarjeta, el foco va al campo de recibido si es Efectivo, y el metodo sigue cambiable. La clave de idempotencia sigue creandose al abrir el cobro, como hoy.

3. Nada de clamp que corte. std::clamp(medido, 88, 112) acortaria la barra si la etiqueta medida pasa de 112 y cortaria el texto. Si el ancho medido supera 112, NO lo recortes: detente y reporta la medida. Lo mismo en los cuadros de subnav y de acciones: el tamano sale de la medida (GetTextExtent de cada renglon con la fuente real), nunca de las estimaciones del plan (~74, ~692). Di las medidas reales en la entrega.

4. test_t2_touch_targets: aprobado no sumar el icono al ancho en botones con icono arriba (wxTOP), pero en ese caso sumalo al alto: comprueba alto_icono + separacion + renglones + 2x6 <= alto del boton y ancho del renglon mas largo + 2x6 <= ancho. La comprobacion se mueve, no se quita.

5. Barra de acciones de Venta en 960x600 Tactil: si no cabe en una fila, puede envolverse en dos conservando el orden (izquierda a derecha, arriba a abajo). Reporta cuantas lineas del carrito se ven completas en 960x600 Tactil antes y despues; si quedan menos de 3, detente y reporta. Venta sigue terminada en test_t16 sin cambiar umbrales.

6. Roles: no cambies roles_panel.* por adelantado (tu seccion 7 propone poner la fila de edicion en una linea). Mide primero con la barra nueva. Lo mas probable es que gane por el ancho extra. Si baja de 7 interruptores en pantalla completa o de 2 filas en 1200x720 Tactil, detente y reporta las medidas, como dice el prompt.

7. Encabezado: el reloj no puede cambiar el alto del encabezado (asi Estandar queda identico en medidas.txt salvo el texto nuevo). El wxTimer se programa al siguiente cambio de minuto y despues cada 60 s, para que la hora no vaya atrasada hasta 59 s; se detiene en el destructor y el evento se protege con la bandera de vida (T6d). La decision entre fecha completa o solo hora se toma con el ancho medido en cada wxEVT_SIZE, sin cortar ni solapar.

8. Iconos: aprobados los del juego actual (assets/icons). Se repiten entre secciones pero no dentro de una misma subnav, y eso basta por ahora. No descargues iconos nuevos.

9. Agregar deshabilitado: la prueba (test_t19_touch_tiles.py) lee el color del fondo del boton con GetPixel en un punto sin texto y comprueba que es el gris de ColorBorderSubtle (no rojo), en Estandar y Tactil, y que al volver a haber existencia recupera el estilo normal.

10. Archivos en comun con B19: Claude Code Terminal toca main_window.cpp solo para pasar print_config_service a los constructores de Existencias e Ingredientes. Tu cambio en main_window.cpp se limita al icono de cada SubnavItem. No toques ticket_print_dialog.* (B19 lo cambia). checkout_dialog.* si puedes tocarlo.

11. Estandar identico: compara las filas Estandar de qa_visual/fullscreen/medidas.txt antes y despues y pega la diferencia en la entrega (debe ser vacia salvo lo que mueva el reloj, si mueve algo).

Lo demas del plan se queda: style_tile_button con TileTone en ui_helpers, barra de 4 cuadros con etiquetas de dos renglones, subnav de 72 con flechas si no cabe, − y + en las lineas del catalogo, pantalla 18 catalogo_visual terminada con 3 lineas, y localizadores normalizados con " ".join(t.split()) == etiqueta (igualdad exacta despues de normalizar). Mismas reglas: FromDIP una sola vez, relleno de 16 y ningun texto a menos de 6 de un borde, turno con C:\Cafeteria_ITCH\gui-test.lock antes de cada prueba GUI, --parallel 1, sin commits y entrega en ..\entregas\entrega-AAAA-MM-DD-T19.md. Agrega a la verificacion test_i1_integration.py, test_t13_promotions_combos.py, test_t14_closeout_reports.py y test_t15_printer_missing.py (usan Cobrar y la barra).
```
