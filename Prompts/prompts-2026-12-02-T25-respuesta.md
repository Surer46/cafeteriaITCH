# T25: respuesta del orquestador a la duda del ejecutor

- **Duda (16:38):** el punto 5 pide que no quede `wxMessageDialog` en `src/frontend`, pero hay 7 más en 6 archivos que las partes 1 y 2 no nombran: `fiscal_settings_dialog`, `inventory_products_panel`, `inventory_promotions_panel` (2), `invoice_data_dialog`, `invoice_receiver_dialog` y `reports_panel`.
- **Decisión:** opción B. Esos archivos no los toca B27, así que entran en T25.

```text
Opcion B. Migra tambien esos 7 wxMessageDialog (fiscal_settings_dialog, inventory_products_panel, inventory_promotions_panel x2, invoice_data_dialog, invoice_receiver_dialog, reports_panel) con las mismas reglas del punto 2: mismo texto, mismas etiquetas de boton (Guardar, Reemplazar, Quitar...), mismo boton por omision (wxNO_DEFAULT = Cancelar/No por omision), mismo efecto de Escape y cerrar, y advertencia o pregunta segun el icono que tenian. Agregalos a la tabla de la entrega.

Pruebas extra en Release, ademas de las del prompt: test_t11_products_recipes.py, test_t13_promotions_combos.py, test_b22_taxes_invoice_data.py y test_t14_closeout_reports.py, y cualquier otra que abra esos dialogos (adaptala por texto y boton sin relajar nada). El grep final debe dejar solo main_app.cpp (2) y el comentario de confirm_action_dialog.hpp (1).

Lo demas sin cambio: misma lista de archivos prohibidos (B27 en paralelo), sin commits, gui-test.lock, --parallel 1, nada nuevo desde las 02:45, entrega en C:\Cafeteria_ITCH\entregas\entrega-2026-12-02-T25.md y resumen final de 6 lineas.
```
