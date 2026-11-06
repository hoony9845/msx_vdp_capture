#!/bin/sh
# End-to-end test of the external V9990 with real games on openMSX + GFX9000:
# record.tcl records the V9990 and MSX VDP port accesses and /INT as the slot
# sees it, the replay (--chip v9990) must reproduce openMSX's screenshots.
#
#   tools/test/run_v9990_test.sh [out_dir]
#
# 1. Chase H.Q. V9990 (DiHalt Studio; the release ROM is downloaded, SHA1
#    checked): 90 s of scripted play (msx_v9990's input script), raw
#    screenshots compared dot by dot (tools/test/compare.py), plus the AVI.
# 2. Another World (Edd Biddulph; turbo R + V9990, 384x240 B2 mode), only if
#    the ROM is at $AW_ROM (default: msx_v9990's build-compare/roms/
#    anotherworld.rom): openMSX stretches B2 horizontally, so the pictures go
#    through msx_v9990's calibrated comparator, with the frames around each
#    shot (replay --window).
#
# Needs openMSX 16 and msx_v9990 (../msx_v9990, or $V9990_PROJECT) with its
# build-host, and build-host here.
set -e
HERE=$(cd "$(dirname "$0")" && pwd)
TOP=$(cd "$HERE/../.." && pwd)
V9990=${V9990_PROJECT:-$TOP/../msx_v9990}
OUT=${1:-$TOP/build-test/v9990}
. "$V9990/tools/compare/openmsx_env.sh"
rm -rf "$OUT"; mkdir -p "$OUT"

record() {   # <dir> <machine> <frames> <shot every> <shot options> <extra script> <openMSX args...>
    D=$1; M=$2; F=$3; E=$4; O=$5; X=$6; shift 6
    mkdir -p "$D/ours"
    CAP_EXTRA=$X CAP_RECORD=$D CAP_FRAMES=$F CAP_SHOT_EVERY=$E CAP_PORTS="0x98-0x9B 0x60-0x6F" CAP_INT=wired \
    CAP_VIDEOSOURCE=GFX9000 CAP_SHOT_OPTS="$O" HOME=$OPENMSX_HOME \
    SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy \
        timeout 1800 "$OPENMSX_BIN" -machine "$M" -ext gfx9000 -script "$HERE/record.tcl" "$@" \
        > "$D/openmsx.log" 2>&1
}

# ---- Chase H.Q. ----------------------------------------------------------
ROM=$V9990/build-compare/roms/chasehq_v9990.rom
if [ ! -f "$ROM" ]; then
    mkdir -p "$(dirname "$ROM")"
    curl -sSL -o "$ROM" https://github.com/DiHaltStudio/chasehq-v9990/releases/download/v1.0/chasehq_v9990.rom
fi
echo "1ed319a7df1341a0e9b068c7a6b59dd95f14f3ad  $ROM" | sha1sum -c --quiet
D=$OUT/chasehq
# openMSX counts the frames of both VDPs: 5400 frames are about 50 s
record "$D" C-BIOS_MSX2+ 5400 60 "-raw -doublesize" "$V9990/tools/compare/inputs/chasehq.tcl" \
    -carta "$ROM" -romtype ASCII16
"$TOP/build-host/replay" "$D/trace.txt" "$D/ours" --chip v9990 --avi "$D/capture.avi" --width 512 | tail -1
# frames before ~780 show the V9990's power-on state (undefined on hardware)
python3 "$HERE/compare.py" "$D" 780 | tail -1
python3 "$TOP/tools/avi_decode.py" "$D/capture.avi" "$D/avi" --check "$D/ours" | tail -1

# ---- Another World -------------------------------------------------------
AW_ROM=${AW_ROM:-$V9990/build-compare/roms/anotherworld.rom}
if [ ! -f "$AW_ROM" ]; then
    echo "Another World: ROM not found ($AW_ROM), skipped"
    exit 0
fi
"$V9990/tools/compare/setup_machines.sh" >/dev/null
D=$OUT/anotherworld
record "$D" C-BIOS_turboR_test 14400 120 " " "" -carta "$AW_ROM" -romtype ASCII16 -ext moonsound_nowave
"$TOP/build-host/replay" "$D/trace.txt" "$D/ours" --chip v9990 --window 4 2 | tail -1
# msx_v9990's comparator: its replay's picture layout (.ppm + .size) and
# calibration shots taken with the same openMSX settings
C=$D/compare
mkdir -p "$C/traces" "$C/ours" "$C/openmsx"
python3 - "$D/ours" "$C/ours" <<'EOF'
import glob, os, sys
from PIL import Image
src, dst = sys.argv[1], sys.argv[2]
for f in glob.glob(os.path.join(src, "f*.png")):
    n = os.path.basename(f)[:-4]
    o = Image.open(f).convert("RGB")
    w, h = o.size
    sc = max(1, 640 // w)                       # integer upscale, centred
    vs = 2 if h <= 240 else 1                   # lines doubled up to 240
    img = Image.new("RGB", (640, 480))
    img.paste(o.resize((w * sc, h * vs), Image.NEAREST), ((640 - w * sc) // 2, (480 - h * vs) // 2))
    img.save(os.path.join(dst, n + ".ppm"))
    open(os.path.join(dst, n + ".size"), "w").write(f"{w} {h}\n")
EOF
python3 "$V9990/tools/compare/scenarios.py" "$C/traces" >/dev/null
for c in calibration calib_dots_256 calib_dots_512 calibration_384x240 calib_dots_384 \
         calib_rows_256x212 calib_rows_384x240; do
    "$V9990/build-host/replay" "$C/traces/$c.txt" "$C/ours" >/dev/null
    "$V9990/tools/compare/run_openmsx.sh" "$C/traces/$c.txt" "$C/openmsx" >/dev/null 2>&1
done
# frames before ~900: boot, detection screen and the V9990's power-on state
for f in "$D"/f0*.png; do
    n=$(basename "$f" .png | sed 's/^f0*//')
    [ "${n:-0}" -ge 900 ] && cp "$f" "$C/openmsx/"
done
python3 "$V9990/tools/compare/compare.py" "$C/ours" "$C/openmsx" "$D/report" --window > /dev/null
echo "Another World: $(grep -c '^| f.*OK' "$D/report/report.md") / $(grep -c '^| f' "$D/report/report.md") shots identical (report: $D/report/report.md)"
