# NFSU2 cartridge (placeholder)

This directory will hold the Need for Speed: Underground 2 cartridge when the
guest runtime exists.

Planned contents:

- `gen/` — lifted C from `pcrecomp` (gitignored, generated locally);
- `hooks/` — widescreen, HUD, regional cars, input;
- `haldx.cartridge` — metadata and asset root;
- `cartridge.cpp` — `init`/`tick`/`shutdown` and the guest entry point;
- tests that compare behavior against the Windows host oracle.

No game files, executables or lifted proprietary code are committed here.

Status: **not started**. It depends on v0.4 (guest runtime) and v0.5 (graphics).
