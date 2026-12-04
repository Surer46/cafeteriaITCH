# Auditoría B29a (2026-12-03)

| Bloque | Ejecutor | Cómo se lanzó | Duración |
|---|---|---|---|
| B29a | Claude Code Terminal (`CafeCH2`) | `SendMessage`, modo caveman | tarde del 2026-12-03 |

- **Prompts:**
  - `Prompts/prompts-2026-12-03-B29.md` (base);
  - `Prompts/prompts-2026-12-03-B29a.md` (alcance).
- **Entrega:** `..\entregas\entrega-2026-12-03-B29a.md`; capturas en `..\entregas\b29\`.
- **Rama:** `frontend/b29`, commit `9284c1a`, 20 archivos. Integrado en `main` por avance rápido desde `27efd5a`.
- **Por qué hay B29a:** B29 completo superaba el límite de 40 archivos. El usuario eligió partirlo en B29a y B29b.

## Revisión del código: ACEPTADO

- **`Theme::px`** (`theme.cpp`), con variantes para `int`, `wxSize` y `wxPoint`:
  - con el factor 1,0, devuelve `FromDIP` sin pasar por el redondeo, así que da los mismos píxeles;
  - en Táctil por debajo del 125 %, multiplica el resultado de `FromDIP` por `1,25 / escala`, con `lround`;
  - conserva `wxDefaultCoord`.
- **Fuentes e iconos:**
  - usan `touch_font_factor()`, con la escala de referencia que fija la ventana principal al crearse y en `wxEVT_DPI_CHANGED`;
  - antes de existir la ventana se usa el monitor principal;
  - los pt se redondean al entero.
- **`main_window.cpp`:**
  - la ventana mínima es `Theme::px(960×600)`, es decir, 1200×750 px en Táctil al 100 %;
  - al cambiar de perfil en caliente se recalcula, y la ventana crece si está por debajo del mínimo.
- **`visual_catalog_panel.cpp`:** se cambió una sola línea, el umbral de `on_panel_size`, con causa medida en la entrega: sin el cambio, el carrito quedaba en 0 px en b21.
- **Pruebas:**
  - b21, b24, b27 y f2b solo dividen o multiplican por `touch_factor` en Táctil;
  - ningún umbral bajó;
  - al 125 % o en Estándar, el factor es 1 y la medida no cambia.

## Medidas en Táctil al 100 % (entrega)

| Medida | Antes | Después | Mínimo de b29 |
|---|---|---|---|
| Cobrar (primario) | 64 | 80 | ≥ 70 |
| Botón normal | 48 | 60 | ≥ 60 |
| Fila del carrito | 41 | 54 | ≥ 52 |
| −/+ | 64 | 80 | ≥ 80 |
| `tmHeight` del cuerpo | 18 | 23 | > Estándar (17) |
| Ventana mínima | 960×600 | 1200×750 | — |

Estándar no cambia: Cobrar 50, fila 25 y `tmHeight` 17.

## Verificación del orquestador en `main`

Batería `b29a-100`, de 21:31 a 22:01, con Windows al 100 % (96 DPI). Release y Debug compilan con 0 advertencias.

| Resultado | Pruebas |
|---|---|
| En verde (9) | b29, t1, t2, b21, b25, b24, t14, f2b, t11 |
| Fallan (3) | t19, b27, b22 |

Los 3 fallos coinciden con los que la entrega apunta para B29b:

| Prueba | Fallo | Causa |
|---|---|---|
| t19 | barra lateral de 121 lógicos, fuera de 88..112 | a la prueba le falta `touch_factor` (121 / 1,25 = 96,8) |
| b27 | «Supervisor Táctil» mide 150 px en un campo de 165 px | la letra ya creció, pero `backoffice_roles_panel.cpp` sigue con `FromDIP` |
| b22 | no sale el aviso «razón social» | causa sin medir; `fiscal_settings_dialog.cpp` es de B29b |

Las capturas de `qa_visual` se restauraron con `git checkout`.

## Límites

- **Táctil al 100 % queda mezclado hasta B29b:** 33 archivos siguen con `FromDIP`.
- **El 125 % no se ha corrido.** Debe dar los mismos píxeles, salvo la fila del carrito si cambia su valor lógico. Se comprobará al cerrar B29b, con permiso del usuario para cambiar la escala.
- **t18** no se ha corrido; entra en la batería de B29b.

## Veredicto

**B29a ACEPTADO**, con los 3 fallos conocidos traspasados a B29b (`Prompts/prompts-2026-12-03-B29b.md`).
