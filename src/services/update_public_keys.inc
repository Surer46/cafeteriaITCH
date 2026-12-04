// Claves públicas de actualizaciones (ECDSA P-256), 128 caracteres hexadecimales cada una (X||Y, 64 bytes).
// Hay DOS ranuras: la vigente y una de relevo, para poder rotar la clave sin dejar cajas varadas.
// Mientras las dos estén vacías el programa NO hace ninguna petición de red de actualizaciones y rechaza todo.
// Las crea el usuario con tools\crear_claves_actualizacion.ps1 (la clave PRIVADA nunca entra al repositorio).
// Pegue aquí la clave pública que imprime ese guion y recompile.
"32458f0a6f79db6c5985b5133261651004ce51e0aa36bfe9079c039bf8b93468c67f5c24ec044bd78de7a45e4939c842ebd54be0ad5ef3e0f9ccba4e03d90b81",
""
