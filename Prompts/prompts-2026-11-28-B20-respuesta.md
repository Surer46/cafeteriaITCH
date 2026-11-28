# Respuesta del orquestador a la entrega B20 (2026-11-28)

Auditoría: `Auditorias/auditoria-2026-11-28-B20.md`. Se pega en la misma conversación de Claude Code Terminal.

```text
Respuesta del orquestador a la entrega B20: aceptada con una correccion antes de integrar. Mi verificacion en el worktree pasa: builds 0 sin advertencias, CTest 29/29 en Release y Debug, y 11 pruebas GUI con codigo 0.

Correccion (en frontend/b20, commit nuevo encima de 3e96fd9):
1. Los respaldos pre_importacion_* no pueden ser LOCAL. Hoy register_backup_file("LOCAL", ...) los mete en los mismos 30 que los manuales, y 30 importaciones dejan todos los respaldos manuales como candidatos a limpieza. Mi ajuste decia "los ultimos 30 de su tipo". Crea el tipo PRE_IMPORT:
   - Agrega una migracion en el siguiente numero libre de la rama que reconstruya backup_files con kind IN ('LOCAL','PRE_RESTORE','PRE_MIGRATION','AUTO','PRE_IMPORT'), igual que hicieron 014 y 016, conservando filas, indices y llaves. Dilo en la entrega, porque B21 usara el numero siguiente.
   - create_pre_import_backup registra PRE_IMPORT.
   - run_cleanup y preview_backup_cleanup incluyen PRE_IMPORT con la misma politica (los ultimos 30 de su tipo y todo lo de los ultimos 90 dias).
   - La lista de Respaldos lo muestra como "Antes de importar", con el mismo trato que "Antes de restaurar" (se puede restaurar desde ahi si hoy se puede con PRE_RESTORE).
   - CTest: 31 importaciones y 5 respaldos manuales; la limpieza respeta los 5 manuales y deja 30 PRE_IMPORT (con fechas viejas simuladas como ya hacen las pruebas de B6). Ademas, migracion sobre una base con respaldos LOCAL existentes.

2. Regla para siempre, por el incidente que reportaste: nunca conectes un depurador ni cierres procesos que no sean tuyos. Filtra por la ruta del ejecutable de tu worktree (C:\Cafeteria_ITCH\Cafeteria_ITCH_backend\build_*). Si una espera del candado parece colgada, reportala; no la investigues en procesos ajenos.

3. No toques el stash ced2153: lo reviso yo.

No integres en main: integro yo despues del commit de T19b. El cruce en subnav_bar.cpp lo resuelvo yo; el cuadro "Importar datos" tomara el icono de 18 de T19b.

Verificacion: builds build_be_release y build_be_debug, CTest en los dos, y python -u tests/test_b20_csv_import.py y test_t6_backups.py (con tu envoltorio temporal si sigue el localizador viejo; dilo). Anexo corto al final de ..\entregas\entrega-2026-11-28-B20.md, seccion "Correccion 2026-11-28".
```
