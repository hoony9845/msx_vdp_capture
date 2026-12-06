#!/bin/sh
# A ROM (a Geo3D demo, a V9968 game) on the openMSX V9968 fork: the port
# accesses and /INT are recorded with the CPU timing, the replay
# (--chip v9968) must reproduce the fork's screenshots, as in
# run_v9968_test.sh. The ROM must use the cartridge's ports 88h-8Fh, e.g. the
# external builds (the *_EXTERNAL_* ROMs, or tools/v9968_port of msx_v9990).
#
#   tools/test/run_v9968_rom.sh <rom> [out_dir] [frames] [shot every] [romtype]
#
# Default: 3600 frames (60 s), a shot every 120 frames, ASCII16 (Geo3D demos;
# ASCII8 for the V9968 sample demos). The first shots show the BIOS and the
# demo's start, so compare from frame 360.
#
# Found with it: a CPU write to the command registers (R#32 and up) while
# geo3d was between two of its commands went through and was overwritten by
# geo3d later (NIGHT RAVEN drew its background from the wrong place). The
# real geo3d is long finished by then; ours lags behind.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
TOP=$(cd "$HERE/../.." && pwd)
V9990=${V9990_PROJECT:-$TOP/../msx_v9990}
ROM=$(realpath "$1")
OUT=${2:-$TOP/build-test/rom_$(basename "$ROM" | sed 's/\.[^.]*$//')}
FRAMES=${3:-3600}
EVERY=${4:-120}
ROMTYPE=${5:-ASCII16}
. "$V9990/tools/compare/v9968/openmsx_env.sh"
rm -rf "$OUT"; mkdir -p "$OUT/ours"
CAP_RECORD=$OUT CAP_FRAMES=$FRAMES CAP_SHOT_EVERY=$EVERY CAP_PORTS="0x88-0x8F 0x98-0x9B" CAP_INT=wired \
CAP_VIDEOSOURCE=V9968 HOME=$OPENMSX9968_HOME SDL_VIDEODRIVER=${SDL_VIDEODRIVER:-offscreen} \
SDL_AUDIODRIVER=dummy timeout 900 "$OPENMSX9968_BIN" -machine C-BIOS_MSX2+ -ext HRA_V9968 -ext geo3d88 \
    -carta "$ROM" -romtype "$ROMTYPE" -script "$HERE/record.tcl" > "$OUT/openmsx.log" 2>&1 || true
"$TOP/build-host/replay" "$OUT/trace.txt" "$OUT/ours" --chip v9968 --avi "$OUT/capture.avi" | tail -n 2
python3 "$HERE/compare.py" "$OUT" 360 | tail -n 1
cat "$OUT/report.txt" | tail -n 40
