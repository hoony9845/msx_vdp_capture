#!/bin/sh
# End-to-end test of the external V9968 (+ geo3d): V9968 scenes of
# msx_v9990's tools/compare/v9968/scenarios.py run as Z80 programs
# (gen_v9968_test.py) on the openMSX V9968 fork while record.tcl records the
# V9968 and MSX VDP port accesses and /INT as the slot sees it; the replay
# (--chip v9968) must reproduce the fork's screenshots.
#
#   tools/test/run_v9968_test.sh [out_dir] [scene ...]
#
# Needs the fork (../msx_v9990/tools/compare/v9968/openmsx_env.sh) and
# build-host.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
TOP=$(cd "$HERE/../.." && pwd)
V9990=${V9990_PROJECT:-$TOP/../msx_v9990}
OUT=${1:-$TOP/build-test/v9968}
[ $# -gt 0 ] && shift
SCENES=${*:-"geo3d_wireframe geo3d_faces geo3d_textured v9968_sp3 v9968_lrmm v9968_lfmm v9968_epal
              v9968_commands graphic7 graphic6 text2 hscroll_sp2"}
. "$V9990/tools/compare/v9968/openmsx_env.sh"
rm -rf "$OUT"; mkdir -p "$OUT/scenes"
python3 "$V9990/tools/compare/v9968/scenarios.py" "$OUT/scenes" $SCENES >/dev/null
fail=0
for s in $SCENES; do
    D=$OUT/$s
    mkdir -p "$D/ours"
    python3 "$HERE/gen_v9968_test.py" "$OUT/scenes/$s.txt" "$D/program.bin" "$D/loader.tcl" >/dev/null
    # openMSX counts the frames of both VDPs: 600 frames are about 5 s
    CAP_RECORD=$D CAP_FRAMES=600 CAP_SHOT_EVERY=60 CAP_PORTS="0x88-0x8F 0x98-0x9B" CAP_INT=wired \
    CAP_VIDEOSOURCE=V9968 CAP_EXTRA=$D/loader.tcl \
    HOME=$OPENMSX9968_HOME SDL_VIDEODRIVER=${SDL_VIDEODRIVER:-offscreen} SDL_AUDIODRIVER=dummy \
        timeout 300 "$OPENMSX9968_BIN" -machine C-BIOS_MSX2+ -ext HRA_V9968 -ext geo3d88 \
        -script "$HERE/record.tcl" > "$D/openmsx.log" 2>&1 || true
    "$TOP/build-host/replay" "$D/trace.txt" "$D/ours" --chip v9968 > "$D/replay.txt"
    # the program starts 2 s after power-on: compare from frame 360
    if python3 "$HERE/compare.py" "$D" 360 > /dev/null; then r=OK; else r=FAIL; fail=1; fi
    echo "$s: $r $(tail -1 "$D/report.txt") ($(cat "$D/replay.txt"))"
done
exit $fail
