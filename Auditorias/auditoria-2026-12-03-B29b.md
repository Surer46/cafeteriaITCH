# Auditoría B29b (2026-12-03)

| Bloque | Ejecutor | Cómo se lanzó | Duración |
|---|---|---|---|
| B29b | Claude Code Terminal (`CafeCH2`) | `SendMessage`, modo caveman | 22:21 a 23:06 del 2026-12-03 |

- **Prompt:** `Prompts/prompts-2026-12-03-B29b.md`. Siguen valiendo `-B29.md` y `-B29a.md`.
- **Entrega:** `..\entregas\entrega-2026-12-03-B29b.md`; capturas `..\entregas\b29\b29b_*`.
- **Rama:** `frontend/b29`, commit `14fbf56`, 35 archivos de 40 permitidos. Integrado en `main` por avance rápido desde `ca019d3`.

## Revisión del código: ACEPTADO

- **Sustitución mecánica.** Comparé el diff de los 33 archivos de `src/frontend`: normalicé `FromDIP(` y `Theme::px(ventana, ` a una misma forma y ordené las líneas. Las líneas quitadas y las añadidas coinciden, así que no hay ningún otro cambio de valor ni de lógica.
- **`grep FromDIP src/frontend`:** fuera de `theme.cpp` solo quedan comentarios.
- **b22:** el arreglo está en la app y sale de la propia sustitución en `fiscal_settings_dialog.cpp`.
  - Antes, el diálogo medía 548 px de alto, la letra ya venía ampliada desde B29a y el sizer dejaba «Guardar datos fiscales» con 0 px de alto. El clic no llegaba.
  - Ahora el diálogo mide 956×714 px y el aviso «razón social» aparece.
  - La prueba no se tocó.
- **b27, opción A, decidida por el orquestador a petición de CafeCH2:**
  - el fallo de ancho del campo quedó resuelto con `Theme::px`;
  - después falló porque el paso de scroll de la app pasó de 6 a 8 px, mientras la prueba seguía usando 6 px y se pasaba 1 px;
  - solo cambió `line_px` (`touch_to_px` en Táctil). Siguen el umbral de 4 filas y la condición de parada.
  - Así se cumple la regla de B29 de aplicar el factor de Táctil en las pruebas. Con el factor 1, la prueba es la misma de antes.
- **t19:** divide entre `escala × touch_factor` el ancho de la barra y el tamaño de sus botones. El rango 88..112 no cambió.

## Medidas de la entrega (Táctil al 100 %)

| Medida | Valor |
|---|---|
| «Iniciar Sesión» (login) | 510×70 px |
| «Registrar Cuenta Dueño» (primer inicio) | 664×70 px |
| Diálogo Datos fiscales | 956×714 px |
| Desbordes a 1200×750, en 18 vistas por build | 0 |

## Verificación del orquestador en `main` (Windows al 100 %, 96 DPI)

**Batería `b29b-100`, de 23:07 a 23:49:**
- Release y Debug compilan con 0 advertencias.
- ctest: 50/50 en Release y en Debug.
- En verde (11): b29, t1, t2, t19, b27, b22, b24, t14, f2b, t11 y t18.
- Fallaron (2), las dos en Estándar:
  - **b21:** en Debug, en el escenario de promoción, el total salió `$63.00` en vez de `$72.00`. Release había pasado.
  - **b25:** en Release Estándar no apareció el diálogo «Modo de precios».

**Repetición `b29b-100-r2`, de 23:49 a 23:59:** b21 y b25 salen en verde en Release y Debug. Las capturas de `qa_visual` se restauraron.

Los dos fallos son intermitentes y no los atribuyo a B29b:
- en Estándar el factor es 1, y el diff demuestra que da los mismos píxeles;
- pasaron en la entrega y en la repetición;
- durante la batería, la pestaña del tablero estaba imprimiendo mucho.

Si vuelven a fallar, abro un bloque propio para estudiarlos.

## Límites

- **El 125 % no se ha corrido.** Por diseño el factor es 1 y los píxeles deberían ser idénticos; queda pendiente de comprobar, con permiso del usuario para cambiar la escala de Windows.
- El recorrido de desbordes y la medida del login son un script de apoyo de CafeCH2, fuera del repositorio.

## Veredicto

**B29b ACEPTADO.** Con B29a, Táctil al 100 % usa `Theme::px` en toda la interfaz. El bloque B29 queda cerrado al 100 %; falta comprobarlo al 125 %.
