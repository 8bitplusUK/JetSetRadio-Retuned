"""Looks for flicker in a DREAM_PICTURE_LOG file (docs/INTERPOLATION.md).

flicker.py FILE [N]: rebuilds what was shown at every vblank and lists the N worst moments where a
shown picture lies outside the range of the pictures shown just before and just after it (each cell
of a 64x36 thumbnail against its neighbourhood in both, so movement does not count).
"""
import struct
import sys

from PIL import Image, ImageChops, ImageFilter, ImageStat


def load(path):
    data = open(path, "rb").read()
    shown, real, blend, at, size = [], None, None, 0, 64 * 36 * 3
    while at < len(data):
        kind, frame = chr(data[at]), struct.unpack_from("<I", data, at + 1)[0]
        at += 5
        if kind == "P":
            what = chr(data[at])
            at += 1
            pic = blend if what == "B" else real if what == "R" else None
            if not shown or shown[-1][2] is not pic:
                shown.append((frame, what, pic))
        else:
            if at + size > len(data):
                break
            pic = Image.frombytes("RGB", (64, 36), data[at:at + size])
            at += size
            if kind == "B":
                blend = pic
            else:
                real = pic
    return shown


def main():
    shown = load(sys.argv[1])
    found = []
    for (_, _, a), (frame, what, m), (_, _, b) in zip(shown, shown[1:], shown[2:]):
        if a is None or b is None or m is None:
            continue
        near, far = ImageFilter.MinFilter(5), ImageFilter.MaxFilter(5)
        lo = ImageChops.darker(a.filter(near), b.filter(near))
        hi = ImageChops.lighter(a.filter(far), b.filter(far))
        out = ImageChops.lighter(ImageChops.subtract(lo, m), ImageChops.subtract(m, hi))
        r, g, bl = out.split()
        out = ImageChops.lighter(ImageChops.lighter(r, g), bl)
        cells = sum(out.histogram()[13:]) * 100 / (64 * 36)
        mean = [sum(ImageStat.Stat(p).mean) / 3 for p in (a, m, b)]
        dip = max(min(mean[0], mean[2]) - mean[1], mean[1] - max(mean[0], mean[2]), 0.0)
        found.append((ImageStat.Stat(out).mean[0] + dip, frame, what, cells, mean))
    kinds = {k: sum(1 for s in shown if s[1] == k) for k in "BRV"}
    print(f"{sys.argv[1]}: {len(shown)} pictures shown {kinds}")
    for kind in "BR":
        f = sorted((x for x in found if x[2] == kind), reverse=True)
        print(f" {'blended' if kind == 'B' else 'real'}: score over 1: {sum(x[0] > 1 for x in f)} of {len(f)}")
        for score, frame, _, cells, mean in f[:int(sys.argv[2]) if len(sys.argv) > 2 else 8]:
            print(f"  {score:6.2f} at {frame}: {cells:5.1f} % of cells outside, brightness "
                  + " -> ".join(f"{v:.1f}" for v in mean))


main()
