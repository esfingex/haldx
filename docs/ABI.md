# The haldx C ABI

ABI means *Application Binary Interface*: the binary-level contract for calling
code — argument registers/stack, stack cleanup, symbol names, struct layout,
alignment and ownership. It is not the same as an API (which functions exist).

haldx uses the **C ABI** at every module boundary because it is:

- stable across C, C++, Rust, Zig and JNI;
- free of C++ name mangling and STL layout;
- easy to version with `struct_size` and opaque handles.

## Rules

1. **Fixed-width types** in public headers (`uint32_t`, `int64_t`, `double`).
2. **Opaque handles** instead of exposing implementation structs:
   `typedef struct haldx_ctx haldx_ctx;`.
3. **`struct_size` first** in extensible structs. A consumer sets it to
   `sizeof(type)`; the producer rejects smaller values and ignores unknown
   tail fields.
4. **No exceptions across the boundary.** Catch at the `extern "C"` wrapper and
   return `haldx_status`.
5. **No STL types** (`std::string`, `std::vector`, `std::function`) in public
   headers.
6. **Explicit ownership.** Document who allocates and who frees. Strings
   returned by `haldx_cartridge_*` are owned by the cartridge and stay valid
   until unload/destroy.
7. **Explicit thread-safety.** v0.1 is single-threaded: all calls on a context
   come from the same thread.
8. **Exported symbols only.** `-fvisibility=hidden` plus `HALDX_API` (or
   `HALDX_CARTRIDGE_API` for the cartridge entry points).
9. **Versioning.** `HALD_X_ABI_VERSION` bumps only for incompatible changes;
   additive fields use `struct_size`.

## Example

```c
/* public header */
typedef struct haldx_config {
    uint32_t struct_size;
    haldx_log_fn log;
    void* log_user;
    const char* game_root;
    uint32_t flags;
} haldx_config;
```

```cpp
/* implementation */
extern "C" HALDX_API haldx_ctx* haldx_create(const haldx_config* config) {
    if (config && config->struct_size < sizeof(haldx_config)) return nullptr;
    try {
        /* ... */
    } catch (...) {
        return nullptr;
    }
}
```

The implementation is C++ internally; the symbol and calling convention are C.

## Optional interactive cartridge entry

`haldx_run_interactive(ctx, &exit_code)` resolves the optional
`haldx_cartridge_run(haldx_ctx*)` symbol from the loaded cartridge. It returns
`HALDX_ERR_UNSUPPORTED` when the cartridge only supports the headless
`tick`/`present` loop, so existing cartridges remain compatible.

## Guest ABI vs host ABI

- **Guest x86**: the recompiled code expects `cdecl`/`stdcall`/`thiscall`
  semantics, 32-bit pointers, its own stack and SEH. The lifter/HLE emulate
  this.
- **Host C**: the console and its modules. 64-bit or 32-bit host pointers
  depending on the target; guest addresses stay `uint32_t` offsets.

Never store a host pointer in a guest 32-bit slot.

## Adding a function

- [ ] Fixed-width types, no STL.
- [ ] Opaque structs / `struct_size`.
- [ ] `extern "C"` + `HALD_X_API`.
- [ ] Error code, no exception.
- [ ] Ownership documented.
- [ ] Null/argument validation.
- [ ] Test in `tests/`.
- [ ] ABI version or `struct_size` note if incompatible.
