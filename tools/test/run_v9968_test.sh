#!/bin/sh
# End-to-end test of the external V9968 (+ geo3d): V9968 scenes of
# msx_v9990's tools/compare/v9968/scenarios.py run as Z80 programs
# (gen_v9968_test.py) on the openMSX V9968 fork while record.tcl records the
# V9968 and MSX VDP port accesses and /INT as the slot sees it; the replay
# (--chip v9968) must reproduce the fork's screenshots.
#
#   tools/test/run_v9968_test.sh [out_dir] [scene ...]
#   BUILTIN=1 tools/test/run_v9968_test.sh ...
#
# BUILTIN=1: the V9968 is the MSX's own VDP at 98h-9Fh (MSX2++ built-in, or
# the cartridge's DIP switch on 98h): a test machine (C-BIOS MSX2+ with the
# fork's V9968 as its VDP, geo3d at 9Dh/9Fh). The replay starts with the MSX
# VDP like the cartridge and changes to the V9968 at 1.2 s (as when the SD
# card is mounted), keeping the state: the C-BIOS logo shots after the
# change must survive.
#
# Needs the fork (../msx_v9990/tools/compare/v9968/openmsx_env.sh) and
# build-host.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
TOP=$(cd "$HERE/../.." && pwd)
V9990=${V9990_PROJECT:-$TOP/../msx_v9990}
OUT=${1:-$TOP/build-test/v9968${BUILTIN:+_builtin}}
[ $# -gt 0 ] && shift
SCENES=${*:-"geo3d_wireframe geo3d_faces geo3d_textured v9968_sp3 v9968_lrmm v9968_lfmm v9968_epal
              v9968_commands graphic7 graphic6 text2 hscroll_sp2"}
. "$V9990/tools/compare/v9968/openmsx_env.sh"
rm -rf "$OUT"; mkdir -p "$OUT/scenes"
python3 "$V9990/tools/compare/v9968/scenarios.py" "$OUT/scenes" $SCENES >/dev/null
if [ -n "$BUILTIN" ]; then
    # C-BIOS MSX2+ with the fork's V9968 as the VDP (ports 98h-9Ch)
    python3 - "$OPENMSX9968_HOME/.openMSX/share/machines" "$OPENMSX16_SHARE/machines/C-BIOS_MSX2+.xml" <<'EOF'
import re, sys
src = open(sys.argv[2]).read()
new = re.sub(r'<VDP id="VDP">.*?</VDP>', """<VDP id="VDP">
      <io base="0x98" num="5" type="O"/>
      <io base="0x98" num="5" type="I"/>
      <version>V9968</version>
      <timing>0</timing>
    </VDP>""", src, flags=re.S)
open(sys.argv[1] + "/C-BIOS_MSX2+_V9968.xml", "w").write(new.replace("<code>MSX2+</code>", "<code>MSX2+ V9968 (test)</code>"))
EOF
    MACHINE="-machine C-BIOS_MSX2+_V9968 -ext geo3d"; PORTS="0x98-0x9F"; GEN="--base 98"
    FRAMES=300; EVERY=30; FIRST=30; VSRC=""
    REPLAY="--chip v9968 --port 98 --switch-at $((3579545 * 12 / 10))"
else
    MACHINE="-machine C-BIOS_MSX2+ -ext HRA_V9968 -ext geo3d88"; PORTS="0x88-0x8F 0x98-0x9B"; GEN=""
    # openMSX counts the frames of both VDPs: 600 frames are about 5 s;
    # the program starts 2 s after power-on: compare from frame 360
    FRAMES=600; EVERY=60; FIRST=360; VSRC=V9968
    REPLAY="--chip v9968"
fi
fail=0
for s in $SCENES; do
    D=$OUT/$s
    mkdir -p "$D/ours"
    python3 "$HERE/gen_v9968_test.py" "$OUT/scenes/$s.txt" "$D/program.bin" "$D/loader.tcl" $GEN >/dev/null
    if [ -n "$VSRC" ]; then export CAP_VIDEOSOURCE=$VSRC; else unset CAP_VIDEOSOURCE; fi
    CAP_RECORD=$D CAP_FRAMES=$FRAMES CAP_SHOT_EVERY=$EVERY CAP_PORTS="$PORTS" CAP_INT=wired \
    CAP_EXTRA=$D/loader.tcl \
    HOME=$OPENMSX9968_HOME SDL_VIDEODRIVER=${SDL_VIDEODRIVER:-offscreen} SDL_AUDIODRIVER=dummy \
        timeout 300 "$OPENMSX9968_BIN" $MACHINE -script "$HERE/record.tcl" > "$D/openmsx.log" 2>&1 || true
    "$TOP/build-host/replay" "$D/trace.txt" "$D/ours" $REPLAY > "$D/replay.txt"
    if python3 "$HERE/compare.py" "$D" $FIRST > /dev/null; then r=OK; else r=FAIL; fail=1; fi
    echo "$s: $r $(tail -1 "$D/report.txt") ($(tail -1 "$D/replay.txt"))"
done
exit $fail
