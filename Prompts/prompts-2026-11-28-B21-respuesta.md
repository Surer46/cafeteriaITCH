# Respuesta del orquestador al plan B21 (2026-11-28)

Plan de Claude Code Terminal, en el chat:
- `discount_cents` pasa a ser el total (promoción más manual) y `manual_discount_cents` es la parte incluida en él.
- Reparto proporcional con el residuo a la última línea.
- Verificación de credenciales extraída de login a una interfaz interna.
- «Descuento…» en «Más acciones» y en la fila de paginación del Catálogo.

Hizo tres preguntas. Se pega en la misma conversación. Implementa solo cuando el orquestador avise que T20 está integrado.

```text
Respuesta del orquestador al plan B21: APROBADO con estos ajustes. No crees la rama todavia: te aviso cuando T20 este integrado y entonces implementas desde ese main, con la siguiente migracion libre.

1. Bloqueo separado del inicio de sesion. Con el contador compartido, un cajero puede bloquear al Dueno tecleando mal 5 veces en el dialogo de autorizacion y dejarlo sin poder entrar. Usa la misma verificacion extraida de login (hash, senuelo y tiempo constante), pero con un contador propio de autorizaciones por cuenta autorizadora: 5 fallos desactivan esa cuenta como autorizadora 5 minutos, sin tocar su inicio de sesion. Cada fallo y cada bloqueo van a bitacora (SALE_MANUAL_DISCOUNT_AUTH_FAILED y SALE_MANUAL_DISCOUNT_AUTH_LOCKED) con el cajero, la cuenta intentada y la hora, nunca la contrasena. El mensaje al cajero no distingue entre usuario inexistente y contrasena incorrecta. CTest de las dos cosas: que el bloqueo de autorizacion no impide el login y que el bloqueo de login no se salta por esta via.

2. Pregunta 1, venta de $0.00 con tarjeta: aprobado. Sin cargo por tarjeta cuando el neto con descuento es $0.00. Dilo en specs y en el desglose del cobro, y agrega una CTest.

3. Pregunta 2, carrito que crece: se pide la autorizacion de nuevo, con esta regla:
   - Si el descuento lo autorizo otra cuenta (el cajero no tiene el permiso), cualquier cambio que suba el neto del carrito (agregar una linea o subir una cantidad) quita el descuento y muestra un aviso visible: "El descuento autorizado se quito porque cambio el pedido. Vuelve a aplicarlo." Bajar el neto (quitar una linea o bajar una cantidad) recalcula el porcentaje; un monto fijo mayor que el nuevo neto se rechaza al cobrar con tu mensaje.
   - Si lo aplico la propia sesion con el permiso (el Dueno), el porcentaje se recalcula sin pedir nada.
   - Bitacora SALE_MANUAL_DISCOUNT_REMOVED cuando se quita solo o a mano antes de cobrar.
   - Lo prueba la CTest y un paso de la prueba GUI con el cajero.

4. Pregunta 3: apruebo el boton en la fila de paginacion del Catalogo, medido en los 6 estados; si no cabe, baja la etiqueta "Pagina N" como propones y lo reportas. Apruebo la columna "Autorizado" condicional en Reportes, siempre que test_t16 mida Reportes con descuento manual en el rango (con la columna visible) y el CSV la lleve siempre al final.

5. Lo demas se queda como lo planteaste: el reparto con el residuo a la ultima linea con neto mayor que 0 y el sobrante a la anterior; revalidar al cobrar que quien autorizo siga activo y con permiso; el ticket identico byte a byte sin descuento manual; el corte con "(autorizado $X)"; la interfaz interna en include/app/services/ que solo recibe el servicio de carrito; test_f1 confirmado al correrlo.

Mismas reglas: --parallel 1, turno con C:\Cafeteria_ITCH\gui-test.lock, toca solo procesos de C:\Cafeteria_ITCH\Cafeteria_ITCH_backend\build_*, commit en frontend/b21 sin integrar y entrega en ..\entregas\entrega-AAAA-MM-DD-B21.md.
```
