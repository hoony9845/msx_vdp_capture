"""
Decode a capture AVI (MS-RLE8 + palette changes) into PNG frames without
ffmpeg, or check it against reference pictures.

    python3 avi_decode.py <file.avi> <out_dir> [--every N] [--check <png_dir>] [--wav out.wav]

--wav: also writes the sound track (16-bit PCM) as a WAV file.

--check: for every <png_dir>/fNNNNNN.png the frame recorded at the same
moment is compared exactly. The replay tool writes <png_dir>/avi_map.txt
(shot name, AVI frame); without it, recording is taken to start with the
frame after the first reference shot, so shot number N maps to AVI frame
N - first - 1. Interlaced shots (twice the AVI's lines) are compared on
their even lines.
Without --check every Nth frame (default 60) is written as frame_NNNNN.png.
"""
import glob
import os
import struct
import sys
import wave

from PIL import Image


def chunks(data, pos, end):
    while pos + 8 <= end:
        cid, size = data[pos:pos + 4], struct.unpack_from("<I", data, pos + 4)[0]
        yield cid, pos + 8, size
        pos += 8 + size + (size & 1)


def read_avi(path):
    data = open(path, "rb").read()
    assert data[:4] == b"RIFF" and data[8:12] == b"AVI ", "not an AVI file"
    w = h = None
    pal = [(0, 0, 0)] * 256
    movi = None
    for cid, p, size in chunks(data, 12, len(data)):
        if cid == b"LIST" and data[p:p + 4] == b"hdrl":
            for c2, p2, s2 in chunks(data, p + 4, p + size):
                if c2 == b"LIST" and data[p2:p2 + 4] == b"strl":
                    for c3, p3, s3 in chunks(data, p2 + 4, p2 + s2):
                        if c3 == b"strf" and s3 >= 40:        # video (BITMAPINFOHEADER)
                            w, h = struct.unpack_from("<ii", data, p3 + 4)
                            comp = struct.unpack_from("<I", data, p3 + 16)[0]
                            assert comp == 1, "not BI_RLE8"
                            for i in range(256):
                                b, g, r, _ = data[p3 + 40 + 4 * i:p3 + 44 + 4 * i]
                                pal[i] = (r, g, b)
        elif cid == b"LIST" and data[p:p + 4] == b"movi":
            movi = (p + 4, p + size)
    assert w and movi, "missing header or movi"
    return data, w, h, pal, movi


def extract_wav(path, out):
    """Sound track ('01wb' chunks, 16-bit PCM) -> WAV. Returns the sample count."""
    data = open(path, "rb").read()
    fmt = None
    for cid, p, size in chunks(data, 12, len(data)):
        if cid == b"LIST" and data[p:p + 4] == b"hdrl":
            for c2, p2, s2 in chunks(data, p + 4, p + size):
                if c2 == b"LIST" and data[p2:p2 + 4] == b"strl":
                    for c3, p3, s3 in chunks(data, p2 + 4, p2 + s2):
                        if c3 == b"strf" and s3 == 18:
                            fmt = struct.unpack_from("<HHII", data, p3)
        elif cid == b"LIST" and data[p:p + 4] == b"movi":
            movi = (p + 4, p + size)
    if not fmt:
        return 0
    _, channels, rate, _ = fmt
    pcm = b"".join(data[p:p + size] for cid, p, size in chunks(data, *movi) if cid[2:] == b"wb")
    with wave.open(out, "wb") as w:
        w.setnchannels(channels)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(pcm)
    return len(pcm) // (2 * channels)


def decode(path):
    """Yields (frame_number, w, h, pixels(list of indices), palette) per frame."""
    data, w, h, pal, (mp, me) = read_avi(path)
    pal = list(pal)
    pix = [0] * (w * h)
    n = 0
    for cid, p, size in chunks(data, mp, me):
        if cid[2:] == b"pc":
            first, count = data[p], data[p + 1] or 256
            for i in range(count):
                r, g, b, _ = data[p + 4 + 4 * i:p + 8 + 4 * i]
                pal[first + i] = (r, g, b)
        elif cid[2:] == b"dc":
            x, y, i, end = 0, h - 1, p, p + size
            while i + 1 < end:
                a, b = data[i], data[i + 1]
                i += 2
                if a:
                    pix[y * w + x:y * w + x + a] = [b] * a
                    x += a
                elif b == 0:
                    x, y = 0, y - 1
                elif b == 1:
                    break
                elif b == 2:
                    x, y = x + data[i], y - data[i + 1]
                    i += 2
                else:
                    pix[y * w + x:y * w + x + b] = list(data[i:i + b])
                    x += b
                    i += b + (b & 1)
            yield n, w, h, pix, pal
            n += 1


def to_image(w, h, pix, pal):
    im = Image.new("RGB", (w, h))
    im.putdata([pal[c] for c in pix])
    return im


def main():
    path, out = sys.argv[1], sys.argv[2]
    every, check, wav = 60, None, None
    args = sys.argv[3:]
    for k in range(0, len(args), 2):
        if args[k] == "--every":
            every = int(args[k + 1])
        elif args[k] == "--check":
            check = args[k + 1]
        elif args[k] == "--wav":
            wav = args[k + 1]
    os.makedirs(out, exist_ok=True)
    if wav:
        n = extract_wav(path, wav)
        print(f"{wav}: {n} samples" if n else "no sound track")
    if not check:
        for n, w, h, pix, pal in decode(path):
            if n % every == 0:
                to_image(w, h, pix, pal).save(os.path.join(out, f"frame_{n:05d}.png"))
        return
    refs = sorted(glob.glob(os.path.join(check, "f*.png")))
    nums = [int(os.path.basename(r)[1:7]) for r in refs]
    # recording starts with the frame after the first shot
    want = {num - nums[0] - 1: r for num, r in zip(nums, refs) if num > nums[0]}
    amap = os.path.join(check, "avi_map.txt")
    if os.path.exists(amap):
        byname = {os.path.basename(r)[:-4]: r for r in refs}
        want = {}
        for ln in open(amap):
            name, n = ln.split()
            if name in byname:
                want[int(n)] = byname[name]
    bad = done = 0
    for n, w, h, pix, pal in decode(path):
        if n not in want:
            continue
        ref = Image.open(want[n]).convert("RGB")
        rw, rh = ref.size
        if rh > h:                      # interlaced: the AVI has the even field
            even = Image.new("RGB", (rw, rh // 2))
            for y in range(rh // 2):
                even.paste(ref.crop((0, 2 * y, rw, 2 * y + 1)), (0, y))
            ref, rh = even, rh // 2
        img = to_image(w, h, pix, pal)
        # the AVI canvas is 212 lines; 192-line pictures are centred
        oy = (h - rh) // 2
        if rw != w:
            ref = ref.resize((w, rh), Image.NEAREST)
        crop = img.crop((0, oy, w, oy + rh))
        same = list(crop.getdata()) == list(ref.getdata())
        done += 1
        if not same:
            bad += 1
            crop.save(os.path.join(out, f"avi_{n:05d}.png"))
        print(f"frame {n} vs {os.path.basename(want[n])}: {'OK' if same else 'DIFF'}")
    print(f"{done - bad}/{done} AVI frames identical to the replay pictures")
    sys.exit(1 if bad or not done else 0)


if __name__ == "__main__":
    main()
