"""PCB helpers shared by gen_pcb.py and finish_pcb.py."""
import sys

sys.path.insert(0, "/usr/lib/python3.8/site-packages")
import pcbnew  # noqa: E402

MM = pcbnew.FromMM


def V(x, y):
    return pcbnew.VECTOR2I(MM(x), MM(y))


def add_track(board, a, b, net, width, layer=pcbnew.F_Cu):
    t = pcbnew.PCB_TRACK(board)
    t.SetStart(V(*a))
    t.SetEnd(V(*b))
    t.SetWidth(MM(width))
    t.SetLayer(layer)
    t.SetNet(net)
    t.SetLocked(True)
    board.Add(t)


def add_via(board, pos, net, d=0.6, drill=0.3):
    v = pcbnew.PCB_VIA(board)
    v.SetPosition(V(*pos))
    v.SetWidth(MM(d))
    v.SetDrill(MM(drill))
    v.SetNet(net)
    v.SetLocked(True)
    board.Add(v)


def _gnd_fanout_points(board):
    """(pad_position, via_position) for every SMD GND pad of the ICs and
    capacitors. IC pads fan out under the package body, capacitor pads
    away from the other pad. Positions in internal units."""
    out = []
    for fp in board.GetFootprints():
        ref = fp.GetReference()
        if ref == "M1" and "Core2350B" in fp.GetFPIDAsString():
            # Core2350B: holes on a 10x10 grid, outer two rings only.
            # Corner GND pins fan out diagonally away from the module, GND pins
            # of the inner ring step one grid inwards into the empty middle.
            pads = list(fp.Pads())
            cx = sum(p.GetPosition().x for p in pads) // len(pads)
            cy = sum(p.GetPosition().y for p in pads) // len(pads)
            g = MM(2.54)
            for p in pads:
                if p.GetNetname() != "GND":
                    continue
                pos = p.GetPosition()
                c = round((pos.x - cx) / g + 4.5)
                r = round((pos.y - cy) / g + 4.5)
                sx = 1 if pos.x > cx else -1
                sy = 1 if pos.y > cy else -1
                if c in (0, 9) and r in (0, 9):
                    via = pos + pcbnew.VECTOR2I(sx * MM(1.8), sy * MM(1.8))
                elif c in (1, 8):
                    via = pos - pcbnew.VECTOR2I(sx * g, 0)
                elif r in (1, 8):
                    via = pos - pcbnew.VECTOR2I(0, sy * g)
                else:   # outer ring, not a corner
                    via = pos + (pcbnew.VECTOR2I(sx * MM(2.0), 0) if c in (0, 9)
                                 else pcbnew.VECTOR2I(0, sy * MM(2.0)))
                out.append((pos, via))
            continue
        if "microSD" in fp.GetFPIDAsString():
            # VSS contact: into the GND pour under the socket body (the
            # signal traces leave the contact row on the other side)
            centre = fp.GetPosition()
            for p in fp.Pads():
                if p.GetNumber() == "6":
                    pos = p.GetPosition()
                    sy = -1 if pos.y > centre.y else 1
                    out.append((pos, pos + pcbnew.VECTOR2I(0, sy * MM(1.6))))
            continue
        if "SOT-23" in fp.GetFPIDAsString():
            # GND pad: outwards, away from the body
            centre = fp.GetPosition()
            for p in fp.Pads():
                if p.GetNetname() == "GND":
                    pos = p.GetPosition()
                    sx = 1 if pos.x > centre.x else -1
                    out.append((pos, pos + pcbnew.VECTOR2I(sx * MM(1.6), 0)))
            continue
        if not (ref.startswith("U") or ref.startswith("C")):
            continue
        pads = list(fp.Pads())
        centre = fp.GetPosition()
        for p in pads:
            if p.GetNetname() != "GND" or p.GetAttribute() != pcbnew.PAD_ATTRIB_SMD:
                continue
            pos = p.GetPosition()
            if ref.startswith("U"):
                # straight towards the body, perpendicular to the pad row
                d = centre - pos
                bb = p.GetBoundingBox()
                if bb.GetHeight() > bb.GetWidth():
                    d = pcbnew.VECTOR2I(0, 1 if d.y > 0 else -1)
                else:
                    d = pcbnew.VECTOR2I(1 if d.x > 0 else -1, 0)
                dist = MM(1.7) if "SOIC-20W" in fp.GetFPIDAsString() else MM(1.3)
            else:
                other = next(q for q in pads if q.GetNumber() != p.GetNumber())
                d = pos - other.GetPosition()
                dist = MM(1.35)
            n = (d.x ** 2 + d.y ** 2) ** 0.5
            via = pcbnew.VECTOR2I(int(pos.x + d.x / n * dist), int(pos.y + d.y / n * dist))
            out.append((pos, via))
    return out


def gnd_fanout_points(board):
    """(pad_position, via_position, copper_layer) for every fan-out: the
    track runs on the side of its pad (parts on the back use B.Cu)."""
    smd_back = {(p.GetPosition().x, p.GetPosition().y)
                for fp in board.GetFootprints() for p in fp.Pads()
                if p.GetAttribute() == pcbnew.PAD_ATTRIB_SMD and p.IsOnLayer(pcbnew.B_Cu)}
    return [(pos, via, pcbnew.B_Cu if (pos.x, pos.y) in smd_back else pcbnew.F_Cu)
            for pos, via in _gnd_fanout_points(board)]


# Core2350B inner-ring GND pins (P2-8 = pad 24, P2-14 = pad 30): the outer
# ring of pins cages them, so each gets a 0.3mm track out between two rows of
# pins to a via outside the module. Pad -> (row offset direction).
MODULE_INNER_GND = {"24": 1, "30": -1}


def module_inner_gnd_paths(board):
    """[(pad_xy, mid_xy, via_xy)] in mm for the inner-ring GND pins of M1."""
    m1 = next(f for f in board.GetFootprints() if f.GetReference() == "M1")
    pads = list(m1.Pads())
    cx = sum(q.GetPosition().x for q in pads) // len(pads)
    out = []
    for num, dy in MODULE_INNER_GND.items():
        p = next(q for q in pads if q.GetNumber() == num).GetPosition()
        sx = -1 if p.x < cx else 1
        x0, y0 = pcbnew.ToMM(p.x), pcbnew.ToMM(p.y)
        mid = (x0, y0 + dy * 1.27)                     # between two rows of pins
        out.append(((x0, y0), mid, (x0 + sx * (2.54 + 3.0), mid[1])))
    return out
