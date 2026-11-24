# Auditoría T16f — Historial de cortes medido con datos

Ronda 16 — T16f (Gemini 4 Neon, Medium) — auditado el 2026-11-23

**T16f: aceptado a la primera** (`9b1c375`). Entrega en `entregas/entrega-2026-11-23-T16f.md` (18:22 a 18:31).

- **Cambio:** `tests/fullscreen_layout_lib.py` guarda las fechas de la siembra y, en `caja_historial`, escribe Desde = ayer y Hasta = hoy en lugar de pulsar «Esta semana». Si la lista sale vacía, la prueba falla con un mensaje claro: ya no se mide una pantalla vacía.
- **Resultado con datos:** con el corte seleccionado y sus 2 movimientos, `caja_historial` cumple en pantalla completa Estándar y Táctil sin barra vertical; `cash_shift_panel.*` no necesitó cambios. La corrección de T16e queda verificada.
- **Otras pruebas con fechas:** Reportes pulsa «Hoy» sobre ventas sembradas hoy (riesgo solo si la corrida cruza la medianoche); test_t14 no depende del día. Sin cambios.
- **Captura revisada:** `touch_10_caja_historial.png`, con el corte, el detalle de 7 líneas y los movimientos.
- **Verificación del orquestador:** incluida en la de T18 integrado (abajo).
