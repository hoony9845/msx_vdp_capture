#!/bin/sh
# End-to-end test: a Z80 program runs in openMSX (C-BIOS MSX2+), its VDP port
# accesses are recorded with their timing, replayed through the cartridge's
# capture pipeline (build-host/replay) and the pictures compared with
# openMSX's screenshots. Also records an AVI and checks it frame by frame,
# then does the same for the C-BIOS MSX1 boot screen (TMS9929, PAL).
#
#   tools/test/run_selftest.sh [out_dir]
#
# Needs openMSX 16 (see ../msx_v9990/tools/compare/openmsx_env.sh) and
# build-host (cmake -S host -B build-host -G Ninja && ninja -C build-host).
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
TOP=$(cd "$HERE/../.." && pwd)
OUT=${1:-$TOP/build-test/selftest}
OPENMSX_ENV=${OPENMSX_ENV:-$TOP/../msx_v9990/tools/compare/openmsx_env.sh}
. "$OPENMSX_ENV"
rm -rf "$OUT"; mkdir -p "$OUT/ours"
python3 "$HERE/gen_selftest.py" "$OUT/program.bin" "$OUT/loader.tcl"
CAP_RECORD="$OUT" CAP_FRAMES=${FRAMES:-420} CAP_SHOT_EVERY=${SHOT_EVERY:-30} CAP_EXTRA="$OUT/loader.tcl" \
HOME=$OPENMSX_HOME SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
    timeout 300 "$OPENMSX_BIN" -machine "${MSX_MACHINE:-C-BIOS_MSX2+}" -script "$HERE/record.tcl" 2>&1 \
    | grep -v -i font || true
"$TOP/build-host/replay" "$OUT/trace.txt" "$OUT/ours" --avi "$OUT/capture.avi"
python3 "$HERE/compare.py" "$OUT" ${FIRST_SHOT:-180}
python3 "$TOP/tools/avi_decode.py" "$OUT/capture.avi" "$OUT/avi" --check "$OUT/ours"

# MSX1 (C-BIOS MSX1, PAL TMS9929): TMS palette, frame length from /INT
OUT1="$OUT/../msx1"
rm -rf "$OUT1"; mkdir -p "$OUT1/ours"
CAP_RECORD="$OUT1" CAP_FRAMES=300 CAP_SHOT_EVERY=60 \
HOME=$OPENMSX_HOME SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
    timeout 120 "$OPENMSX_BIN" -machine C-BIOS_MSX1 -script "$HERE/record.tcl" 2>&1 \
    | grep -v -i font || true
"$TOP/build-host/replay" "$OUT1/trace.txt" "$OUT1/ours"
python3 "$HERE/compare.py" "$OUT1" 60
