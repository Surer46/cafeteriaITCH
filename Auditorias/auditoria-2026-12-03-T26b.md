# Auditoría T26b (2026-12-03)

| Bloque | Ejecutor | Modelo y esfuerzo | Cómo se lanzó | Tokens | Duración |
|---|---|---|---|---|---|
| T26b | Claude Code Terminal (`CafeCH2`) | Claude Sonnet 5.5, medium | `SendMessage`, modo caveman | No medidos | 17:47–18:20 |

- **Prompt:** `Prompts/prompts-2026-12-03-T26b.md`.
- **Entrega:** `..\entregas\entrega-2026-12-03-T26b.md`.
- **Rama:** `frontend/b28`, commit `a58a558`. Integrado en `main` por avance rápido.
- **Por qué:** al 125 %, b21, b25, b22 y b24 fallaban en `assert_inside` porque el umbral fijo de `min_px(20, escala)` no encajaba con el campo de texto nativo. Ver `auditoria-2026-12-03-B28-125.md`.

## Decisiones del usuario

| Pregunta | Respuesta |
|---|---|
| ¿Ajustar la prueba o la aplicación? | «Ajustar la prueba» |
| Regla para los campos de texto | «Alto ≥ letra» |

- **Por qué hubo una segunda pregunta:** el prompt pedía `alto >= tmHeight + 2`, pero esa premisa era errónea.
  - CafeCH2 midió que todo Edit con su alto natural mide exactamente `tmHeight`.
  - Se detuvo sin elegir otro umbral, como pedían las reglas, y el usuario eligió la regla final.

## Pruebas: ACEPTADO

En `tests/test_b21_manual_discount.py`, `assert_inside`:

- **Edit:** el alto debe ser al menos el `tmHeight` de su propia fuente.
  - Se lee la fuente con `WM_GETFONT` y su `LOGFONT` con `GetObjectW`.
  - Se recrea con `CreateFontIndirectW`, porque `SelectObject` rechaza un HFONT de otro proceso.
  - Se mide con `GetTextMetricsW` en un DC del control.
  - En `finally` se restaura la fuente, se libera el DC y se borra la fuente recreada.
- **Botones:** siguen con `>= min_px(20, escala)` de alto.
- **Ancho:** todos los controles siguen con `>= min_px(20, escala)`.
- **Mensajes:** el fallo dice el alto medido y el mínimo exigido, y en cada Edit se imprime una línea `[MEDIDA]`.
- No cambia ninguna otra aserción. Los prototipos de ctypes van en instancias propias, para no alterar los de `gui_dpi`.

## Verificación del orquestador en `main`

| Batería | Escala | Pruebas | Resultado |
|---|---|---|---|
| `t26b-125` (18:27–18:46) | 125 % | b21, b25, b22, b24 | 4/4 en verde, Release y Debug |
| `t26b-100` (18:49–19:08) | 100 % | b21, b25, b22, b24 | 4/4 en verde, Release y Debug |

**Altos medidos de los Edit (alto frente a mínimo):**

| Escala | Estándar | Táctil | Importe de b21 |
|---|---|---|---|
| 125 % | 24/24 | 26/26 | 29/29 y 30/30 |
| 100 % | 20/20 | 21/21 | — |

Las capturas de `qa_visual` se restauraron con `git checkout`.

## Límites

- `test_t18_visual_catalog.py` mantiene su propio `> 20` (línea 532), que no entró en este bloque. No está en ninguna batería de esta ronda, así que no se ha corrido al 125 %.
- **La regla no deja margen:** un Edit recortado 1 px por debajo de su letra falla, pero uno sin holgura pasa. Es lo que pidió el usuario.

## Veredicto

**T26b ACEPTADO**, sin cambios del orquestador. Con él, la ronda B28 + T26 + B28b queda en verde al 100 % y al 125 %.
