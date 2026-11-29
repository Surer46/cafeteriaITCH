# Respuesta del orquestador al plan B22 (2026-11-29)

Plan de Claude Code Terminal en el chat:
- migración 027 aditiva;
- `ITaxService` e `IInvoiceDataService`;
- desglose con base = redondeo(T × 10000 / (10000 + tasa));
- reembolso por base acumulada;
- JSON `cafeteria.datos_factura` v1 y CSV de 29 columnas;
- botones con diálogos en Configuración, Productos y Combos, historial de tickets y Reportes.

El orquestador comprobó los números del ejemplo: 54.89 + 8.78, 18.52 + 1.48, 6.97 + 1.11, total $108.58, y el reembolso por piezas del café (27.44 + 4.39 y 27.45 + 4.39). Se pega en la misma conversación.

```text
Respuesta del orquestador al plan B22: APROBADO con estas respuestas y precisiones. Crea frontend/b22 desde el main actual (10de4fb o posterior) e implementa. La migracion es la 027.

Tus preguntas:
1. Boton "Datos fiscales e impuestos..." con dialogo en Configuracion: aprobado, medido en los 6 estados con t16 (pantalla y dialogo en 960x600). Si aparece barra, baja junto a "Guardar" como propones.
2. Emisor en cada venta: si, instantanea en cada venta. Las ventas sin emisor exportan con origen "configuracion_actual" (o "sin_datos" si no hay), como propones, y la vista previa lo dice.
3. Claves fiscales del cargo por tarjeta: si, opcionales, texto libre, con la misma validacion que las de producto (ya las tienes en payment_settings en tu tabla).
4. Rechazar desactivar un impuesto en uso: aprobado. El mensaje dice donde se usa (cuantos productos, categorias, combos y si es el del cargo). Editar la tasa de un impuesto en uso si se permite: afecta solo ventas futuras, va en bitacora TAX_UPDATED con antes y despues, y el dialogo lo advierte antes de guardar.
5. Reembolsos aparte: correcto, sin restarlos de importe, base ni impuesto. Agrega en ambos "totales" (por venta y general) neto_despues_reembolsos_centavos = importe - reembolsado, y su columna al final del CSV, para que una factura global no se lea mal.
6. Sin columna "incluido en el precio": correcto; anota como pendientes el impuesto agregado, el timbrado, los datos del cliente y las cancelaciones. Tambien la importacion CSV de impuesto y claves.

Precisiones:
a. Validacion del identificador: "letras" incluye letras con acento, la Ñ y la Ü (un RFC puede llevar Ñ y &). Sin reglas de un pais.
b. Tasa en texto: desde rate_bp sin redondear a entero (1050 sale "10.5 %", 1600 "16 %"), igual en ticket, corte, reportes y vista previa.
c. Venta con emisor y alguna linea sin impuesto (producto sin impuesto ni categoria con uno): el ticket agrega antes del total "Sin desglose: $x" y en datos para facturar la venta queda "parcial". Lineas al 0 %: si salen en el ticket como cualquier otra tasa.
d. Ticket a 32 y 42 columnas: la linea del impuesto con un nombre largo (20 caracteres) y tasa con decimales no corta el importe; CTest con ese caso. Sin datos fiscales, golden de B18 identicos byte a byte.
e. Corte y la columna condicional "Base" e "Impuesto" de Ventas por dia: medidos en t16 con impuestos sembrados (columnas visibles), como hiciste con "Autorizado".
f. Exportacion de un rango sin ventas: archivo valido con totales en cero y "ventas": []; rango mayor a 366 dias se rechaza con mensaje antes de generar.
g. Neon trabaja a la vez en T20b (tests/test_t20_barcode_drawer.py y quiza pos_panel). No toques esos archivos; si necesitas pos_panel, avisame antes.

Mismas reglas y verificacion del prompt de B22. Commit en frontend/b22 sin integrar y entrega en ..\entregas\entrega-AAAA-MM-DD-B22.md.
```
