#!/bin/sh
# Run in the existing Synology SDK container. Source is read from stdin when
# invoked with "-", and the finished E32 image is written to stdout.
set -eu

sdk=/psion/epoc_cpp_sdk
PATH=/psion/gcc-3.0-psion-98r2-9/bin:$PATH
export PATH
lib=$sdk/epoc32/release/marm/rel
scratch=$(mktemp -d)
trap 'rm -rf "$scratch"' EXIT
src=${1:-phase0.cpp}
heap_max=0x100000
if [ "$src" = "--display-tar" ]; then
    tar -xf - -C "$scratch" display.cpp indexed_display.cpp indexed_display.h indexed_scale.h windowed_lcd_surface.h view_options.h palette_render.h
    set -- display.cpp indexed_display.cpp
    name=CinemaDisplay.exe
elif [ "$src" = "--audio-tar" ]; then
    tar -xf - -C "$scratch" audio.cpp pcm_audio.cpp pcm_audio.h pcm_alaw.cpp pcm_alaw.h
    set -- audio.cpp pcm_audio.cpp pcm_alaw.cpp
    name=CinemaAudio.exe
elif [ "$src" = "--play-tar" ]; then
    heap_max=0x300000
    tar -xf - -C "$scratch" stock_palette.h palette_render.cpp player.cpp avi_playback.cpp avi_playback.h avi_file.cpp avi_file.h \
        avi.cpp avi.h cinepak.cpp cinepak.h msvideo1.cpp msvideo1.h video_decoder.h indexed_display.cpp indexed_display.h indexed_scale.h windowed_lcd_surface.h view_options.h palette_render.h \
        pcm_audio.cpp pcm_audio.h pcm_alaw.cpp pcm_alaw.h playback_clock.cpp playback_clock.h smc_probe.h native_tile.h native_packet.h
    set -- palette_render.cpp player.cpp avi_playback.cpp avi_file.cpp avi.cpp cinepak.cpp msvideo1.cpp indexed_display.cpp \
        pcm_audio.cpp pcm_alaw.cpp playback_clock.cpp
    name=CinemaPlay.exe
elif [ "$src" = "-" ]; then
    cat > "$scratch/phase0.cpp"
    set -- phase0.cpp
    name=CinemaPhase0.exe
else
    cp "$src" "$scratch/phase0.cpp"
    set -- phase0.cpp
    name=CinemaPhase0.exe
fi
cd "$scratch"

# Match the installed SDK's MARM release ABI and E32 startup recipe.
set -x
for source do
    arm-epoc-pe-g++ -c -nostdinc -I "$sdk/epoc32/include" \
        -march=armv4t -mapcs-32 -mshort-load-bytes -msoft-float \
        -O2 -fcheck-new -fvtable-thunks \
        -D__SYMBIAN32__ -D__PSISOFT32__ -D__GCC32__ -D__EPOC32__ \
        -D__MARM__ -D__EXE__ -DNDEBUG "$source" -o "${source%.cpp}.o" >&2
done
set -- "$lib/eexe.o" ./*.o "$lib/ws32.lib" "$lib/fbscli.lib" \
    "$lib/gdi.lib" "$lib/efsrv.lib" "$lib/euser.lib"
arm-epoc-pe-ld -s -e _E32Startup --base-file phase0.bas -o phase0.pe "$@" >&2
arm-epoc-pe-dlltool --as=arm-epoc-pe-as --output-exp phase0.exp \
    --base-file phase0.bas "$@" >&2
arm-epoc-pe-ld -s -e _E32Startup -o phase0.pe phase0.exp "$@" >&2
set --
if [ "$src" = "--play-tar" ]; then
    set -- -stack 0x4000
fi
petran phase0.pe "$name" -nocall "$@" -heap 0x1000 "$heap_max" -uid1 0x1000007a -uid2 0 -uid3 0 >&2
python3 -c 'import struct, sys; from pathlib import Path
image = Path(sys.argv[1]).read_bytes()
assert len(image) >= 124 and image[16:20] == b"EPOC"
assert struct.unpack_from("<3I", image) == (0x1000007a, 0, 0)' "$name"
cat "$name"
