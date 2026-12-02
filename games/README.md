# Games

Each subdirectory is a **cartridge**, not a fork of the console.

A cartridge contains:

- the generated C from the lifter (gitignored, produced locally);
- game-specific hooks and patches;
- a manifest/config with offsets, paths and input mappings;
- a shared library exporting `haldx_cartridge_get_desc`.

It must not contain game assets or proprietary binaries. Users provide their
own legally owned files.

- `demo/` — reference cartridge used by the tests.
- `nfsu2/` — marker only. The real NFSU2 cartridge lives in the separate
  `nfsu2-haldx` project; game code must not be added here.
