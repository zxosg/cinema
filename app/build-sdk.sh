#!/bin/sh
set -eu
sdk=/psion/epoc_cpp_sdk
PATH=/psion/gcc-3.0-psion-98r2-9/bin:$PATH
export PATH
lib=$sdk/epoc32/release/marm/rel
include=$sdk/epoc32/include
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT
cd "$scratch"
tar -xf -

compile()
{
    src=$1
    kind=$2
    arm-epoc-pe-g++ -c -nostdinc -I "$include" \
        -march=armv4t -mapcs-32 -mshort-load-bytes -msoft-float \
        -O2 -fcheck-new -fvtable-thunks \
        -D__SYMBIAN32__ -D__PSISOFT32__ -D__GCC32__ -D__EPOC32__ \
        -D__MARM__ "-D__${kind}__" -DCINEMA_NATIVE_PROBE -DCINEMA_PNT4_PROBE -DNDEBUG "$src" -o "${src%.cpp}.o"
}

link_image()
{
    entry=$1
    shift
    arm-epoc-pe-ld -s -e "$entry" --base-file image.bas -o image.pe "$@"
    arm-epoc-pe-dlltool --as=arm-epoc-pe-as --output-exp image.exp \
        --base-file image.bas "$@"
    arm-epoc-pe-ld -s -e "$entry" -o image.pe image.exp "$@"
}

exec 3>&1
exec 1>&2
set -x
export WINEPREFIX="$scratch/wine" WINEDEBUG=-all
arm-epoc-pe-cpp -I "$include" -I . cinema.rss > cinema.rpp
sed -i '/^# [0-9]/d' cinema.rpp
wine "$sdk/epoc32/tools/rcomp.exe" -oCinema.rsc -hcinema.rsg -icinema.rss -scinema.rpp
grep -q R_CINEMA_MENU cinema.rsg

compile cinema.cpp DLL
compile avi.cpp DLL
compile avi_file.cpp DLL
compile playback_clock.cpp DLL
set -- "$lib/edll.o" cinema.o "$lib/eikon.lib" "$lib/cone.lib" \
    "$lib/apparc.lib" avi.o playback_clock.o "$lib/ws32.lib" "$lib/gdi.lib" "$lib/efsrv.lib" "$lib/euser.lib"
arm-epoc-pe-ld -s --dll -e _E32Dll --base-file cinema.bas -o cinema.pe "$@"
arm-epoc-pe-dlltool --as=arm-epoc-pe-as --def cinema.def \
    --dllname 'Cinema[0f9c2b74].app' --base-file cinema.bas --output-exp cinema.exp "$@"
arm-epoc-pe-ld -s --dll -e _E32Dll -o cinema.pe cinema.exp "$@"
arm-epoc-pe-objdump -p cinema.pe | sed -n '/Ordinal Base/,+13p'
petran cinema.pe Cinema.app -nocall -uid1 0x10000079 -uid2 0x1000006c -uid3 0x0f9c2b74

compile recognizer.cpp DLL
set -- "$lib/edll.o" recognizer.o "$lib/apparc.lib" "$lib/efsrv.lib" "$lib/euser.lib"
arm-epoc-pe-ld -s --dll -e _E32Dll --base-file recognizer.bas -o recognizer.pe "$@"
arm-epoc-pe-dlltool --as=arm-epoc-pe-as --def recognizer.def \
    --dllname 'Cinema[0f9c2b75].rdl' --base-file recognizer.bas --output-exp recognizer.exp "$@"
arm-epoc-pe-ld -s --dll -e _E32Dll -o recognizer.pe recognizer.exp "$@"
petran recognizer.pe Cinema.rdl -nocall -uid1 0x10000079 -uid2 0x1000013e -uid3 0x0f9c2b75

for source in worker.cpp avi.cpp cinepak.cpp msvideo1.cpp palette_render.cpp pcm_alaw.cpp playback_clock.cpp \
    avi_file.cpp avi_playback.cpp indexed_display.cpp pcm_audio.cpp; do
    compile "$source" EXE
done
link_image _E32Startup "$lib/eexe.o" worker.o avi.o cinepak.o msvideo1.o palette_render.o pcm_alaw.o playback_clock.o \
    avi_file.o avi_playback.o indexed_display.o pcm_audio.o "$lib/ws32.lib" \
    "$lib/fbscli.lib" "$lib/gdi.lib" "$lib/efsrv.lib" "$lib/euser.lib"
petran image.pe CinemaPlayer.exe -nocall -stack 0x4000 -heap 0x1000 0x300000 -uid1 0x1000007a -uid2 0 -uid3 0
wine "$sdk/epoc32/tools/bmconv.exe" aif.mbm \
    /c8icon9.bmp /1mask9.bmp /c8icon12.bmp /1mask12.bmp /c8icon24.bmp /1mask24.bmp \
    /c8icon32.bmp /1mask32.bmp /c8icon48.bmp /1mask48.bmp
python3 make-aif.py
wine "$sdk/epoc32/tools/makesis.exe" cinema.pkg Cinema.sis
wineserver -w
tar -cf - Cinema.app Cinema.aif Cinema.rsc CinemaPlayer.exe Cinema.sis Cinema.rdl >&3
