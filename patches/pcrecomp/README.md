# pcrecomp patches for NFSU2 lifting

These 14 patches apply to upstream [pcrecomp](https://github.com/sp00nznet/pcrecomp)
at commit `35548b8` (the baseline documented in `DOC/02-pipeline-lifting.md`).
They add the MMX/SSE/SSE2 lifter, `RECOMP_STRICT_ICALL`, `RECOMP_HOOK`
(needed for the widescreen hooks), `RECOMP_X87_WINDOW` and related fixes.

`scripts/lift_game.sh` applies them automatically into a local `work/`
checkout if your `pcrecomp` directory is a clean `35548b8` clone. If you
already have a patched pcrecomp checkout (for example the one used to
generate the reference lift), pass it with `--pcrecomp` / `NFSU2_PCRECOMP`
and the script uses it as-is.

Manual application:

```bash
git clone https://github.com/sp00nznet/pcrecomp.git ../pcrecomp
git -C ../pcrecomp checkout 35548b8
for p in patches/pcrecomp/*.patch; do
    git -C ../pcrecomp apply "$PWD/$p"
done
```
