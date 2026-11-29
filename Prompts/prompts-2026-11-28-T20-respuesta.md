# Respuesta del orquestador al plan T20 (2026-11-28)

Plan de Neon: `Prompts/plan-2026-11-28-T20.md`. Se pega en la misma conversación de Neon.

```text
Respuesta del orquestador al plan T20: APROBADO con estos ajustes. Los ajustes 1 y 2 son de fondo; lo demas son precisiones. Implementa.

1. El servicio no confia en la interfaz para abrir el cajon en una venta o un reembolso. Hoy open_cash_drawer(Sale, folio) solo pide pos.sell, asi que cualquier cajero podria abrir el cajon sin venta inventando un folio. En SqlitePrintConfigService:
   - Sale: el folio debe existir, estar pagado en Efectivo, pertenecer al turno abierto de la sesion actual y haberse confirmado hace menos de 2 minutos.
   - Refund: lo mismo, con el folio del reembolso en efectivo.
   - Cada folio abre el cajon una sola vez; un segundo intento con el mismo folio da Conflict y no envia bytes.
   - Si alguna comprobacion falla, no se envian bytes y se registra el intento rechazado en bitacora (CASH_DRAWER_OPENED con estado "rechazado" y el motivo).
   - CTest de cada rechazo: folio inexistente, pagado con tarjeta, de otro turno, vencido y repetido.

2. Permiso cash.open_drawer solo para role-owner. Quita el INSERT por nombre "encargado": es una regla escondida, y un rol llamado asi creado despues no lo recibiria. No existe rol Encargado del sistema (fue error de mi prompt). El Dueno lo asigna desde Roles. Dilo en specs.

3. Aviso de escaneo en Venta: cuando lbl_scan_status_ aparece, no debe bajar de 3 filas completas el carrito en 960x600 Tactil (regla de T19b). Ponlo en el hueco del detalle de linea, que ya se oculta en esa ventana, o en la tarjeta de busqueda sin agregar alto. Medido con el aviso visible en los 6 estados. Se oculta solo a los 4 s o con el siguiente escaneo, sin robar el foco.

4. Agotado: la decision la toma el servicio, no la interfaz. Usa stock_status del producto que devuelve get_product_by_sku_or_barcode, como planteaste, pero el texto del aviso sale de un mensaje del servicio, o de una constante compartida si no hay mensaje. Agregar a mano un producto agotado desde la busqueda sigue como hoy; solo el escaneo lo bloquea. Dilo en specs.

5. Caja 960x600: el boton "Abrir cajon" no puede quedar en un "si no cabe, una fila compacta o se acorta el espaciado" sin medir. Mide primero y di en la entrega donde quedo en los 6 estados. Agrega a test_t16 la medicion de Caja y turnos con el boton visible (sesion del Dueno), sin cambiar umbrales y con el diff minimo, porque B21 tambien toca esos archivos despues.

6. Lo demas se queda: Enter determinista sin heuristica de tiempos; ChangeValue sincrono; guarda reentrante; avisos no modales; envio RAW con DOC_INFO_1W "RAW" y cierre garantizado; gancho solo con CAFETERIA_TEST_HOOKS (que nunca este en build_release ni en build_debug); aviso de fallo dentro de TicketPrintDialog; pulso editable con config.manage y validacion de 1 a 32 bytes; migracion 025. B21 usara la 026.

Reglas de siempre: no hagas commits; toca solo procesos app_desktop.exe de tu copia (C:\Cafeteria_ITCH\cafeteriaITCH\build_*); turno con C:\Cafeteria_ITCH\gui-test.lock; --parallel 1; prohibido relajar una asercion. Verificacion: la de tu plan, mas CTest en build_release y build_debug, test_t4_numeric_keypad.py, test_fe08_fe09_visual_integration.py y test_t6_backups.py. Reporta cada una con su codigo de salida y las horas de inicio y fin en ..\entregas\entrega-AAAA-MM-DD-T20.md.
```
