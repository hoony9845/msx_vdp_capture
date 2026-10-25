"""
Compare the replay's pictures (<out>/ours/fNNNNNN.png, display area only)
with openMSX's raw screenshots (<out>/fNNNNNN.png, display + border).

    python3 compare.py <out_dir> [first_frame]

The display area is located in the openMSX picture by searching the offset
with the fewest differences. Colours count as equal within 12/255 per
channel (openMSX and we expand 3-bit palette values with different rounding).
Writes <out>/report.txt and a diff picture per mismatching shot.
"""
import glob
import os
import sys

from PIL import Image

TOL = 12


def load(path):
    im = Image.open(path).convert("RGB")
    return im.size, im.load()


def diff_count(ours, w, h, ref, ox, oy, step=1, limit=None, sx=1):
    n = 0
    for y in range(0, h, step):
        for x in range(0, w, step):
            a, b = ours[x, y], ref[ox + x * sx, oy + y]
            if abs(a[0] - b[0]) > TOL or abs(a[1] - b[1]) > TOL or abs(a[2] - b[2]) > TOL:
                n += 1
                if limit is not None and n > limit:
                    return n
    return n


out = sys.argv[1]
first = int(sys.argv[2]) if len(sys.argv) > 2 else 0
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
    sx = 2 if (w == 256 and rw >= 512) else 1
    best = None
    for oy in range(0, rh - h + 1):
        for ox in range(0, rw - w * sx + 1):
            n = diff_count(ours, w, h, ref, ox, oy, step=4, limit=best[0] if best else None, sx=sx)
            if best is None or n < best[0]:
                best = (n, ox, oy)
    n = diff_count(ours, w, h, ref, best[1], best[2], sx=sx)
    total += 1
    status = "OK" if n == 0 else "DIFF"
    lines.append(f"{name}: {status} {n} dots differ (display at {best[1]},{best[2]} in {rw}x{rh})")
    if n:
        bad += 1
        img = Image.new("RGB", (w * 3, h))
        px = img.load()
        for y in range(h):
            for x in range(w):
                a, b = ours[x, y], ref[best[1] + x * sx, best[2] + y]
                px[x, y] = a
                px[w + x, y] = b
                same = all(abs(a[i] - b[i]) <= TOL for i in range(3))
                px[2 * w + x, y] = (0, 0, 0) if same else (255, 0, 0)
        img.save(os.path.join(out, name.replace(".png", "_diff.png")))
report = "\n".join(lines) + f"\n{total - bad}/{total} shots identical\n"
open(os.path.join(out, "report.txt"), "w").write(report)
print(report, end="")
sys.exit(1 if bad or not total else 0)
