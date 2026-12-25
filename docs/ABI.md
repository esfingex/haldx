# El ABI C de haldx

Un ABI es el contrato binario para llamar código: registros/stack, limpieza de
argumentos, nombres de símbolos, layout de structs, alineación y propiedad de
memoria. haldx usa **ABI C** en todas las fronteras entre módulos porque es
estable entre C, C++, Rust, Zig y JNI, no expone name mangling ni STL y se
versiona con `struct_size` y handles opacos.

## Reglas

1. Tipos de ancho fijo (`uint32_t`, `int64_t`, `double`).
2. Handles opacos (`typedef struct haldx_ctx haldx_ctx;`).
3. `struct_size` primero en structs extensibles; el productor rechaza tamaños
   menores e ignora campos desconocidos del final.
4. Sin excepciones cruzando la frontera: se capturan en el wrapper `extern "C"`
   y se devuelve un `haldx_status`.
5. Sin tipos STL en cabeceras públicas.
6. Propiedad explícita: los strings de `haldx_cartridge_*` pertenecen al
   cartucho y duran hasta descargarlo.
7. En v0.1 cada contexto es de un solo hilo: todas las llamadas sobre un mismo
   `haldx_ctx` salen del mismo hilo.
8. Solo se exportan símbolos con `HALDX_API` o `HALDX_CARTRIDGE_API`; el resto
   se compila con `-fvisibility=hidden`.
9. `HALD_X_ABI_VERSION` se incrementa solo ante cambios incompatibles; los
   campos nuevos usan `struct_size`.

## Ejemplo

```c
typedef struct haldx_config {
    uint32_t struct_size;
    haldx_log_fn log;
    void* log_user;
    const char* game_root;
    uint32_t flags;
} haldx_config;
```

```cpp
extern "C" HALDX_API haldx_ctx* haldx_create(const haldx_config* config) {
    if (config != nullptr && config->struct_size < sizeof(haldx_config)) {
        return nullptr;
    }
    try {
        /* ... */
    } catch (...) {
        return nullptr;
    }
}
```

La implementación es C++ por dentro; el símbolo y la convención de llamada son C.

## Entrada interactiva opcional

`haldx_run_interactive(ctx, &exit_code)` busca el símbolo opcional
`haldx_cartridge_run(haldx_ctx*)` en el cartucho. Si no existe devuelve
`HALDX_ERR_UNSUPPORTED`; los cartuchos que solo implementan `tick`/`present`
siguen funcionando igual.

## ABI del invitado frente al ABI del host

- **Invitado x86**: el código recompilado espera `cdecl`/`stdcall`/`thiscall`,
  punteros de 32 bits, su propio stack y SEH. Lo emula el lifter/HLE.
- **Host C**: consola y módulos. Punteros de 64 o 32 bits según el host; las
  direcciones del invitado son offsets `uint32_t`.
- Nunca guardar un puntero del host en un slot de 32 bits del invitado.

## Al agregar una función pública

- [ ] Tipos de ancho fijo, sin STL.
- [ ] Structs opacos o con `struct_size`.
- [ ] `extern "C"` + `HALDX_API`.
- [ ] Código de error, sin excepción.
- [ ] Propiedad de memoria documentada.
- [ ] Validación de argumentos nulos.
- [ ] Test en `tests/`.
- [ ] Nota de versión de ABI si el cambio es incompatible.
