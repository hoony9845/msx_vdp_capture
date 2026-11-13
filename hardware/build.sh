#!/bin/sh
# Regenerate the whole KiCad project: schematic -> netlist -> PCB -> route -> zones -> outputs
#
#   ./build.sh            -> msx_vdp_capture/ (KiCad project), fab/ (JLCPCB files), reports/
set -e
cd "$(dirname "$0")"
P=msx_vdp_capture; FAB=fab; REP=reports
python3 gen/gen_project.py $P
python3 gen/gen_schematic.py $P
kicad-cli sch export netlist --format kicadsexpr -o $P/$P.net $P/$P.kicad_sch >/dev/null
(cd gen && PYTHONPATH= python3 gen_pcb.py ../$P ../$P/$P.net)
(cd gen && FR_ARGS="${FR_ARGS:--us hybrid -hr 1:1}" PYTHONPATH= python3 route.py ../$P ${PASSES:-200})
(cd gen && PYTHONPATH= python3 finish_pcb.py ../$P)

# Checks: ERC, DRC with schematic parity (fail on any error)
mkdir -p $REP
kicad-cli sch erc --severity-all --exit-code-violations -o $REP/erc.rpt $P/$P.kicad_sch >/dev/null
kicad-cli pcb drc --schematic-parity --severity-all --exit-code-violations -o $REP/drc.rpt $P/$P.kicad_pcb >/dev/null
grep -E "ERC messages" $REP/erc.rpt
grep -E "^\*\* Found" $REP/drc.rpt

# Fabrication outputs
(cd gen && python3 export_fab.py ../$P ../$FAB)
(cd gen && PYTHONPATH= python3 export_hole_check.py ../$P ../$FAB/${P}_hole_check.pdf)
# copy compensated for a printer that shrinks to 96% (see gen/scale_pdf.sh)
sh gen/scale_pdf.sh $FAB/${P}_hole_check.pdf $FAB/${P}_hole_check_print96.pdf 96 >/dev/null
# 1:1 placement drawings (A4) for printing: front, and back seen from the back
kicad-cli pcb export pdf --layers F.Fab,F.SilkS,F.Mask,Edge.Cuts --include-border-title --black-and-white \
    -o $FAB/${P}_placement_front.pdf $P/$P.kicad_pcb >/dev/null
kicad-cli pcb export pdf --layers B.Fab,B.SilkS,B.Mask,Edge.Cuts --include-border-title --black-and-white --mirror \
    -o $FAB/${P}_placement_back.pdf $P/$P.kicad_pcb >/dev/null
