# Flujo autónomo de bloques (desde 2026-11-30)

El orquestador asigna, revisa, audita e integra sin que el usuario copie ni pegue. El usuario solo interviene en lo que aparece en «Para ti» del tablero.

## Piezas (fuera del repo, en `C:\Cafeteria_ITCH\flujo\`)

| Pieza | Para qué |
|---|---|
| `tasks.js` | Estado de la ronda, de cada ejecutor, de «Para ti» y de los últimos eventos. Lo escribe solo el orquestador. |
| `dispatch.py` | Tablero de solo lectura (pestaña «Flujo»). Se redibuja cuando cambia `tasks.js`. |
| `neon.py` | Lanza un turno de Neon (`agy -p`, `accept-edits`, sin saltarse permisos) en la pestaña «Neon auto». Al terminar escribe `estado/neon-<bloque>.json` y una fila en `uso-neon.csv`. |
| `cola/<bloque>*.txt` | Texto exacto que recibe Neon (copia del bloque `text` del prompt archivado). |
| `logs/` | Flujo completo y respuesta final de cada turno de Neon. |

Claude Code Terminal es la sesión `CafeCH2`: recibe los prompts por mensaje entre sesiones, y el orquestador se suscribe a su aviso de «quedó libre».

## Ciclo de un bloque

1. **Redactar.** El prompt se guarda en `Prompts/prompts-<fecha>-<bloque>.md`, con ejecutor, modelo y esfuerzo. Para Neon también va en `flujo/cola/`.
2. **Lanzar.** Neon con `neon.py` (una conversación nueva por bloque) y un vigilante del archivo de estado. Claude Terminal con un mensaje y la suscripción de aviso.
3. **Plan (si el bloque lo pide).** El ejecutor responde y se detiene. El orquestador revisa y guarda la respuesta en `Prompts/prompts-<fecha>-<bloque>-respuesta.md`. Neon la recibe en su misma conversación (`--conv`) y Claude Terminal por mensaje.
4. **Implementar.** El ejecutor deja la entrega en `entregas/entrega-<fecha>-<bloque>.md`.
5. **Auditar.** El orquestador corre la verificación (una batería a la vez, con `gui-test.lock` y `--parallel 1`). Escribe `Auditorias/auditoria-<fecha>-<bloque>.md` con ejecutor, modelo, esfuerzo y, para Neon, los tokens de `uso-neon.csv`. Después hace el commit o la fusión en `main` y actualiza `docs/ORQUESTADOR.md`.
6. **Corrección.** Si algo no pasa, se escribe un bloque corto (`<bloque>b`) y se vuelve al paso 2.
7. **Siguiente.** Al aceptar, el orquestador redacta el siguiente bloque para ese ejecutor. Una ronda es un B (Claude Terminal) y un T (Neon) en paralelo sobre archivos distintos. Se sigue hasta que el usuario diga que se para.

## Cuándo se detiene y pasa a «Para ti»

- Instalar herramientas, descargar archivos o agregar repositorios.
- Un permiso que pida un agente.
- Decisiones de producto o de aspecto: icono, textos para el cliente, cambios que el usuario vería distintos.
- Subir a GitHub.
- Una prueba que no se puede correr por el entorno (escritorio bloqueado, hardware real).
- El mismo fallo dos veces seguidas en un bloque.
- Baterías largas de noche: se pregunta antes.

## Lo que no cambia

- Las reglas de `AGENTS.md`, las de seguridad y las de cada prompt.
- El orquestador no escribe código de producción ni aprueba permisos en nombre del usuario.
- `--dangerously-skip-permissions` no se usa nunca.
