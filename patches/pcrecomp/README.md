# Parches de pcrecomp para el lift genérico

Estos 14 parches se aplican a [pcrecomp](https://github.com/sp00nznet/pcrecomp)
en el commit `35548b8`. Agregan el lifter MMX/SSE/SSE2, `RECOMP_STRICT_ICALL`,
`RECOMP_HOOK` (necesario para los hooks de juegos), `RECOMP_X87_WINDOW` y
arreglos relacionados.

El driver de lift (`tools/lift/haldx_lift.py`, instalado en
`share/haldx/tools/lift`) los aplica automáticamente en un checkout local de
`work/` si el directorio de `pcrecomp` es un clon limpio de `35548b8`. Si ya
tienes un checkout de pcrecomp parcheado, pásalo con `--pcrecomp` y el driver lo
usa tal cual.

Aplicación manual:

```bash
git clone https://github.com/sp00nznet/pcrecomp.git ../pcrecomp
git -C ../pcrecomp checkout 35548b8
for p in patches/pcrecomp/*.patch; do
    git -C ../pcrecomp apply "$PWD/$p"
done
```
