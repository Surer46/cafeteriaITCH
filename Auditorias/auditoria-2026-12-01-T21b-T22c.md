# Auditoría T21b y T22c (2026-12-01)

| Bloque | Ejecutor | Modelo y esfuerzo | Cómo se lanzó | Tokens (total · caché) | Duración |
|---|---|---|---|---|---|
| T21b + T22c | Gemini 4 Neon | `gemini-4-neon-medium` (medium) | `flujo/neon.py`, conversación nueva `5f604c56` | 382 774 · 2 271 579 | 19 min 48 s |

- **Detalle de tokens:** entrada 352 953, salida 29 821, razonamiento 11 870.
- **Prompt:** `Prompts/prompts-2026-11-30-T21b-T22c.md`.
- **Entrega:** `..\entregas\entrega-2026-11-30-T21b-T22c.md`.
- **Corrida:** `flujo/logs/neon-T21b-T22c-20261130-225402.jsonl`.

## T22c: ACEPTADO (icono conectado)

- **Ejecutable:** `src/frontend/app.rc` declara `APP_ICON` antes de `wx/msw/wx.rc`, así que es el primer icono del `.exe` y el que muestra el Explorador. `CMakeLists.txt` recompila el recurso si cambia el `.ico`.
- **Ventanas:** `Theme::apply_app_icon` aplica un `wxIconBundle` (todos los tamaños) desde el recurso, con el archivo `assets/icono/cafeteria.ico` como respaldo. Lo usan la ventana principal y 13 diálogos.
- **Instalador:** `SetupIconFile`, `UninstallDisplayIcon` e `IconFilename` en los dos accesos directos.
- **Prueba:** `test_t1_touch_profile.py` exige que el `.exe` tenga iconos (`ExtractIconExW` = 10) y que la ventana principal tenga icono chico y grande, en Release y Debug. No relaja ninguna aserción anterior.

## T21b: ACEPTADO

- `safe_send_unicode` comprueba, antes de cada `SendInput`, que la ventana en primer plano es del proceso bajo prueba y que el foco está en el campo destino. Para conseguirlo usa solo `AllowSetForegroundWindow`, `BringWindowToTop`, `SetForegroundWindow` y un clic en el campo, sin teclas sintéticas ni `AttachThreadInput`.
- Si no lo consigue en 2 s, aborta sin enviar nada y dice qué ventana tenía el primer plano.
- Después de escribir, lee el campo y exige el texto exacto. Las esperas fijas pasaron a esperas del mensaje con límite de 5 s.
- Los casos no cambian: árabe en la razón social, chino con dígitos en el identificador, coreano en el nombre de un impuesto, reapertura comparada byte a byte, y `U+200B` rechazado sin tocar SQLite.

### Por qué falló en las dos baterías

- **Corrida de Neon (23:12):** no había ventana en primer plano (`0x0`). Abortó sin enviar teclas.
- **Batería del orquestador (23:54):** el primer plano lo tenía la ventana de Claude, que el usuario estaba usando. Abortó sin enviar teclas.
- Windows no deja que un proceso en segundo plano tome el primer plano mientras el usuario usó el teclado o el ratón hace poco. La protección hizo lo que debía.
- **Repetición con la PC sin tocar (2026-12-01):** el usuario dejó la PC libre; tras 210 s de espera, dos corridas en código 0 (11:56:28 a 11:56:50 y 11:56:50 a 11:57:09). En Release y Debug, árabe (47 B), chino (24 B) y coreano (15 B) idénticos byte a byte, y `U+200B` rechazado.
- No se cambia el ajuste de Windows ni se fuerza el foco.

## Verificación del orquestador en `main` (DPI 120, `--parallel 1`, turno con `gui-test.lock`)

- **Compilación:** `build_release` y `build_debug` en código 0, con 0 advertencias.
- **CTest:** 38/38 en Release y 38/38 en Debug, con `PackageTest` e `InstallerTest`.
- **GUI:** `test_t1_touch_profile`, `test_b22_taxes_invoice_data` y `test_i2_integration` en código 0. `test_t21_unicode_fiscal` en código 1 dos veces, abortada sin enviar teclas.
- **Repetición con la PC sin tocar:** `test_t21_unicode_fiscal` en código 0 dos veces.
- Las capturas de `qa_visual/b22` que regeneró la batería se descartan.

## Para otras corridas

`test_t21_unicode_fiscal.py` escribe con `SendInput`, así que solo puede pasar con la PC sin tocar unos 3 minutos y medio antes. En una batería con el usuario trabajando, su código 1 con «abortado SIN enviar ninguna tecla» no es una regresión.
