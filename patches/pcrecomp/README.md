# pcrecomp patches for generic lifting

These 14 patches apply to upstream [pcrecomp](https://github.com/sp00nznet/pcrecomp)
at commit `35548b8`. They add the MMX/SSE/SSE2 lifter, `RECOMP_STRICT_ICALL`,
`RECOMP_HOOK` (needed for game hooks), `RECOMP_X87_WINDOW` and related fixes.

The lift driver (`tools/lift/haldx_lift.py`, installed under
`share/haldx/tools/lift`) applies them automatically into a local `work/`
checkout if your `pcrecomp` directory is a clean `35548b8` clone. If you
already have a patched pcrecomp checkout, pass it with `--pcrecomp` and the
driver uses it as-is.

Manual application:

```bash
git clone https://github.com/sp00nznet/pcrecomp.git ../pcrecomp
git -C ../pcrecomp checkout 35548b8
for p in patches/pcrecomp/*.patch; do
    git -C ../pcrecomp apply "$PWD/$p"
done
```
