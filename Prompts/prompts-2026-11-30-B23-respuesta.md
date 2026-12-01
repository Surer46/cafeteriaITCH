# B23: respuesta al plan (Claude Code Terminal)

```text
Respuesta del orquestador al plan B23: APROBADO con estas respuestas. Antes de editar, guarda tu plan completo con estas respuestas incorporadas en C:\Cafeteria_ITCH\entregas\plan-2026-11-30-B23.md (lo reviso mientras implementas; si veo algo, te aviso) y luego implementa.

1. Productos existentes: si, en B23, como propones (cuarto archivo "Impuestos de productos", sku obligatorio, celda vacia = no cambiar, combos y dados de baja incluidos, vista previa antes -> despues y "Sin cambios", SKU inexistente o repetido en productos.csv del lote = error, PRODUCT_TAX_SET con antes y ahora). Medicion de la fila nueva: NO toques test_t16_fullscreen_layout.py ni tests/fullscreen_layout_lib.py (Neon los esta editando en T21). Mide la pantalla de importacion en los 6 estados desde test_b20_csv_import.py (puedes importar funciones de fullscreen_layout_lib sin modificarlo): ninguna fila tapada, sin barra horizontal, botones de al menos 48 logicos en Tactil. Al integrar, si conviene, lo paso a t16 yo.
2. Tasa: siempre las dos columnas. Si hay nombre sin tasa o tasa sin nombre, la fila es error. Es mas estricto y un archivo viejo nunca toma otra tasa en silencio.
3. Encabezado exacto de la plantilla en test_b20: aprobado, sigue siendo igualdad exacta; ninguna otra asercion cambia.

Lo demas como en tu plan y en el prompt de B23.
```
