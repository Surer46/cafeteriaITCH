# B24: respuesta al plan (Claude Code Terminal)

- **Plan revisado:** `..\entregas\plan-2026-11-30-B24.md`.
- **Modelo y esfuerzo:** Claude Sonnet 5.5, según sus commits; esfuerzo por confirmar.

```text
Respuesta del orquestador al plan B24: APROBADO tal como esta, con estas respuestas.

1. Borrar los datos del cliente: solo con reports.view, como recomiendas. Capturar y corregir con pos.reprint o reports.view.
2. Una fila por venta que se reemplaza, sin historial: si.
3. Obligatorios nombre del identificador, identificador y razon social, como el emisor: si. Sin identificador, la venta se factura como publico en general (sin receptor).

Precisiones:
a. secure_delete y wal_checkpoint(TRUNCATE): que un checkpoint que no pueda completarse (lectores activos) no haga fallar el guardado ni el borrado; el dato ya esta reemplazado en la tabla. Documenta el limite junto con el de los respaldos.
b. La linea "Cliente: <nombre>" del dialogo de una venta se recorta con elipsis si no cabe, sin empujar botones.
c. En docs/formato-datos-factura.md deja un ejemplo JSON y una fila CSV con receptor.

Rama: crea frontend/b24 desde frontend/b23 (f07d097) e implementa ya; yo integro B23 en main tal cual cuando termine mi bateria actual. Si al final te pido fusionar main en tu rama antes de la verificacion final, hazlo sin rebase. Lo demas como en el prompt de B24 (verificacion, entrega, horario de las 02:45).
```
