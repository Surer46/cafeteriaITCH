# Prompts para pegar

## 1. T19b - pegar AHORA en AntiGravity con Claude Sonnet 5.5 (conversacion nueva). Antes: anota % de cuota y hora; al terminar, otra vez

```text
Bloque T19b: correcciones de T19 (auditoria Auditorias/auditoria-2026-11-24-T19.md). Eres el agente de frontend. Trabaja en <copia principal>, rama main (1ed3b5f o posterior, con T19 y B19 integrados). Lee AGENTS.md. No hagas commits. No compiles ni corras pruebas antes de editar. Anota la hora de inicio y la de fin en la entrega. Bloque corto, sin plan previo: implementa directo, pero si algo de abajo choca con un minimo de las pruebas, detente y reporta las medidas.

1. Cuatro pruebas GUI en rojo en main (la causa esta medida en la auditoria). Corrigelas sin relajar ninguna asercion:
   a) tests/test_t4_numeric_keypad.py y tests/test_t17_refunds_surcharge.py (linea 373) buscan "Editar cantidad" y "Más acciones" con el texto exacto; ahora los botones tactiles dicen "Editar\ncantidad" y "Más\nacciones". Normaliza con " ".join(t.split()) == etiqueta (igualdad exacta tras normalizar), como ya hace tests/gui_dpi.py. Busca en tests/ otros localizadores de botones de Venta, del catalogo o de la subnav con texto exacto o con "in t" que puedan fallar igual y corrigelos tambien; lista cuales en la entrega.
   b) tests/test_t12_discounts_stock.py (assert_controls_inside_no_overlap, linea 329) mide "Editar\ncantidad" como un solo renglon (tw=119 > cw=86). Para botones con varios renglones mide cada renglon por separado; para cuadros con icono arriba, el icono suma al alto, igual que la regla aprobada en tests/test_t2_touch_targets.py (TOP_ICON_TILE_LOGICAL_HEIGHTS). La comprobacion se mueve, no se quita.
   c) tests/test_fe08_fe09_visual_integration.py: retroceso real. En Tactil 1200x720 el campo de notas de Venta mide 358 px y el minimo es 350 logicos (438 px). Corrige pos_panel.* (por ejemplo, notas en su propia fila de la tarjeta de busqueda en Tactil), no la prueba. Comprueba despues que Venta en 960x600 Tactil sigue mostrando al menos 3 lineas completas del carrito y que Venta sigue terminada en test_t16_fullscreen_layout.py.

2. Barra lateral en Tactil (sidebar_panel.*): los 4 cuadros de seccion van centrados en vertical en la columna (decision del usuario 2026-11-24); hoy quedan arriba y el resto de la columna queda vacio. Mismo tamano de cuadro y misma separacion entre ellos. En Estandar nada cambia.

3. Venta en Tactil (pos_panel.*): los botones "−" y "+" de cantidad de la tarjeta de busqueda pasan al cuadro de ui::style_tile_button (al menos 64 logicos de lado), como pedia el punto 3b de T19. Quita el "touch ? 18 : 18" redundante de pos_panel.cpp:176.

4. Ingredientes (inventory_ingredients_panel.*):
   a) La columna Estado solo distingue "Poco inventario" y "Suficiente" (linea 547): un ingrediente con stock_status "OUT" debe decir "Agotado", como Existencias y la lista de compras. Usa stock_status del servicio; la interfaz no recalcula. Incluye "Agotado" en la medicion del ancho de la columna (linea 733).
   b) En Tactil 960x600, con los datos de tests/test_b19_shopping_list.py, la lista mostraba "Leche ..." (nombre cortado en la columna Nombre) y el campo Nombre del formulario se veia cortado ("Fruta T1"). Comprueba si siguen despues de T19, que dio mas ancho. Si siguen, corrigelos con el reparto de columnas y del formulario medido (relleno de 16, ningun texto a menos de 6 de un borde, sin reducir margenes). Guardar sigue visible (test_f7).

Reglas de siempre: FromDIP una sola vez; tests/gui_dpi.py; minimos tactiles de T1/T2; destruccion segura de T6d; prohibido relajar una asercion; compila con --parallel 1; turno con C:\Cafeteria_ITCH\gui-test.lock antes de cada prueba GUI (comprueba que no exista y que no haya app_desktop.exe ni ctest.exe en tasklist; crealo con tu nombre y la hora y borralo al terminar, tambien si falla); no instales nada, no accedas a la red, no cambies el escalado.

Verificacion (en Release y Debug cuando la prueba lo permita): builds build_release y build_debug; python -u tests/test_t4_numeric_keypad.py, test_t17_refunds_surcharge.py, test_t12_discounts_stock.py, test_fe08_fe09_visual_integration.py, test_t16_fullscreen_layout.py, test_t19_touch_tiles.py, test_t2_touch_targets.py, test_t1_touch_profile.py, test_f2b_subnav.py, test_f7_ingredients_panel.py, test_b19_shopping_list.py, test_i2_integration.py, test_t18_visual_catalog.py, test_t5_fullscreen.py y capture_visual_qa.py. Reporta cada una con su codigo de salida; no omitas ninguna. Describe touch_01_venta.png e Ingredientes Tactil 960x600 con medidas en px. Entrega corta en ..\entregas\entrega-AAAA-MM-DD-T19b.md con archivos, comandos y codigos, hora de inicio y de fin, y cuantas compilaciones y corridas de prueba hiciste.
```

## 2. B20 - pegar AHORA en Claude Code Terminal (misma conversacion), en paralelo con T19b: importacion CSV (plan primero)

```text
Bloque B20: importacion de productos, ingredientes y recetas desde CSV (decision del usuario, docs/specs.md seccion 9 pregunta 6: el programa debe servir a otros negocios). Trabaja en <worktree del backend>, rama nueva frontend/b20 creada desde main actual (2b5c133 o posterior, con T19 y B19 integrados). Lee AGENTS.md y docs/coordinacion-agentes.md. En paralelo, Sonnet hace T19b en main: NO toques sidebar_panel.*, pos_panel.*, inventory_ingredients_panel.* ni las pruebas test_t4, test_t12, test_t17, test_fe08, test_t2, test_f7. PLAN PRIMERO: no edites nada hasta que el orquestador responda tu plan.

Que debe hacer:
1. Tres plantillas CSV con encabezados fijos en espanol:
   - productos: sku, nombre, categoria, precio, codigo_barras (opcional), tipo (directo o preparado), activo (si/no, por omision si).
   - ingredientes: nombre, medida (peso, volumen o pieza), minimo (con unidad, por ejemplo "500 g"), existencia_inicial (opcional, con unidad) y costo_total_inicial (opcional, obligatorio si hay existencia inicial).
   - recetas: sku_producto, ingrediente, cantidad (con unidad, por ejemplo "250 g", "1.5 L", "2 pz").
   Lectura: UTF-8 con o sin BOM, separador coma o punto y coma (Excel en espanol suele guardar con punto y coma; detectalo por el encabezado), comillas segun RFC 4180, fin de linea CRLF o LF. Limite: 5 MB y 5000 filas por archivo, con mensaje claro si se pasa.
2. Conversion sin float ni double: precios con Money::try_parse (acepta "$" opcional y hasta 2 decimales); cantidades con una funcion de dominio nueva parse_quantity (inversa de format_quantity de B19, en src/domain, sin wxWidgets) que acepta mg, g, kg, ml, L, pz con coma o punto decimal y rechaza unidades de otra dimension, negativos y desbordamientos. Pruebas de ida y vuelta parse_quantity(format_quantity(x)) en CTest.
3. Servicio (contrato en include/app/contracts/, SQLite y mock): validar un archivo y devolver una vista previa fila por fila (numero de fila, estado y motivo en espanol), sin escribir nada; e importar todo o nada en una sola transaccion. En esta version solo se crean registros nuevos: un SKU, codigo de barras o nombre de ingrediente que ya existe, o repetido dentro del archivo, es error de esa fila. Una receta exige que el producto y el ingrediente existan en la base o en el mismo lote; un producto "preparado" sin receta es error. La existencia inicial entra como un movimiento de reabastecimiento "Inventario inicial (importacion)" con su costo, para que la valuacion de promedio movil sea correcta. Antes de importar se crea un respaldo consistente con el servicio de respaldos existente; si el respaldo falla, no se importa. Bitacora DATA_IMPORTED con el tipo, las cuentas creadas y solo el nombre del archivo. Permisos: los mismos que crear a mano (inventory.manage_products para productos, ingredientes y recetas, mas inventory.adjust si hay existencia inicial), comprobados en el servicio.
4. Interfaz: subseccion "Importar datos" en BackOffice (visible con inventory.manage_products). Elegir el tipo, un campo de ruta con "Examinar..." (el campo permite que la prueba escriba la ruta), "Validar", la vista previa en una lista con las filas con error marcadas, e "Importar" habilitado solo si no hay errores. Boton "Guardar plantilla" por tipo (escribe a un temporal y renombra; nunca sobrescribe sin preguntar). Criterios visuales de siempre en los 6 estados: relleno de 16, ningun texto a menos de 6 de un borde, sin barra horizontal ni texto cortado, minimos tactiles, FromDIP una sola vez, destruccion segura de T6d. Agregala como pantalla terminada a tests/test_t16_fullscreen_layout.py y tests/fullscreen_layout_lib.py solo si en el plan propones como, sin cambiar umbrales.
5. Pruebas: CTest (separadores, BOM, comillas con comas y saltos de linea, encabezado incorrecto, limites, cada regla de rechazo, todo o nada ante un error a mitad, respaldo previo, permisos, bitacora, existencia inicial con costo y valuacion, parse_quantity). GUI tests/test_b20_csv_import.py (ejecutable real, SQLite aislado, CAFETERIA_UPDATE_CHECK=0, tests/gui_dpi.py, Estandar y Tactil): plantilla, archivo con errores que no importa nada, archivo valido que crea productos vendibles (agrega uno al carrito en Venta) y un archivo con punto y coma.

El plan (corto, en el chat): contrato elegido, formato exacto de cada plantilla con un ejemplo, como detectas el separador, reglas de rechazo, como encaja con el respaldo y la valuacion, disposicion de la pantalla en los 6 estados y lista exacta de archivos. Preguntas solo si algo no se deduce.

Reglas de siempre: solo contratos de include/app/contracts/ desde la interfaz; prohibido relajar una asercion; compila con --parallel 1; turno con C:\Cafeteria_ITCH\gui-test.lock antes de cada prueba GUI o CTest; no instales nada, no accedas a la red, no cambies el escalado.

Verificacion despues de implementar: builds Release y Debug (build_* y build_be_*), CTest en build_be_release y build_be_debug, python -u tests/test_b20_csv_import.py, test_t16_fullscreen_layout.py, test_f1_roles_panel.py, test_t2_touch_targets.py, test_i1_integration.py y test_b19_shopping_list.py. Commit en frontend/b20 (no integres en main). Entrega corta en ..\entregas\entrega-AAAA-MM-DD-B20.md.
```

## 3. T20 - pegar cuando T19b este integrado (Neon o Sonnet segun la cuota), en paralelo con B20: lector de codigo de barras y cajon (plan primero)

```text
Bloque T20: lector de codigo de barras en Venta y cajon de dinero opcional (decisiones del usuario 2026-11-23, docs/specs.md seccion 9 pregunta 2). Eres el agente de frontend. Trabaja en <copia principal>, rama main (con T19b integrado). En paralelo, Claude Code Terminal hace B20 (importacion CSV) en su rama: NO toques backoffice_*, subnav_bar.* ni main_window.cpp salvo lo indispensable, y dilo. No hagas commits. No compiles ni corras pruebas antes de editar. Anota la hora de inicio y la de fin.

PRIMERO EL PLAN en Prompts/plan-AAAA-MM-DD-T20.md y DETENTE con "Plan listo".

1. Lector de codigo de barras (USB que actua como teclado: escribe el codigo y manda Enter):
   - En Venta, si el texto de busqueda coincide exacto con un SKU o codigo de barras (get_product_by_sku_or_barcode, que ya existe), Enter agrega 1 pieza directo al carrito (con la cantidad del selector si es mayor que 1), limpia la busqueda y deja el foco ahi para el siguiente escaneo. Si no coincide exacto, Enter busca como hoy. Un codigo de un producto agotado o dado de baja muestra el mensaje del servicio y no agrega.
   - En el Catalogo visual, lo mismo desde su campo de busqueda.
   - Escaneos seguidos rapidos (varios Enter en menos de 1 s) no se pierden ni se duplican: cada codigo agrega una vez.
   - Al abrir Venta el foco queda en la busqueda (specs:112). Revisa que tras cobrar, cancelar o cerrar un dialogo el foco regrese a la busqueda.
2. Cajon de dinero opcional, apagado por omision:
   - En la configuracion de impresion del equipo (print_config): casilla "Abrir cajon al cobrar en efectivo" y el pulso ESC/POS (por omision ESC p 0 25 250). Con la casilla activa, al confirmar una venta o un reembolso en efectivo se envia el pulso a la impresora configurada como trabajo RAW de Windows (OpenPrinter, StartDocPrinter con tipo "RAW"). El envio no bloquea ni revierte la venta: si falla, aviso no modal y queda en bitacora.
   - Boton "Abrir cajon" en Caja con un permiso nuevo cash.open_drawer (migracion; Dueno y Encargado por omision), con bitacora CASH_DRAWER_OPENED (quien y por que: venta, reembolso o manual).
   - Si el envio RAW necesita algo del backend o un contrato nuevo, proponlo en el plan; el permiso y la bitacora se comprueban en el servicio.
   - Pruebas sin hardware: con CAFETERIA_TEST_HOOKS, un gancho escribe los bytes del pulso a un archivo en lugar de la impresora; la prueba comprueba los bytes exactos y que la venta se confirma aunque el envio falle.

Pruebas: GUI tests/test_t20_barcode_drawer.py (ejecutable real, SQLite aislado, Estandar y Tactil): escaneo simulado con WM_CHAR mas Enter en la busqueda de Venta y del Catalogo, escaneos seguidos, codigo inexistente, agotado, foco tras cobrar; cajon apagado no envia nada, encendido envia el pulso exacto en efectivo y no en tarjeta; boton manual con y sin permiso. CTest para el permiso, la bitacora y la configuracion.

El plan: como distingues un escaneo de una busqueda escrita, donde va la casilla y el boton en los 6 estados, como haces el envio RAW y su gancho de prueba, migracion y permisos, y lista exacta de archivos.

Reglas de siempre: FromDIP una sola vez; tests/gui_dpi.py; minimos tactiles; destruccion segura de T6d; relleno de 16 y ningun texto a menos de 6 de un borde; prohibido relajar una asercion; compila con --parallel 1; turno con C:\Cafeteria_ITCH\gui-test.lock antes de cada prueba GUI; no instales nada, no accedas a la red, no cambies el escalado.

Verificacion: builds Release, Debug y build_hooks_release; CTest; test_t20_barcode_drawer.py; test_i2_integration.py; test_t18_visual_catalog.py; test_t19_touch_tiles.py; test_t16_fullscreen_layout.py; test_t15_printer_missing.py; test_t17_refunds_surcharge.py; test_t2_touch_targets.py; test_f1_roles_panel.py. Reporta cada una con su codigo de salida. Entrega en ..\entregas\entrega-AAAA-MM-DD-T20.md.
```

## 4. B21 - pegar cuando B20 y T20 esten integrados, en Claude Code Terminal: descuento manual autorizado por el Dueno (plan primero)

```text
Bloque B21: descuento manual autorizado por el Dueno en el cobro (decision confirmada por el usuario el 2026-11-24, docs/specs.md seccion 9 pregunta 3). Trabaja en <worktree del backend>, rama nueva frontend/b21 creada desde main actual (con T19b y B20 integrados). Lee AGENTS.md, docs/coordinacion-agentes.md y en docs/specs.md lo de descuentos (B14, promociones), cargo por tarjeta y reembolsos (B18) y corte (B15). PLAN PRIMERO: no edites nada hasta que el orquestador responda tu plan.

Reglas de negocio:
1. Permiso nuevo pos.manual_discount (la siguiente migracion libre en main; T20 puede haber agregado una), asignado por omision solo al rol Dueno; el Dueno puede darlo a otro rol desde Roles. test_f1_roles_panel.py cuenta los permisos: actualiza el conteo segun lo que haya en main (uno mas) y dilo en la entrega.
2. El descuento es de la cuenta completa, antes de confirmar la venta: un monto (centavos) o un porcentaje (centesimas de punto, 0.01 % a 100 %), con motivo obligatorio de 3 a 200 caracteres. Se aplica despues de promociones y combos, sobre el neto de productos; nunca deja el total por debajo de $0.00. El cargo por tarjeta se calcula sobre el neto ya con el descuento manual (dilo en el plan si ves razon para otra cosa). Sin redondeo de efectivo: todo exacto al centavo. Para porcentajes, redondeo mitad arriba una sola vez sobre el total del descuento.
3. Autorizacion: si la sesion actual tiene el permiso, aplica directo. Si no (cajero), aparece un dialogo donde una cuenta con el permiso escribe usuario y contrasena; se verifica en el servicio sin cambiar la sesion del cajero, con el mismo limite de intentos y bloqueo que el inicio de sesion. La interfaz nunca guarda ni registra la contrasena.
4. El descuento vive en el carrito (ICartService): se ve en el resumen de la cuenta en Venta y en el Catalogo visual, se puede quitar antes de cobrar (quitarlo no pide autorizacion), y se borra con Cancelar pedido o tras una venta confirmada. Si el carrito cambia despues de aplicar un porcentaje, el importe se recalcula; un monto fijo mayor que el nuevo neto se rechaza al cobrar con un mensaje claro.
5. Al confirmar la venta se guarda en la venta: tipo, valor, importe, motivo, quien lo aplico y quien lo autorizo. Se reparte entre las lineas en proporcion a su neto (el residuo a la ultima linea), para que los reembolsos de B18 sigan devolviendo el neto pagado de cada pieza sin cambiar su regla. Bitacora SALE_MANUAL_DISCOUNT con cajero, autorizador, importe y motivo.
6. Ticket: una linea "Descuento autorizado" con el importe y el motivo envuelto por palabras (55 y 80 mm, sin cortar el importe), antes del total. Corte y reportes: el descuento manual cuenta en "descuentos" y se muestra separado del de promociones; bruto - descuento = neto = suma de pagos sigue cuadrando en todas las vistas.

Interfaz: "Descuento" en "Mas acciones" de Venta y en el Catalogo visual (si cabe sin romper los minimos de T19; dilo en el plan), con monto o porcentaje y teclado numerico en Tactil (T4). No toques el estilo de cuadros de T19 salvo para agregar la opcion.

Pruebas: CTest (permiso, autorizacion con y sin permiso, contrasena incorrecta y bloqueo, monto y porcentaje, tope en $0.00, combinacion con promociones y cargo por tarjeta, reparto por linea y residuo, reembolso de una pieza de una venta con descuento, corte y reportes cuadrando, bitacora, idempotencia del cobro). GUI tests/test_b21_manual_discount.py (ejecutable real, SQLite aislado, Estandar y Tactil): Dueno aplica directo; cajero con autorizacion del Dueno; contrasena equivocada no aplica; el ticket muestra la linea; quitar el descuento.

El plan (corto, en el chat): contrato y migracion, como se reparte por linea con un ejemplo numerico, orden de calculo con promociones y cargo, flujo de autorizacion, cambios en ticket, corte y reportes, disposicion en Venta y Catalogo en los 6 estados y lista exacta de archivos.

Reglas de siempre: solo contratos de include/app/contracts/ desde la interfaz; FromDIP una sola vez; destruccion segura de T6d; prohibido relajar una asercion; compila con --parallel 1; turno con C:\Cafeteria_ITCH\gui-test.lock; no instales nada, no accedas a la red, no cambies el escalado.

Verificacion: builds Release y Debug, CTest en build_be_release y build_be_debug, test_b21_manual_discount.py, test_i2_integration.py, test_t12_discounts_stock.py, test_t13_promotions_combos.py, test_t14_closeout_reports.py, test_t17_refunds_surcharge.py, test_t18_visual_catalog.py, test_t19_touch_tiles.py, test_t16_fullscreen_layout.py, test_f1_roles_panel.py y test_t4_numeric_keypad.py. Commit en frontend/b21 (no integres en main). Entrega corta en ..\entregas\entrega-AAAA-MM-DD-B21.md.
```

## 5. B22 - pegar cuando B21 este integrado, en Claude Code Terminal: facturacion fase 1, datos fiscales e IVA (plan primero)

```text
Bloque B22: facturacion fase 1, datos fiscales e IVA sin PAC ni red (decision del usuario 2026-11-24, docs/specs.md seccion 9 pregunta 2: CFDI 4.0 desde el programa, por fases). Trabaja en <worktree del backend>, rama nueva frontend/b22 creada desde main actual (con B21 integrado). Lee AGENTS.md, docs/coordinacion-agentes.md y en docs/specs.md la decision de facturacion, descuentos (B14 y B21), cargo por tarjeta y reembolsos (B18), corte (B15) y reportes. PLAN PRIMERO: no edites nada hasta que el orquestador responda tu plan.

Objetivo: dejar listos los datos que un CFDI necesita, sin timbrar todavia. Nada de esto debe cambiar como se cobra: los precios siguen siendo con IVA incluido y el total cobrado no cambia.

1. Datos fiscales del emisor (BackOffice > Configuracion, seccion "Datos fiscales", permiso config.manage, comprobado en el servicio): RFC (validado con el formato del SAT, 12 o 13 caracteres), nombre o razon social tal como esta en la constancia, regimen fiscal (catalogo c_RegimenFiscal), codigo postal del lugar de expedicion (5 digitos). Mientras no esten completos, el programa funciona igual que hoy y no muestra IVA en ningun lado. Bitacora FISCAL_DATA_UPDATED con el valor anterior y el nuevo.
2. Claves del SAT por producto (Productos y recetas): clave de producto o servicio (c_ClaveProdServ, 8 digitos), clave de unidad (c_ClaveUnidad, por ejemplo H87 pieza o E48 servicio), objeto de impuesto (c_ObjetoImp) y tasa de IVA (16 %, 0 % o exento). Valores por omision por categoria, editables. Incluye en el programa solo los catalogos pequenos completos (regimen, objeto de impuesto, uso del CFDI, forma de pago) y, de los grandes (ClaveProdServ y ClaveUnidad), una lista corta de claves comunes de cafeteria mas captura libre validada por formato; di cuales en el plan. No descargues catalogos: se escriben a mano en una migracion.
3. Desglose exacto, sin float ni double: con IVA incluido, por cada linea de venta su neto pagado T (ya con promociones y el descuento manual de B21 repartido) se divide en base = redondeo mitad arriba(T x 10000 / (10000 + tasa en puntos base)) e IVA = T - base, de modo que base + IVA = T siempre. Comprueba en CTest que IVA y redondeo(base x tasa) difieren a lo mas en 1 centavo por linea, y documenta la regla en specs. El cargo por tarjeta es su propio concepto con su tasa configurable (por omision 16 %); dilo en el plan. Se guarda en cada linea de venta (instantanea: tasa, base, IVA, claves del SAT), para que cambiar la configuracion despues no altere ventas pasadas. Los reembolsos devuelven base e IVA en la misma proporcion.
4. Ticket (55 y 80 mm, sin cortar importes): con datos fiscales completos, el RFC del emisor en el encabezado y, antes del total, "IVA incluido 16 %: $x" (una linea por tasa). Sin datos fiscales, el ticket queda identico al de hoy (los golden de B18 no cambian).
5. Corte y reportes: IVA trasladado por tasa en el rango, y base e IVA por dia, cuadrando con el neto (base + IVA = neto). En CSV, columnas nuevas al final, sin mover las existentes.
6. Migracion: columnas nuevas con valores por omision seguros; las ventas anteriores quedan sin desglose y los reportes lo indican ("sin desglose: ventas anteriores a la configuracion fiscal"), sin inventar IVA.

Fuera de alcance (fase 2): datos del cliente, timbrado con el PAC, factura global, cancelacion, XML, CSD y red. No agregues ninguna conexion.

Pruebas: CTest (RFC valido e invalido, permisos, bitacora, desglose con varias tasas, residuos, descuento manual y promociones, cargo por tarjeta, reembolso parcial, instantanea que no cambia al editar claves, ticket con y sin datos fiscales a 32 y 42 columnas, reportes cuadrando, migracion sobre una base con ventas previas). GUI tests/test_b22_fiscal_data.py (ejecutable real, SQLite aislado, Estandar y Tactil): capturar datos fiscales, claves de un producto, vender y ver el IVA en el ticket; sin datos fiscales el ticket no lo muestra.

El plan (corto, en el chat): contratos y migracion, regla de desglose con un ejemplo numerico de 3 lineas con tasas distintas, que catalogos incluyes, donde van los campos en Configuracion y en Productos en los 6 estados, cambios en ticket, corte, reportes y CSV, y lista exacta de archivos.

Reglas de siempre: solo contratos de include/app/contracts/ desde la interfaz; dinero en centavos enteros; FromDIP una sola vez; destruccion segura de T6d; prohibido relajar una asercion; compila con --parallel 1; turno con C:\Cafeteria_ITCH\gui-test.lock; no instales nada, no accedas a la red, no cambies el escalado.

Verificacion: builds Release y Debug, CTest en build_be_release y build_be_debug, test_b22_fiscal_data.py, test_i2_integration.py, test_t12_discounts_stock.py, test_t13_promotions_combos.py, test_t14_closeout_reports.py, test_t17_refunds_surcharge.py, test_b21_manual_discount.py, test_t16_fullscreen_layout.py y test_t2_touch_targets.py. Commit en frontend/b22 (no integres en main). Entrega corta en ..\entregas\entrega-AAAA-MM-DD-B22.md.
```
