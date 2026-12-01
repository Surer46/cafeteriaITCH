# B25: respuesta al plan (aprobado con ajustes)

- **Ejecutor:** Claude Code Terminal (`CafeCH2`), Sonnet 5.5, esfuerzo medium, en modo caveman.
- **Plan revisado:** `C:\Cafeteria_ITCH\entregas\plan-2026-12-01-B25.md` (2026-12-01).
- **Decisión:** aprobado. Las cuatro recomendaciones del plan se aceptan porque mantienen la regla de B22 y el corte de cada turno en un solo modo.

```text
Plan de B25 APROBADO con estos ajustes. Modo caveman en mensajes y entrega. Crea frontend/b25 desde main (7d719fe o posterior) e implementa.

Respuestas:
1. Redondeo por linea, mitad arriba, sobre N ya con descuentos. Aprobado.
2. Descuento manual de monto fijo antes de impuesto. Aprobado; el dialogo muestra el total final con impuesto.
3. Cargo por tarjeta como monto final con su impuesto incluido, sin otro impuesto encima. Aprobado.
4. Rechazar el cambio de modo con turno abierto. Aprobado, con mensaje claro de que cierre el turno primero.

Ajustes:
a. Migracion 029: CHECK (price_tax_mode IN ('INCLUDED','ADDED')) tambien en sales, no solo en tax_settings; la fila unica de tax_settings la crea la migracion. Prueba 028 -> 029 con una base de B24 con ventas, turnos y reembolsos: mismos bytes en todas las salidas antes y despues.
b. Confirmacion del cambio de modo: el dialogo dice con un ejemplo con un precio real del catalogo cuanto pagara el cliente despues del cambio (por ejemplo "Cafe $35.00 -> $40.60 con IVA 16 %"), y que los precios no se ajustan solos.
c. Combos: usa la misma regla de impuesto del combo que ya existe desde B22 (no inventes una nueva); dilo en la entrega con el archivo y la funcion.
d. pos_panel.cpp: tocalo solo si es indispensable y solo etiquetas; avisame en la entrega con las lineas. Neon (T23) no lo edita.
e. Golden de 28 columnas tambien para el caso agregado con nombres largos y no latinos, no solo importes enteros.
f. Si el reloj aprieta, corta por las etapas del plan (1 a 5) y entrega verificado hasta donde llegues; nada sin probar dentro del commit.

Lo demas, como en tu plan y en el prompt de B25 (reglas de siempre, verificacion, entrega en C:\Cafeteria_ITCH\entregas\entrega-AAAA-MM-DD-B25.md).
```
