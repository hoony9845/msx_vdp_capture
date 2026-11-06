"""
Generate the PCB (placement, outline, silkscreen, rule areas) from the
netlist exported from the schematic. Routing is done afterwards by
route.py (Freerouting) and zones are filled by finish_pcb.py.

    python3 gen_pcb.py <project_dir> <netlist.net>
"""
import os
import sys
import uuid

sys.path.insert(0, "/usr/lib/python3.8/site-packages")
import pcbnew  # noqa: E402

import design  # noqa: E402
from sexp import find_all, parse, unquote  # noqa: E402

proj_dir, netlist_path = sys.argv[1], sys.argv[2]
pcb_path = os.path.join(proj_dir, design.PROJECT + ".kicad_pcb")
lib_dir = os.path.join(proj_dir, design.LIB + ".pretty")
KICAD_FP = "/usr/share/kicad/footprints"

MM = pcbnew.FromMM


def V(x, y):
    return pcbnew.VECTOR2I(MM(x), MM(y))


# ---------------------------------------------------------------------------
# Board geometry (mm). Fingers follow the cartridge PCB of costarc's
# MSX-Protoboard ("MSX_CART_SW_Official"), which is known to fit real slots;
# outline and shell-post holes follow MSXLegend's KC MSX FLASH V3 (made for
# the Overrich Konami-style cartridge case), aligned on the finger edge.
# ---------------------------------------------------------------------------
EDGE_PIN1_X = 105.682        # x of pins 1/2; pins 49/50 at 105.682 - 24 * 2.54
FINGER_Y = 78.808            # finger centre line
FINGER_W, FINGER_L = 1.5, 8.0

BOARD_BOTTOM = FINGER_Y + FINGER_L / 2   # fingers run right up to the bottom edge


def _corner(cx, cy, a0, a1, r=1.0, n=6):
    """Points of a rounded tongue corner (centre cx, cy), angles in degrees."""
    import math
    return [(round(cx + r * math.cos(math.radians(a0 + (a1 - a0) * i / n)), 4),
             round(cy + r * math.sin(math.radians(a0 + (a1 - a0) * i / n)), 4)) for i in range(n + 1)]


BOARD_TOP = 18.038
BOARD_LEFT, BOARD_RIGHT = 19.602, 120.692
TONGUE_TOP = 70.918
TONGUE_LEFT, TONGUE_RIGHT = 42.812, 107.597
OUTLINE = (
    [(BOARD_LEFT, BOARD_TOP), (BOARD_RIGHT, BOARD_TOP), (BOARD_RIGHT, TONGUE_TOP), (TONGUE_RIGHT, TONGUE_TOP)]
    + _corner(TONGUE_RIGHT - 1.0, BOARD_BOTTOM - 1.0, 0, 90)     # tongue bottom-right, R1
    + _corner(TONGUE_LEFT + 1.0, BOARD_BOTTOM - 1.0, 90, 180)    # tongue bottom-left, R1
    + [(TONGUE_LEFT, TONGUE_TOP), (30.112, TONGUE_TOP), (30.112, 59.567), (BOARD_LEFT, 59.567)]
)
HOLES = [(46.862, 61.318, 2.18),     # H2 (cartridge-shell post, 4.36mm cutout)
         (103.062, 66.718, 2.18)]    # H1
TONGUE = [(TONGUE_LEFT, TONGUE_TOP), (TONGUE_RIGHT, TONGUE_TOP), (TONGUE_RIGHT, BOARD_BOTTOM), (TONGUE_LEFT, BOARD_BOTTOM)]


def write_core2350b_footprint():
    """Waveshare Core2350B: 64 holes on a 10x10 2.54mm grid (outer two rings),
    four 2x8 headers in a pinwheel. Pads 1-16 = P1 (left), 17-32 = P2 (top),
    33-48 = P3 (bottom), 49-64 = P4 (right), unrotated, seen from the top."""
    os.makedirs(lib_dir, exist_ok=True)
    u = lambda: str(uuid.uuid4())
    font = "(effects (font (size 1 1) (thickness 0.15)))"
    lines = [
        '(footprint "Waveshare_Core2350B" (version 20240108) (generator "pcbnew") (generator_version "8.0") (layer "F.Cu")',
        '  (descr "Waveshare Core2350B RP2350B core board, 25.4x25.4mm, 64 pins on a 2.54mm grid '
        '(four 2x8 headers). https://www.waveshare.com/wiki/Core2350B0")',
        '  (tags "RP2350B Waveshare core board module")',
        f'  (property "Reference" "M1" (at 0 -14.2 0) (layer "F.SilkS") (uuid "{u()}") {font})',
        f'  (property "Value" "Waveshare_Core2350B" (at 0 14.2 0) (layer "F.Fab") (uuid "{u()}") {font})',
        f'  (property "Footprint" "" (at 0 0 0) (layer "F.Fab") (hide yes) (uuid "{u()}") {font})',
        f'  (property "Datasheet" "" (at 0 0 0) (layer "F.Fab") (hide yes) (uuid "{u()}") {font})',
        f'  (property "Description" "" (at 0 0 0) (layer "F.Fab") (hide yes) (uuid "{u()}") {font})',
        '  (attr through_hole)',
    ]
    for header in range(4):
        for i in range(16):
            n = header * 16 + i + 1
            k, odd = i // 2, (i % 2 == 0)
            if header == 0:   # P1 left
                c, r = (0 if odd else 1), k
            elif header == 1:  # P2 top
                c, r = 9 - k, (0 if odd else 1)
            elif header == 2:  # P3 bottom
                c, r = k, (9 if odd else 8)
            else:              # P4 right
                c, r = (9 if odd else 8), 9 - k
            x, y = (c - 4.5) * 2.54, (r - 4.5) * 2.54
            shape = "rect" if i == 0 else "circle"
            lines.append(f'  (pad "{n}" thru_hole {shape} (at {x:.3f} {y:.3f}) (size 1.7 1.7) (drill 1.0) '
                         f'(layers "*.Cu" "*.Mask") (remove_unused_layers no) (uuid "{u()}"))')
    for layer, h, w in (("F.Fab", 12.7, 0.1), ("F.SilkS", 13.0, 0.12), ("F.CrtYd", 13.2, 0.05)):
        lines.append(f'  (fp_rect (start -{h} -{h}) (end {h} {h}) (stroke (width {w}) (type default)) '
                     f'(fill none) (layer "{layer}") (uuid "{u()}"))')
    for txt, x, y in (("P1", -9.5, 0), ("P2", 0, -9.5), ("P3", 0, 9.5), ("P4", 9.5, 0)):
        lines.append(f'  (fp_text user "{txt}" (at {x} {y} 0) (layer "F.Fab") (uuid "{u()}") {font})')
    lines.append(f'  (fp_text user "Core2350B" (at 0 0 0) (layer "F.Fab") (uuid "{u()}") {font})')
    lines.append(")")
    with open(os.path.join(lib_dir, "Waveshare_Core2350B.kicad_mod"), "w") as f:
        f.write("\n".join(lines) + "\n")


def write_edge_footprint():
    """MSX edge connector: odd pins on B.Cu, even on F.Cu, pin 1/2 on the right
    when viewed from the front. Pin 44 (SW1) is 1mm shorter at the edge side."""
    os.makedirs(lib_dir, exist_ok=True)
    u = lambda: str(uuid.uuid4())
    font = "(effects (font (size 1 1) (thickness 0.15)))"
    lines = [
        '(footprint "MSX_Cartridge_Edge" (version 20240108) (generator "pcbnew") (generator_version "8.0") (layer "F.Cu")',
        '  (descr "MSX cartridge edge connector, 50 contacts, 2.54mm pitch. Odd pins on B.Cu, even pins on F.Cu, '
        'pins 1/2 on the right seen from the component side. Order with gold fingers + 45 deg bevel.")',
        '  (tags "MSX cartridge edge connector")',
        f'  (property "Reference" "J1" (at -34 -3 0) (layer "F.SilkS") (uuid "{u()}") {font})',
        f'  (property "Value" "MSX_Cartridge_Edge" (at 0 6 0) (layer "F.Fab") (uuid "{u()}") {font})',
        f'  (property "Footprint" "" (at 0 0 0) (layer "F.Fab") (hide yes) (uuid "{u()}") {font})',
        f'  (property "Datasheet" "" (at 0 0 0) (layer "F.Fab") (hide yes) (uuid "{u()}") {font})',
        f'  (property "Description" "" (at 0 0 0) (layer "F.Fab") (hide yes) (uuid "{u()}") {font})',
        '  (attr exclude_from_pos_files exclude_from_bom allow_missing_courtyard)',
    ]
    for n in range(1, 51):
        k = (n - 1) // 2
        x = (12 - k) * 2.54
        layer = '"B.Cu" "B.Mask"' if n % 2 else '"F.Cu" "F.Mask"'
        length, y = (FINGER_L - 1.0, -0.5) if n == 44 else (FINGER_L, 0.0)
        lines.append(f'  (pad "{n}" connect rect (at {x:.3f} {y}) (size {FINGER_W} {length}) '
                     f'(layers {layer}) (uuid "{u()}"))')
    # pin markers on the silkscreen above the fingers
    for txt, x, layer, mirror in (("2", 30.48, "F.SilkS", ""), ("50", -30.48, "F.SilkS", ""),
                                  ("1", 30.48, "B.SilkS", " (justify mirror)"),
                                  ("49", -30.48, "B.SilkS", " (justify mirror)")):
        lines.append(f'  (fp_text user "{txt}" (at {x} -5.6 0) (layer "{layer}") (uuid "{u()}") '
                     f'(effects (font (size 1 1) (thickness 0.15)){mirror}))')
    lines.append(f'  (fp_rect (start -31.5 -4.2) (end 31.5 4.2) (stroke (width 0.05) (type default)) '
                 f'(fill none) (layer "F.CrtYd") (uuid "{u()}"))')
    lines.append(")")
    with open(os.path.join(lib_dir, "MSX_Cartridge_Edge.kicad_mod"), "w") as f:
        f.write("\n".join(lines) + "\n")


# ---------------------------------------------------------------------------
# Placement: ref -> (x, y, rotation_deg)   (all parts on the front side)
#
#   top edge  : [LEDs, micro SD behind them on the back] [SW1 SHOT] [SW2 REC]
#   middle    : Core2350B (left), SD pull-ups + 3.3V regulator below the LEDs
#   above the fingers: the three bus buffers
# ---------------------------------------------------------------------------
# 12mm switches rotated 270 deg: the 12.5mm pad pitch runs vertically, so
# two switches fit side by side (courtyards 14.5 wide); the GND pads (pin 2)
# are the left column
SW_CENTRE = {"SW1": (85.0, 26.3), "SW2": (99.7, 26.3)}     # body centres
# LEDs: cathodes towards the top edge, chained to SW1's GND pad by one track
# (finish_pcb.py); a routing channel stays free next to the module
LED_X = (68.0, 70.4, 72.8)
VDP_LED_X = (26.0, 28.4, 30.8)                  # MSX, V9968, V9990 (top left)
LED_Y, LED_R_Y = 20.6, 25.2
PLACE = {
    "J1": (EDGE_PIN1_X - 12 * 2.54, FINGER_Y, 0),
    # Waveshare Core2350B, rotated so P2 (VBUS/3V3, unused USB/SWD) faces the
    # left edge, P1 (GP0-14: address/data) faces the bus buffers, P3 (control,
    # CLOCK) faces right and P4 (SD, buttons, LEDs) the top edge.
    "M1": (50.0, 36.0, 90),          # footprint origin = module centre
    "U2": (60.0, 62.0, 90),          # data D0-D7, above the D fingers
    "U1": (76.0, 62.0, 90),          # address A0-A7
    "U3": (92.0, 62.0, 90),          # control, CLOCK
    "D1": (31.0, 40.0, 0),           # MSX +5V -> module VBUS (left of the module)
    "C4": (31.0, 36.5, 0),           # +5V bulk
    "C5": (35.0, 43.62, 180),        # +3V3 bulk, fed by a fixed track from the 3V3 pin
    # micro SD on the BACK, behind the LEDs, roughly in the middle of the
    # board width; card slot at the top edge, shield tabs 0.3mm from it
    "J2": (71.0, 26.8, 180),
    "U4": (84.0, 41.0, 0),           # SD 3.3V regulator
    "C6": (87.6, 41.0, 90),          # its input (VBUS)
    "C7": (84.0, 45.0, 0),           # its output
    "C8": (78.6, 44.0, 270),         # SD decoupling, GND pad down
}
BACK = {"J2"}                        # parts mounted on the back side
# audio input: jack at the top-right edge (rotated so the plug enters from the
# top), the ADC and its parts below it
PLACE.update({
    # SJ1-3523N (THT), rotated 180 so the snout points up: snout 0.5mm over
    # the edge, tip pin at the left (x - 5), ring pin at the right (x + 5)
    "J3": (113.9, 18.038 + 5.8, 180),
    "C11": (115.3, 36.0, 270),       # L coupling (jack tip), jack side up
    "C12": (117.5, 36.0, 270),       # R coupling (jack ring)
    "U5": (111.0, 43.0, 0),          # PCM1808, VINL/VINR at the top right
    # next to their pins, signal pad towards the ADC, GND via outwards; the
    # short power connections are fixed tracks (adc_power_tracks)
    "C13": (105.2, 40.2, 180),       # VREF 10u       -> pin 1
    "C16": (105.2, 42.6, 180),       # +5V_A 100n     -> pin 3
    "C15": (101.0, 45.4, 270),       # +5V_A 10u
    "R10": (99.0, 45.4, 90),         # +5V -> +5V_A (top pad)
    "C17": (116.8, 43.0, 0),         # VDD 100n at the MD0/MD1 (+3V3) side
    "R11": (104.5, 50.0, 0),         # SCKI series resistor
})


def adc_power_tracks(board, fps, add_track):
    """Fixed short tracks around the PCM1808 (0.65mm pitch): VREF and +5V_A
    to their capacitors, +5V_A on to C15/R10, VDD (pin 4) under the body to
    the +3V3 pins 10/11 and C17."""
    def pad(ref, num):
        p = next(q for q in fps[ref].Pads() if q.GetNumber() == num)
        return (pcbnew.ToMM(p.GetPosition().x), pcbnew.ToMM(p.GetPosition().y)), p.GetNet()
    (c13, vref), (p1, _) = pad("C13", "1"), pad("U5", "1")
    add_track(board, c13, (p1[0] - 1.15, p1[1]), vref, 0.25)
    add_track(board, (p1[0] - 1.15, p1[1]), p1, vref, 0.25)
    (c16, v5a), (p3, _) = pad("C16", "1"), pad("U5", "3")
    add_track(board, c16, (c16[0] + 0.25, p3[1]), v5a, 0.25)
    add_track(board, (c16[0] + 0.25, p3[1]), p3, v5a, 0.25)
    (r10, _), (c15, _) = pad("R10", "2"), pad("C15", "1")
    x = c16[0] - 0.25                            # leave room for SCKI/LRCK
    add_track(board, c16, (x, c16[1]), v5a, 0.3)
    add_track(board, (x, c16[1]), (x, c15[1]), v5a, 0.3)
    add_track(board, (x, c15[1]), r10, v5a, 0.3)
    (p4, v33), (p10, _), (p11, _), (c17, _) = pad("U5", "4"), pad("U5", "10"), pad("U5", "11"), pad("C17", "1")
    add_track(board, p4, p11, v33, 0.25)         # under the body
    add_track(board, p11, c17, v33, 0.25)
    add_track(board, (p10[0] + 0.5, p10[1]), (p11[0] + 0.5, p11[1]), v33, 0.25)
# clock resistor first (nearest the module), then the SD pull-ups
for i, ref in enumerate(["R6", "R1", "R2", "R3", "R4", "R5"]):
    PLACE[ref] = (67.5 + 2.2 * i, 40.0, 90)
for i, x in enumerate(LED_X):
    PLACE[f"D{2 + i}"] = (x, LED_Y, 270)             # STAT, REC, SD; cathode up
    PLACE[f"R{7 + i}"] = (x, LED_R_Y, 90)            # LED side up
for i, x in enumerate(VDP_LED_X):
    PLACE[f"D{5 + i}"] = (x, LED_Y, 270)             # MSX, V9968, V9990; cathode up
    PLACE[f"R{12 + i}"] = (x, LED_R_Y, 90)
for ref, (cx, cy) in SW_CENTRE.items():
    PLACE[ref] = (cx + 2.5, cy - 6.25, 270)          # footprint origin = pin 1 (rotated)
# Decoupling caps: next to each IC's VCC pin
DECOUPLE = {"C1": "U1", "C2": "U2", "C3": "U3"}


def load_netlist(path):
    root = parse(open(path).read())[0]
    comps = {}
    for c in find_all(root, "comp"):
        get = lambda k: next((x for x in c if isinstance(x, list) and x[0] == k), None)
        ref = unquote(get("ref")[1])
        fields = {}
        f = get("fields")
        if f:
            for fl in f[1:]:
                if isinstance(fl, list) and len(fl) > 2:
                    fields[unquote(fl[1][1])] = unquote(fl[2])
        comps[ref] = dict(value=unquote(get("value")[1]), footprint=unquote(get("footprint")[1]),
                          tstamp=unquote(get("tstamps")[1]), fields=fields)
    nets = {}
    for n in find_all(root, "net"):
        name = unquote(next(x for x in n if isinstance(x, list) and x[0] == "name")[1])
        nodes = []
        for nd in find_all(n, "node"):
            g = {x[0]: unquote(x[1]) for x in nd[1:] if isinstance(x, list)}
            nodes.append((g["ref"], g["pin"]))
        nets[name] = nodes
    return comps, nets


def load_footprint(fpid):
    lib, name = fpid.split(":")
    path = lib_dir if lib == design.LIB else os.path.join(KICAD_FP, lib + ".pretty")
    fp = pcbnew.FootprintLoad(path, name)
    if fp is None:
        raise SystemExit(f"footprint not found: {fpid}")
    fp.SetFPID(pcbnew.LIB_ID(lib, name))
    if lib != design.LIB:
        # some library parts (CUI SJ1-3523N) carry their own board-edge notch
        # on Edge.Cuts and are excluded from the BOM; the outline here is ours
        # and every standard-library part goes into the BOM
        for item in list(fp.GraphicalItems()):
            if item.GetLayer() == pcbnew.Edge_Cuts:
                fp.Remove(item)
        fp.SetExcludedFromBOM(False)
    return fp


def add_segment(board, a, b, layer=pcbnew.Edge_Cuts, width=0.1):
    s = pcbnew.PCB_SHAPE(board)
    s.SetShape(pcbnew.SHAPE_T_SEGMENT)
    s.SetStart(V(*a))
    s.SetEnd(V(*b))
    s.SetLayer(layer)
    s.SetWidth(MM(width))
    board.Add(s)


def add_circle(board, c, r, layer=pcbnew.Edge_Cuts, width=0.1):
    s = pcbnew.PCB_SHAPE(board)
    s.SetShape(pcbnew.SHAPE_T_CIRCLE)
    s.SetCenter(V(*c))
    s.SetEnd(V(c[0] + r, c[1]))
    s.SetLayer(layer)
    s.SetWidth(MM(width))
    board.Add(s)


def add_text(board, txt, x, y, size=1.0, layer=pcbnew.F_SilkS, angle=0, bold=False):
    t = pcbnew.PCB_TEXT(board)
    t.SetText(txt)
    t.SetPosition(V(x, y))
    t.SetLayer(layer)
    t.SetTextSize(pcbnew.VECTOR2I(MM(size), MM(size)))
    t.SetTextThickness(MM(max(0.15, size * (0.2 if bold else 0.15))))
    t.SetTextAngleDegrees(angle)
    if layer in (pcbnew.B_SilkS, pcbnew.B_Cu):
        t.SetMirrored(True)
    board.Add(t)


def add_rule_area(board, pts, layers, no_vias=True, no_tracks=False, no_pour=True, name=""):
    z = pcbnew.ZONE(board)
    z.SetIsRuleArea(True)
    z.SetDoNotAllowVias(no_vias)
    z.SetDoNotAllowTracks(no_tracks)
    z.SetDoNotAllowCopperPour(no_pour)
    z.SetDoNotAllowPads(False)
    z.SetDoNotAllowFootprints(False)
    ls = pcbnew.LSET()
    for l in layers:
        ls.AddLayer(l)
    z.SetLayerSet(ls)
    z.SetZoneName(name)
    outline = z.Outline()
    outline.NewOutline()
    for p in pts:
        outline.Append(MM(p[0]), MM(p[1]))
    board.Add(z)


def main():
    write_edge_footprint()
    write_core2350b_footprint()
    comps, nets = load_netlist(netlist_path)

    board = pcbnew.NewBoard(pcb_path)
    ds = board.GetDesignSettings()
    ds.SetBoardThickness(MM(1.6))
    board.SetCopperLayerCount(2)

    net_items = {}
    for name in nets:
        ni = pcbnew.NETINFO_ITEM(board, name)
        board.Add(ni)
        net_items[name] = ni

    fps = {}
    for ref, c in comps.items():
        fp = load_footprint(c["footprint"])
        fp.SetReference(ref)
        fp.SetValue(c["value"])
        fp.SetPath(pcbnew.KIID_PATH("/" + c["tstamp"]))
        fp.SetSheetname("Root")
        fp.SetSheetfile(design.PROJECT + ".kicad_sch")
        if "MPN" in c["fields"]:
            fp.SetField("MPN", c["fields"]["MPN"])
            fp.GetFieldByName("MPN").SetVisible(False)
        board.Add(fp)
        fps[ref] = fp

    for name, nodes in nets.items():
        for ref, pin in nodes:
            for pad in fps[ref].Pads():
                if pad.GetNumber() == pin:
                    pad.SetNet(net_items[name])

    for ref, (x, y, rot) in PLACE.items():
        fps[ref].SetPosition(V(x, y))
        fps[ref].SetOrientationDegrees(rot)
        if ref in BACK:
            fps[ref].Flip(fps[ref].GetPosition(), True)     # mirror left-right: slot stays at the top edge

    # decoupling caps just outside the VCC pin of their IC
    vcc_pin = {"U1": "20", "U2": "20", "U3": "20"}
    for cref, uref in DECOUPLE.items():
        pad = next(p for p in fps[uref].Pads() if p.GetNumber() == vcc_pin[uref])
        px, py = pcbnew.ToMM(pad.GetPosition().x), pcbnew.ToMM(pad.GetPosition().y)
        fps[cref].SetPosition(V(px + 1.0, py - 3.2))
        fps[cref].SetOrientationDegrees(0)

    # Reference designators: small; rows of small parts get them beside the parts
    for ref, fp in fps.items():
        t = fp.Reference()
        t.SetTextSize(pcbnew.VECTOR2I(MM(0.8), MM(0.8)))
        t.SetTextThickness(MM(0.15))
        if ref == "M1":
            fp.Value().SetVisible(False)        # own silkscreen label is placed instead
        if ref in ("R1", "R2", "R3", "R4", "R5", "R6"):
            x, y, _ = PLACE[ref]
            t.SetPosition(V(x, y + (2.6 if ref != "R5" else -2.6)))   # R5: C8 is below it
            t.SetTextAngleDegrees(90)
        if ref in ("D2", "D3", "D4", "R7", "R8", "R9", "D5", "D6", "D7", "R12", "R13", "R14"):
            t.SetVisible(False)                 # the LED labels sit there
        if ref in ("C13", "C15", "C16"):
            t.SetVisible(False)                 # no room in the ADC column
            continue
        if ref in ("C6", "C8", "C11", "C12", "R10"):
            x, y, _ = PLACE[ref]
            t.SetPosition(V(x, y + 2.8))
            t.SetTextAngleDegrees(90)
        if ref in ("SW1", "SW2"):
            cx, cy = SW_CENTRE[ref]
            t.SetPosition(V(cx, cy + 3.0))
            fp.Value().SetVisible(False)

    # outline + holes
    for a, b in zip(OUTLINE, OUTLINE[1:] + OUTLINE[:1]):
        add_segment(board, a, b)
    for x, y, r in HOLES:
        add_circle(board, (x, y), r)

    # keep copper 0.3mm+ away from the cartridge-shell holes (Freerouting does
    # not apply the board-edge clearance to them)
    import math
    for x, y, r in HOLES:
        pts = [(x + (r + 0.45) * math.cos(a * math.pi / 12), y + (r + 0.45) * math.sin(a * math.pi / 12))
               for a in range(24)]
        add_rule_area(board, pts, [pcbnew.F_Cu, pcbnew.B_Cu], no_tracks=True, name="hole_keepout")

    # Temporary keepouts (removed by finish_pcb.py) reserving room for the GND
    # finger stubs (pins 41/43, B.Cu) up to the pour.
    import pcb_helpers
    # module inner-ring GND escapes (tracks added by finish_pcb.py)
    for k, (pad, mid, end) in enumerate(pcb_helpers.module_inner_gnd_paths(board)):
        x0, x1 = sorted((mid[0], end[0]))
        add_rule_area(board, [(x0 - 0.45, mid[1] - 0.45), (x1 + 0.45, mid[1] - 0.45),
                              (x1 + 0.45, mid[1] + 0.45), (x0 - 0.45, mid[1] + 0.45)],
                      [pcbnew.F_Cu], no_tracks=True, no_pour=False, name=f"tmp_m1_gnd_{k}")
        add_rule_area(board, [(end[0] - 0.45, end[1] - 0.45), (end[0] + 0.45, end[1] - 0.45),
                              (end[0] + 0.45, end[1] + 0.45), (end[0] - 0.45, end[1] + 0.45)],
                      [pcbnew.B_Cu], no_tracks=True, no_pour=False, name=f"tmp_m1_gnd_b_{k}")
    # LED cathodes -> SW1 GND pad (track added by finish_pcb.py)
    gy = LED_Y - 1.05
    add_rule_area(board, [(LED_X[0] - 0.6, gy - 0.5), (SW_CENTRE["SW1"][0] - 2.5, gy - 0.5),
                          (SW_CENTRE["SW1"][0] - 2.5, gy + 0.5), (LED_X[0] - 0.6, gy + 0.5)],
                  [pcbnew.F_Cu], no_tracks=True, no_pour=False, name="tmp_led_gnd")
    for pin in (41, 43):
        x = EDGE_PIN1_X - ((pin - 1) // 2) * 2.54
        add_rule_area(board, [(x - 0.9, 69.5), (x + 0.9, 69.5), (x + 0.9, 75.0), (x - 0.9, 75.0)],
                      [pcbnew.B_Cu], no_tracks=True, no_pour=False, name=f"tmp_gnd_finger_{pin}")

    import pcb_helpers
    adc_power_tracks(board, fps, pcb_helpers.add_track)

    # The module's 3V3 pin is on the inner ring; power-width tracks cannot
    # pass between the outer-ring pins (0.84mm gap). Leave with 0.3mm
    # between two rows of pins to C5 just outside the module.
    p3 = next(p for p in fps["M1"].Pads() if p.GetNetname() == "+3V3")
    c5 = next(p for p in fps["C5"].Pads() if p.GetNetname() == "+3V3")
    ax, ay = pcbnew.ToMM(p3.GetPosition().x), pcbnew.ToMM(p3.GetPosition().y)
    cx, cy = pcbnew.ToMM(c5.GetPosition().x), pcbnew.ToMM(c5.GetPosition().y)
    pcb_helpers.add_track(board, (ax, ay), (ax, cy), p3.GetNet(), 0.3)
    pcb_helpers.add_track(board, (ax, cy), (cx, cy), p3.GetNet(), 0.3)

    # reserve the GND fan-out stubs/vias (added by finish_pcb.py)
    import pcb_helpers
    other_pads = [p for f in board.GetFootprints() for p in f.Pads() if p.GetNetname() != "GND"]
    for i, (pad, via, layer) in enumerate(pcb_helpers.gnd_fanout_points(board)):
        other = pcbnew.B_Cu if layer == pcbnew.F_Cu else pcbnew.F_Cu
        px, py = pcbnew.ToMM(pad.x), pcbnew.ToMM(pad.y)
        vx, vy = pcbnew.ToMM(via.x), pcbnew.ToMM(via.y)
        # fine-pitch neighbours (TSSOP): a narrow reservation, or it would
        # cover the pads next to the GND pin
        fine = any((q.GetPosition() - pad).EuclideanNorm() < pcbnew.FromMM(0.8) for q in other_pads)
        h = 0.25 if fine else 0.45
        add_rule_area(board, [(min(px, vx) - h, min(py, vy) - h), (max(px, vx) + h, min(py, vy) - h),
                              (max(px, vx) + h, max(py, vy) + h), (min(px, vx) - h, max(py, vy) + h)],
                      [layer], no_tracks=True, no_pour=False, name=f"tmp_fanout_{i}")
        hv = 0.45                                  # the via itself: full clearance, both sides
        add_rule_area(board, [(vx - hv, vy - hv), (vx + hv, vy - hv), (vx + hv, vy + hv), (vx - hv, vy + hv)],
                      [pcbnew.F_Cu, pcbnew.B_Cu], no_tracks=True, no_pour=False, name=f"tmp_fanout_b_{i}")

    # Gold fingers may only be entered from above: no tracks between the
    # fingers, beside the outer fingers, or below their ends.
    both = [pcbnew.F_Cu, pcbnew.B_Cu]
    top = FINGER_Y - FINGER_L / 2 - 0.3
    for k in range(24):
        gx = EDGE_PIN1_X - 2.54 * k - 1.27
        add_rule_area(board, [(gx - 0.3, top), (gx + 0.3, top), (gx + 0.3, 84.5), (gx - 0.3, 84.5)],
                      both, no_tracks=True, name=f"finger_gap_{k}")
    for x0, x1 in ((EDGE_PIN1_X + 1.05, 109.0), (41.0, EDGE_PIN1_X - 24 * 2.54 - 1.05)):
        add_rule_area(board, [(x0, top), (x1, top), (x1, 84.5), (x0, 84.5)],
                      both, no_tracks=True, name="finger_side")
    bottom = FINGER_Y + FINGER_L / 2 + 0.1
    add_rule_area(board, [(41.0, bottom), (109.0, bottom), (109.0, 84.5), (41.0, 84.5)],
                  both, no_tracks=True, name="finger_tips")

    # no vias and no copper pour on the gold-finger tongue (both sides)
    add_rule_area(board, TONGUE, [pcbnew.F_Cu, pcbnew.B_Cu], name="gold_fingers")

    # silkscreen
    for (cx, cy), label in zip(SW_CENTRE.values(), ("SHOT", "REC")):
        add_text(board, label, cx, cy + 9.0, 1.2, bold=True)
    for x, label in zip(LED_X, ("STAT", "REC", "SD")):
        add_text(board, label, x, 30.0, 0.8, angle=90)
    for x, label in zip(VDP_LED_X, ("MSX", "9968", "9990")):
        add_text(board, label, x, 30.0, 0.8, angle=90)
    add_text(board, "VDP", VDP_LED_X[1], 33.6, 0.9, bold=True)
    add_text(board, "microSD (back)", PLACE["J2"][0], 37.2, 0.8, layer=pcbnew.B_SilkS)
    add_text(board, "AUDIO IN", PLACE["J3"][0], 33.6, 0.9, bold=True)
    add_text(board, "MSX VDP CAPTURE", 110.5, 59.0, 1.2, bold=True)
    add_text(board, "RP2350B (Core2350B) rev 0.3", 110.5, 61.1, 0.8)
    add_text(board, "hoony9845@gmail.com", 110.5, 62.9, 0.8)
    add_text(board, "Waveshare Core2350B (on pin headers)", 50.0, 50.2, 0.9)
    add_text(board, "LABEL SIDE / PINS 2-50", 75.2, 72.0, 0.9)
    add_text(board, "PINS 1-49", 75.2, 72.0, 0.9, layer=pcbnew.B_SilkS)
    add_text(board, "Generated by hardware/gen", 75.0, 40.0, 0.9, layer=pcbnew.B_SilkS)

    pcbnew.SaveBoard(pcb_path, board)

    # report key positions to sanity-check rotations
    for ref, pin in (("M1", "1"), ("M1", "17"), ("M1", "33"), ("M1", "49"),
                     ("J2", "1"), ("J2", "9"), ("U1", "1"), ("SW1", "1"), ("J1", "1"), ("J1", "50")):
        pad = next(p for p in fps[ref].Pads() if p.GetNumber() == pin)
        print(f"{ref}.{pin}: ({pcbnew.ToMM(pad.GetPosition().x):.2f}, "
              f"{pcbnew.ToMM(pad.GetPosition().y):.2f}) {pad.GetNetname()}")
    print("wrote", pcb_path)


main()
