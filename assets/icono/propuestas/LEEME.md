# Propuestas de icono — Cafetería ITCH

Tres propuestas originales generadas con primitivas de Pillow usando la paleta oficial del programa (`#B91C1C`, `#991B1B`, `#FACC15`, blanco y grises slate), dibujadas por separado en 16, 20, 24, 32, 40, 48, 64, 128 y 256 px. Ver comparativa visual en `hoja-propuestas.png`.

- **Propuesta A (Taza con vapor):** taza blanca con plato y vapor amarillo sobre un escudo cuadrado redondeado rojo; a 16 px se lee al instante porque concentra solo tres bloques limpios en píxeles enteros (dos trazos de vapor, cuerpo con asa hueca y línea de plato) con alto contraste sobre rojo.
- **Propuesta B (Ticket y taza — ELEGIDA):** recibo de punto de venta blanco con cabecera amarilla y una taza amarilla superpuesta sobre un círculo rojo con aro blanco interior continuo; a 16 px se distingue sin manchas porque separa dos siluetas geométricas contrastantes (recibo blanco a la izquierda y taza amarilla con halo rojo profundo a la derecha). En T22b se ajustó el tamaño y posición de la taza y del asa para garantizar un aro blanco completo y al menos 1 px rojo de separación entre el asa y el aro en 32 px y superiores (verificado píxel a píxel por el script).
- **Propuesta C (Monograma CI):** iniciales geométricas «C» blanca e «I» amarilla estilizada como vaso con vapor dentro de un escudo slate oscuro con marco rojo; a 16 px mantiene lectura nítida gracias a trazos rectos de 2–3 px alineados a la cuadrícula y al marco rojo visible tanto en barras claras como oscuras.

## Artefactos finales (Propuesta B)

- `assets/icono/cafeteria.ico`: icono multi-tamaño (16, 20, 24, 32, 40, 48, 64, 128 y 256 px, cada tamaño con su dibujo propio).
- `assets/icono/cafeteria-256.png`: versión PNG de 256 × 256 px.

## Cómo regenerarlas

Desde la raíz del repositorio (`cafeteriaITCH`), ejecutar:

```powershell
python tools/gen_icono.py
```

Requiere únicamente Python 3 y Pillow (sin descargas externas). El script valida automáticamente la continuidad del aro blanco y el espacio rojo asa-aro de la propuesta B y produce salidas deterministas byte a byte.
