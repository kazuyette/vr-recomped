#!/bin/sh
# Construit le jeu. Cible : linux (vr_tete, sans fenetre), windows (vr.exe) ou sdl (Linux natif, release/Linux/vr).
#   sh construire.sh linux | windows | sdl
set -e
ICI=$(cd "$(dirname "$0")" && pwd)
R=$ICI/../recomp; T=$ICI/../tgp
DEF="-DAVEC_TGP -DV60_VOLATILE -DV60_ECRITURE -DV60_PCJEU -DV60_SANS_JOURNAL -DVR_BIBLIO"
INC="-I$ICI -I$R -I$T"
O=${O:-$HOME/vrobj}; mkdir -p $O/$1
KIT=${KIT:-$ICI/../../_kit}           # common decomp kit (version, RecompDroid pack writer)
[ -d $ICI/../kit ] && KIT=$ICI/../kit   # public repository: the kit parts it needs are inside
REL=${REL:-$ICI/../release}; mkdir -p $REL
case "$1" in
  linux)   CC=gcc; CXX=g++; SORTIE=$ICI/vr_tete; FRONT="$ICI/vr_tete.c $ICI/vr_gameshare.c"; LIBS="-lm" ;;
  windows) CC=${WINCC:-$HOME/mingw/bin/x86_64-w64-mingw32-clang}; CXX=${WINCXX:-$HOME/mingw/bin/x86_64-w64-mingw32-clang++}; SORTIE=${EXE:-$REL/vr.exe}; FRONT="$ICI/vr_win32.c $ICI/vr_rt.c $ICI/vr_volant.c $KIT/launcher/kit_rdpack.c $KIT/launcher/kit_rdsend.c $ICI/vr_gameshare.c"
           INC="$INC -I$KIT/launcher"
           LIBS="-lopengl32 -lgdi32 -luser32 -lwinmm -lws2_32 -lole32 -luuid -lshell32 -lcomdlg32 -ldinput8 -ldxguid -lcomctl32 -mwindows -static -Wl,--stack,16777216" ;;
  sdl)     # native Linux (SDL2 + OpenGL ES 3): release/Linux/vr. Portable build (glibc 2.29+, libc++ inside) with zig:
           #   SDLCC="python3 -m ziglang cc -target x86_64-linux-gnu.2.31" SDLCXX="... c++ ..." SDLINC="-I<SDL2,GLES3,EGL,KHR headers>"
           #   SDLLIBS="-L/usr/lib/x86_64-linux-gnu -lSDL2 -Wl,--allow-shlib-undefined" O=~/vrobj_zig sh construire.sh sdl
           CC=${SDLCC:-gcc}; CXX=${SDLCXX:-g++}; mkdir -p $REL/Linux; SORTIE=${EXE:-$REL/Linux/vr}
           FRONT="$ICI/vr_sdl.c $ICI/vr_gles.c $ICI/vr_rt.c $ICI/vr_gameshare.c"; DEF="$DEF -DVR_FILS_POSIX"
           INC="$INC ${SDLINC:-$(sdl2-config --cflags)}"; LIBS="${SDLLIBS:-$(sdl2-config --libs)} -lGLESv2 -lEGL -lpthread -lm" ;;
  essai)   CC=${WINCC:-$HOME/mingw/bin/x86_64-w64-mingw32-clang}; CXX=${WINCXX:-$HOME/mingw/bin/x86_64-w64-mingw32-clang++}; SORTIE=$ICI/vr_essai.exe; FRONT="$ICI/vr_tete.c $ICI/vr_gameshare.c"
           DEF="$DEF -DVR_ESSAI"; LIBS="-lws2_32 -static -Wl,--stack,16777216" ;;
  *) echo "cible : linux, windows, sdl ou essai"; exit 1 ;;
esac
# version.h / version.rc from VERSION + project.ini (common kit)
if [ -f $KIT/version/gen_version.py ]; then python3 $KIT/version/gen_version.py --dir $ICI/.. --out $ICI >/dev/null || exit 1; fi
# JEU=tcc: the executable does not contain the translated program (publishable); it compiles
# gen_all_pc.c at start with libtcc (pc/vr_jeu.c). TCC=<folder with libtcc.h and libtcc.a / libtcc.dll.a>
JEUF=
if [ "$JEU" = tcc ]; then
  [ -f "$TCC/libtcc.h" ] || { echo "JEU=tcc: set TCC to a folder with libtcc.h and the libtcc library"; exit 1; }
  O=$O/tcc; mkdir -p $O/$1; rm -f $O/$1/gen.o
  DEF="$DEF -DVR_JEU_EXTERNE"; INC="$INC -I$TCC -I$O/$1"; LIBS="$TCC/${TCCLIB:-libtcc.a} $LIBS"
  [ "$1" = windows ] || [ "$1" = essai ] || LIBS="$LIBS -ldl"
  JEUF="$ICI/vr_jeu.c $ICI/vr_gen.c"
  # the headers the translated C includes, as C strings (put inline before compiling it)
  python3 $ICI/../tools/entetes.py $R/v60hal.h $R/pclog.h $T/tgp.h $O/$1/vr_jeu_entetes.h
# the generated code is huge: compiled once, at -O1 (no heavy optimisation)
elif [ ! -f $O/$1/gen.o ] || [ $R/gen_all_pc.c -nt $O/$1/gen.o ]; then
  $CC ${GENOPT:--O1} -w $DEF $INC -c $R/gen_all_pc.c -o $O/$1/gen.o
fi
for f in $JEUF $R/v60hal.c $R/machine.c $R/pont.c $T/tgp.c $ICI/vr_machine.c $ICI/vr_rendu.c $ICI/vr_distance.c $ICI/vr_reseau.c $ICI/vr_romset.c $FRONT; do
  b=$(basename $f .c)
  $CC -O2 -w $DEF $INC -c $f -o $O/$1/$b.o
done
# carte son : Musashi (68000), ymfm (YM3438, C++), MultiPCM
S=$ICI/son
for f in $S/musashi/m68kcpu.c $S/musashi/m68kops.c $S/musashi/m68kdasm.c $S/musashi/softfloat/softfloat.c; do
  b=$(basename $f .c)
  [ -f $O/$1/$b.o ] || $CC -O2 -w -I$S/musashi -c $f -o $O/$1/$b.o
done
for f in $S/ymfm/ymfm_opn.cpp $S/ymfm/ymfm_adpcm.cpp $S/ymfm/ymfm_ssg.cpp; do
  b=$(basename $f .cpp)
  [ -f $O/$1/$b.o ] || $CXX -O2 -w -std=c++14 -c $f -o $O/$1/$b.o
done
$CXX -O2 -w -std=c++14 -c $S/vr_ym.cpp -o $O/$1/vr_ym.o
$CC -O2 -w -I$S -c $S/vr_son.c -o $O/$1/vr_son.o
$CC -O2 -w -I$S -c $S/vr_mpcm.c -o $O/$1/vr_mpcm.o
# icone et informations de version (windows seulement)
if [ "$1" = windows ]; then
  (cd $ICI/res && ${WINDRES:-$HOME/mingw/bin/x86_64-w64-mingw32-windres} -I$ICI vr.rc -O coff -o $O/$1/vr_res.o)
fi
$CXX -O2 -o $SORTIE $O/$1/*.o $LIBS
echo "construit : $SORTIE"
# release\ : the same exe started as launcher.exe is the launcher; launcher.ini is never overwritten
if [ "$1" = windows ] && [ -z "$EXE" ]; then
  cp $SORTIE $REL/launcher.exe
  [ -f $REL/launcher.ini ] || cp $ICI/../launcher.ini $REL/launcher.ini
  echo "construit : $REL/launcher.exe"
fi
