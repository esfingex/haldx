# NFSU2 cartridge moved

The real Need for Speed: Underground 2 cartridge is a separate project:

```
../nfsu2-haldx
```

It owns the lifted C (`gen/`, gitignored), the per-game hooks, the config and
the cartridge descriptor. `haldx` stays game-agnostic; this directory remains
only as a marker so the console layout is self-explanatory.

Do not add game code, assets or generated C here.

Status: **moved**. See `nfsu2-haldx/docs/ROADMAP.md`.
