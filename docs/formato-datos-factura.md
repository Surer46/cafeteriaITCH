# Datos para facturar: formato de los archivos (versión 1)

El programa **no factura ni envía nada**: genera un archivo con los datos de una venta, o de un rango de fechas para una factura global, que el negocio usa en el servicio de facturación que elija.

Se obtiene desde **Historial de tickets > «Datos para facturar»** (una venta) y desde **Reportes > «Datos para facturar»** (rango Desde / Hasta, máximo 366 días). Permisos: una venta, `pos.reprint` o `reports.view`; un rango, `reports.view`. Cada exportación queda en la bitácora (`INVOICE_DATA_EXPORTED`) con la venta o el rango y solo el nombre del archivo.

## Reglas comunes

- Los precios tienen el impuesto incluido. Para cada concepto: `base = redondeo mitad arriba(importe × 10000 / (10000 + tasa))` e `impuesto = importe − base`, así que `base + impuesto = importe` siempre. El redondeo es **por concepto**: la suma puede diferir en centavos de calcular el impuesto sobre el total.
- `importe` es lo pagado por el concepto: ya con promociones y el descuento autorizado repartido.
- El cargo por pago con tarjeta es un concepto aparte (`cargo_tarjeta`) y no se devuelve en los reembolsos.
- Todo sale de lo guardado en cada venta: cambiar impuestos, claves o datos fiscales después no altera ventas pasadas.
- **Los reembolsos van aparte**: no se restan del importe, la base ni el impuesto. `neto_despues_reembolsos = importe − reembolsado`.
- Un concepto sin impuesto asignado (o de una venta anterior a esta función) no tiene desglose. No se inventa ningún impuesto.

### Desglose de una venta

| valor | significado |
|---|---|
| `completo` | todos los conceptos tienen impuesto |
| `parcial` | solo algunos |
| `sin_desglose` | ninguno |

### Origen del emisor

| valor | significado |
|---|---|
| `venta` | los datos que se guardaron al cobrar |
| `configuracion_actual` | la venta no guardó emisor: son los datos de Configuración al exportar |
| `sin_datos` | no hay datos fiscales |
| `varios` | solo en el encabezado de un rango: las ventas tienen emisores distintos; cada venta trae el suyo |

## JSON

UTF-8 sin BOM. Importes en **centavos enteros** y tasas en **puntos base** (1 % = 100). `generado` y las fechas usan la hora local `AAAA-MM-DD HH:MM:SS`.

```json
{
  "esquema": "cafeteria.datos_factura",
  "version": 1,
  "generado": "2026-05-10 12:00:00",
  "alcance": {"tipo": "venta", "folio": "V-C1-00001", "desde": "", "hasta": ""},
  "emisor": {"origen": "venta", "identificador_nombre": "RFC", "identificador": "XAXX010101000",
             "razon_social": "", "regimen": "", "direccion": "", "codigo_postal": ""},
  "ventas": [
    {"folio": "V-C1-00001", "fecha": "2026-05-10 09:00:00", "forma_pago": "TARJETA", "desglose": "completo",
     "emisor": {"origen": "venta", "identificador_nombre": "RFC", "identificador": "XAXX010101000",
                "razon_social": "", "regimen": "", "direccion": "", "codigo_postal": ""},
     "conceptos": [
       {"tipo": "producto", "descripcion": "Café", "clave_producto": "", "clave_unidad": "", "cantidad": 2,
        "precio_unitario_centavos": 3500, "bruto_centavos": 7000, "descuento_centavos": 633, "importe_centavos": 6367,
        "impuesto": {"nombre": "IVA", "tasa_pb": 1600, "base_centavos": 5489, "importe_centavos": 878},
        "reembolsado": {"cantidad": 1, "importe_centavos": 3183, "base_centavos": 2744, "impuesto_centavos": 439}}
     ],
     "totales": {"importe_centavos": 6367, "base_centavos": 5489, "impuesto_centavos": 878, "sin_desglose_centavos": 0,
                 "reembolsado_centavos": 3183, "neto_despues_reembolsos_centavos": 3184}}
  ],
  "totales": {"importe_centavos": 6367, "base_centavos": 5489, "impuesto_centavos": 878, "sin_desglose_centavos": 0,
              "reembolsado_centavos": 3183, "neto_despues_reembolsos_centavos": 3184,
    "impuestos": [{"nombre": "IVA", "tasa_pb": 1600, "base_centavos": 5489, "importe_centavos": 878}]}
}
```

- `alcance.tipo`: `venta` (con `folio`) o `rango` (con `desde` y `hasta`, `AAAA-MM-DD`, inclusivos).
- `forma_pago`: `EFECTIVO`, `TARJETA` o `TRANSFERENCIA` (la declarada).
- `conceptos[].tipo`: `producto` o `cargo_tarjeta`. `impuesto` es `null` sin desglose.
- `totales.impuestos`: suma por (nombre, tasa), de la tasa mayor a la menor.
- En todos los `totales`: `importe = base + impuesto + sin_desglose`.
- Un rango sin ventas produce un archivo válido con `"ventas": []` y los totales en cero.

Los campos nuevos de versiones futuras se añadirán sin cambiar el significado de estos; un cambio incompatible subirá `version`.

### Datos del cliente (receptor)

Opcionales y por venta: se capturan en **Historial de tickets > «Datos para facturar» > «Datos del cliente...»**. Sin ellos la venta se factura como público en general y los archivos no cambian. Cuando una venta los tiene, su elemento de `ventas` lleva, después de `emisor`, el objeto `receptor` con todas sus claves (vacías si no se capturaron). En un rango, cada venta lleva el suyo; no hay `receptor` en el encabezado. Es un campo nuevo y opcional: la versión sigue siendo 1.

```json
    {"folio": "V-C1-00001", "fecha": "2026-05-10 09:00:00", "forma_pago": "TARJETA", "desglose": "completo",
     "emisor": {"origen": "venta", "identificador_nombre": "RFC", "identificador": "XAXX010101000",
                "razon_social": "Cafetería de Prueba", "regimen": "", "direccion": "", "codigo_postal": ""},
     "receptor": {"identificador_nombre": "RFC", "identificador": "PEPJ800101AB1", "razon_social": "Comercial \"La Peña\", S.A.",
                  "regimen": "601 General", "codigo_postal": "01234", "uso": "Gastos en general", "correo": "facturas@ejemplo.com"},
     "conceptos": [ ... ],
     "totales": { ... }}
```

| clave | contenido | límite (caracteres) |
|---|---|---|
| `identificador_nombre` | nombre del identificador (RFC, NIF, CUIT...) | 2–20, obligatorio |
| `identificador` | su valor | 3–30, obligatorio |
| `razon_social` | nombre o razón social | 1–150, obligatorio |
| `regimen` | régimen o categoría fiscal | hasta 100 |
| `codigo_postal` | | hasta 12 |
| `uso` | uso o motivo de la factura | hasta 100 |
| `correo` | | hasta 254 |

## CSV

UTF-8 con BOM, separador coma, fin de línea CRLF, comillas según RFC 4180. Los textos que empiezan con `=`, `+`, `-`, `@`, tabulador o retorno llevan un apóstrofo delante para que la hoja de cálculo no los ejecute. Importes con dos decimales y punto; la tasa en la columna «Tasa (%)» sin el signo (`16`, `8.25`).

Columnas, en este orden:

`Tipo de fila, Folio, Fecha, Forma de pago, Nombre del identificador, Identificador, Razón social, Régimen, Dirección, Código postal, Origen del emisor, Tipo de concepto, Descripción, Clave de producto, Clave de unidad, Cantidad, Precio unitario, Importe bruto, Descuento, Importe, Impuesto, Tasa (%), Base, Importe del impuesto, Desglose, Piezas reembolsadas, Importe reembolsado, Base reembolsada, Impuesto reembolsado, Neto después de reembolsos`

Si **alguna venta del archivo** tiene datos del cliente, se añaden al final, en este orden, `Receptor: nombre del identificador, Receptor: identificador, Receptor: razón social, Receptor: régimen, Receptor: código postal, Receptor: uso, Receptor: correo`. Se repiten en las filas `concepto` y `total_venta` de esa venta y van vacías en las demás ventas y en `total_general`. Si ninguna venta los tiene, esas columnas no existen. Ejemplo de una fila `concepto` con receptor:

```
concepto,V-C1-00001,2026-05-10 09:00:00,Tarjeta,RFC,XAXX010101000,Cafetería de Prueba,,,,venta,producto,Café,90101501,H87,2,35.00,70.00,0.00,70.00,IVA,16,60.34,9.66,completo,0,0.00,0.00,0.00,70.00,RFC,PEPJ800101AB1,"Comercial ""La Peña"", S.A.",601 General,01234,Gastos en general,facturas@ejemplo.com
```

| Tipo de fila | contenido |
|---|---|
| `concepto` | un concepto de una venta |
| `total_venta` | totales de esa venta (después de sus conceptos) |
| `total_general` | totales del archivo (última fila) |

En las filas de total, «Base» e «Importe del impuesto» solo suman los conceptos con desglose; el importe sin desglose es `Importe − Base − Importe del impuesto`.

## Comprobante impreso

Desde una venta, «Imprimir» saca en la impresora térmica un comprobante «DATOS PARA FACTURAR» (55 u 80 mm) con folio, fecha, emisor, el bloque «Cliente» si la venta tiene datos del cliente, conceptos con sus claves, base e impuesto por concepto, totales y reembolsos. **No es una factura.** Un rango no se imprime.

## Datos personales

El cliente puede ser una persona física, así que:

- Solo se guarda lo que alguien capture, una vez por venta. Corregirlo reemplaza lo anterior; no hay historial. La venta y sus datos fiscales no cambian.
- Capturar, corregir y ver los de una venta: `pos.reprint` o `reports.view`. Verlos en un rango y **borrarlos**: `reports.view` (por omisión, solo el Dueño).
- La bitácora registra `INVOICE_RECEIVER_SET` e `INVOICE_RECEIVER_DELETED` con la venta y quién, **sin los datos**.
- Al corregir o borrar, el valor anterior se sobrescribe en la base en uso y se vacía su registro de escritura (WAL).
- **Límites:** los respaldos ya hechos (locales, segundo destino y servidor de respaldos) y los archivos ya exportados o impresos conservan el dato. Si en el momento de borrar o corregir hay otra lectura activa, el registro de escritura no se vacía en ese momento: el dato ya está reemplazado en la base, pero puede quedar en ese archivo hasta el siguiente vaciado. Restaurar un respaldo anterior devuelve los datos que tuviera.
