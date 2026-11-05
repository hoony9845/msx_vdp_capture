"""
Compare the replay's pictures (<out>/ours/fNNNNNN.png, display area only)
with openMSX's raw screenshots (<out>/fNNNNNN.png, display + border).

    python3 compare.py <out_dir> [first_frame] [--window]

The display area is located in the openMSX picture by searching the offset
(and the horizontal scale: 1, 1.5 or 2 picture pixels per dot, e.g. the
V9990's 384-dot B2 mode in a 640-wide screenshot) with the fewest
differences. Colours count as equal within 12/255 per
channel (openMSX and we expand 3-bit palette values with different rounding).
Writes <out>/report.txt and a diff picture per mismatching shot.

--window: the replay also wrote neighbouring frames (replay --window,
<name>__o<k>.png); a shot counts as identical if one of them matches, and
as "tearing" if every line matches one of them (the software redrew the
picture while openMSX scanned it).
"""
import glob
import os
import sys

from PIL import Image

TOL = 12


def load(path):
    im = Image.open(path).convert("RGB")
    return im.size, im.load()


def ref_x(x, sx):
    """Picture pixel whose centre lies in dot x (sx pixels per dot)."""
    return int(x * sx + (sx - 1) / 2)


def diff_count(ours, w, h, ref, ox, oy, step=1, limit=None, sx=1, sy=1):
    n = 0
    for y in range(0, h, step):
        for x in range(0, w, step):
            a, b = ours[x, y], ref[ox + ref_x(x, sx), oy + y * sy]
            if abs(a[0] - b[0]) > TOL or abs(a[1] - b[1]) > TOL or abs(a[2] - b[2]) > TOL:
                n += 1
                if limit is not None and n > limit:
                    return n
    return n


def row_diffs(ours, w, h, ref, ox, oy, sx, sy):
    """Set of lines with a difference."""
    bad_rows = set()
    for y in range(h):
        for x in range(w):
            a, b = ours[x, y], ref[ox + ref_x(x, sx), oy + y * sy]
            if abs(a[0] - b[0]) > TOL or abs(a[1] - b[1]) > TOL or abs(a[2] - b[2]) > TOL:
                bad_rows.add(y)
                break
    return bad_rows


args = [a for a in sys.argv[1:] if not a.startswith("--")]
window = "--window" in sys.argv
out = args[0]
first = int(args[1]) if len(args) > 1 else 0
tearing = 0
lines, bad, total = [], 0, 0
for ref_path in sorted(glob.glob(os.path.join(out, "f[0-9][0-9][0-9][0-9][0-9][0-9].png"))):
    name = os.path.basename(ref_path)
    if int(name[1:7]) < first:
        continue
    our_path = os.path.join(out, "ours", name)
    if not os.path.exists(our_path):
        lines.append(f"{name}: no replay picture")
        bad += 1
        continue
    (w, h), ours = load(our_path)
    (rw, rh), ref = load(ref_path)
    sy = 2 if (h <= 240 and rh >= 400) else 1      # -doublesize screenshots
    scales = [s for s in (2, 1.5, 1) if w * s <= rw and w * s * 2 > rw]
    if not scales or h * sy > rh:
        lines.append(f"{name}: SIZE ours {w}x{h} does not fit in {rw}x{rh}")
        bad += 1
        total += 1
        continue
    best = None
    for sx in scales:
        for oy in range(0, rh - h * sy + 1):
            for ox in range(0, rw - int(w * sx) + 1):
                n = diff_count(ours, w, h, ref, ox, oy, step=4, limit=best[0] if best else None, sx=sx, sy=sy)
                if best is None or n < best[0]:
                    best = (n, ox, oy, sx)
    sx = best[3]
    n = diff_count(ours, w, h, ref, best[1], best[2], sx=sx, sy=sy)
    total += 1
    status = "OK" if n == 0 else "DIFF"
    note = ""
    if n and window:
        # the neighbouring frames of the replay, at the same place
        cands = sorted(glob.glob(os.path.join(out, "ours", name[:-4] + "__o*.png")))
        left = row_diffs(ours, w, h, ref, best[1], best[2], sx, sy)
        for c in cands:
            (cw, ch), cp = load(c)
            if (cw, ch) != (w, h):
                continue
            cn = diff_count(cp, w, h, ref, best[1], best[2], sx=sx, sy=sy)
            if cn == 0:
                status, note = "OK", f" (frame {os.path.basename(c)[len(name) - 4 + 3:-4]})"
                break
            left &= row_diffs(cp, w, h, ref, best[1], best[2], sx, sy)
        else:
            if not left:
                status, note = "OK", " (tearing: every line matches a neighbouring frame)"
                tearing += 1
    lines.append(f"{name}: {status} {n} dots differ{note} (display at {best[1]},{best[2]} in {rw}x{rh})")
    if status != "OK":
        bad += 1
        img = Image.new("RGB", (w * 3, h))
        px = img.load()
        for y in range(h):
            for x in range(w):
                a, b = ours[x, y], ref[best[1] + ref_x(x, sx), best[2] + y * sy]
                px[x, y] = a
                px[w + x, y] = b
                same = all(abs(a[i] - b[i]) <= TOL for i in range(3))
                px[2 * w + x, y] = (0, 0, 0) if same else (255, 0, 0)
        img.save(os.path.join(out, name.replace(".png", "_diff.png")))
report = "\n".join(lines) + f"\n{total - bad}/{total} shots identical" + \
    (f" ({tearing} with tearing)" if tearing else "") + "\n"
open(os.path.join(out, "report.txt"), "w").write(report)
print(report, end="")
sys.exit(1 if bad or not total else 0)
