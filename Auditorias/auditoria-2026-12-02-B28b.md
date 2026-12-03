# Auditoría B28b (2026-12-02)

| Bloque | Ejecutor | Modelo y esfuerzo | Cómo se lanzó | Tokens | Duración |
|---|---|---|---|---|---|
| B28b | Claude Code Terminal (`CafeCH2`) | Claude Sonnet 5.5, medium | `SendMessage`, modo caveman, sin plan previo | No medidos | Pruebas propias 00:28–01:16 |

- **Prompt:** `Prompts/prompts-2026-12-02-B28b.md`.
- **Entrega:** `..\entregas\entrega-2026-12-02-B28b.md`.
- **Rama:** `frontend/b28`. Merge de `main` (`246c6f4`, con T26) en `f9876d5` y commit `d2b41dc`. Integrada en `main` por avance rápido.
- **Por qué:** cerrar lo que B28 y T26 dejaron en rojo al 100 % por archivos que no eran suyos.
- **Decisiones del usuario (2026-12-02):**
  - umbral de `assert_inside`: «≥ min_px(20, escala)»;
  - subnav: «CafeCH2, midiendo el borde»;
  - t7: se aceptan flechas en Estándar a 960x600.

## Código: ACEPTADO

- **`subnav_bar.cpp`**, botones de Estándar. El ancho suma el borde real del botón:
  ```cpp
  const int border_x = 2 * wxSystemSettings::GetMetric(wxSYS_EDGE_X, btn);
  btn_w = std::max(FromDIP(52), text_w + btn_pad_x + border_x);
  ```
  - Usa la métrica del sistema, no los 2 px fijos que proponía Gemini. `GetSize − GetClientSize` da 0 en este botón, así que esa vía no servía.
  - Al 125 % solo cambia lo que mida el borde.

## Pruebas: ACEPTADO

- **`test_b21_manual_discount.py`, `assert_inside`:** `> 20` pasa a `>= min_px(20, get_window_scale(hwnd_main) or 1.0)`, en alto y ancho, como autorizó el usuario. No cambia ninguna otra aserción.
- **b19 y b20:** se quitan las copias locales de `_find_content_container` y vuelven a usar `find_content_container` de `fullscreen_layout_lib` (−46 líneas).

## Verificación del ejecutor

- **Compilación:** las cuatro carpetas, código 0, sin advertencias nuevas.
- **CTest:** 50/50 en `build_be_release` y `build_be_debug`.
- **GUI al 100 % en Release, código 0:** f2b, b19, b20, b21, b25, b22, b24, t16, t7, f1, b27 y f2.

## Verificación del orquestador en `main` (B28, T26 y B28b integrados)

`flujo.cmd verificar b28-main`, 01:26–02:12 del 2026-12-03, con Windows al 100 %: **20/20 en verde**. Logs en `logs\verificacion-b28-main-20261203-012622`.

| Paso | Resultado |
|---|---|
| Compilar `build_release` y `build_debug` | Código 0, 0 advertencias |
| CTest `build_release` | 50/50 |
| CTest `build_debug` | 50/50 |
| f2b, b21, b25, b22, b24 | Código 0 (b21 a b24, Release y Debug) |
| t16, b19, b20 | Código 0 |
| t7, t14, fe08 (T26) | Código 0 |
| f1, b27, f2, i2, t15 (B28) | Código 0 |

- Las capturas regeneradas de `qa_visual` se restauraron con `git checkout`.

## Límites

- **125 % sin correr.** Al cerrar la verificación eran las 02:12 y la pasada no cabía antes del corte de las 02:45. Queda pendiente, sobre todo para:
  - t14, porque `min_px(90)` son 113 px al 125 %;
  - f2b, porque el borde medido no se ha visto a 120 DPI;
  - b21, b25, b22 y b24, con el umbral nuevo.
- **t21** no se corrió: depende del primer plano, y claude.exe pasa al frente.
- **t11** (cambio de T26 en Productos) no entró en esta lista. T26 la verificó en Release y Debug.

## Veredicto

**B28b ACEPTADO**, sin cambios del orquestador. Con B28 y T26, la pasada al 100 % queda en verde en todo lo verificado.
