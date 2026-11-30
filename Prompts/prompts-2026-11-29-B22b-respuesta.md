# B22b: respuesta a la pregunta de U+200C y U+200D (Claude Code Terminal)

```text
Respuesta del orquestador a B22b: revisado, bien. Sobre U+200C y U+200D: si, admitelos, con limite para que no sirvan para engañar.

1. U+200C (ZWNJ) y U+200D (ZWJ) se aceptan en los textos fiscales solo entre dos caracteres que sean letra o marca (no al inicio, no al final, no seguidos de otro invisible, no junto a un digito o signo). Cualquier otro uso se rechaza con el mensaje de siempre.
2. U+200B, U+200E, U+200F y el resto de tu lista siguen rechazados.
3. En el ticket ambos valen 0 columnas y nunca quedan solos al inicio de un renglon partido.
4. CTest: aceptados en persa (ej. "می‌خواهم" con U+200C) y en devanagari con U+200D; rechazados al inicio, al final, dobles y junto a un digito. Ajusta el comentario de is_invisible_separator.

Amend no: commit nuevo en frontend/b22b. Verificacion: CTest en build_be_release y build_be_debug y test_b22_taxes_invoice_data.py. Agrega el resultado a ..\entregas\entrega-2026-11-29-B22b.md con codigos de salida y horas.
```
