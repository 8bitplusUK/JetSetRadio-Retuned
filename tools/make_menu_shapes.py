"""Draws the menu's shape art (frontend/hud-shapes.png, frontend/bg-slant.png).

The owner's "Action HUD" design cuts buttons, rows and cards with CSS clip-path polygons. RmlUi
has no clip-path, and dreamcomp's two menu renderers draw only textured triangles, so the shapes
are white images that port.rcss tints with image-color: caps for tiled-horizontal decorators,
corner tiles for tiled-box, and a slider segment. Everything is plain geometry drawn here.

Sprites are drawn at 4 px per dp (port.rcss: @spritesheet ... resolution: 4x) and supersampled
for smooth slanted edges. Run from anywhere: python tools/make_menu_shapes.py
"""
import math
import os

from PIL import Image, ImageDraw

HERE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "frontend")
SS = 4    # supersampling
RES = 4   # pixels per dp in the sheet


def shape(w, h, poly):
    """A white polygon (points in sheet pixels) on transparency, antialiased."""
    big = Image.new("L", (w * SS, h * SS), 0)
    ImageDraw.Draw(big).polygon([(x * SS, y * SS) for x, y in poly], fill=255)
    a = big.resize((w, h), Image.LANCZOS)
    im = Image.new("RGBA", (w, h), (255, 255, 255, 0))
    im.putalpha(a)
    return im


# Caps: 48 dp tall, slant 14 dp across (the design's rows; buttons and tabs use 12/42 and 10/40,
# the same angle within a degree). Tiled decorators scale them to the element's height.
H = 48 * RES
SL = 14 * RES
cap_l = shape(SL, H, [(SL, 0), (SL, H), (0, H)])            # parallelogram's left end
cap_r = shape(SL, H, [(0, 0), (SL, 0), (0, H)])             # slanted right end
solid = shape(8, H, [(0, 0), (8, 0), (8, H), (0, H)])       # centre / square end
# Card tiles: 22 dp corners; only the bottom-right one is cut.
C = 22 * RES
block = shape(C, C, [(0, 0), (C, 0), (C, C), (0, C)])
cut = shape(C, C, [(0, 0), (C, 0), (0, C)])
# Slider segment: 18 x 14 dp skewed -14 deg, then a 4 dp gap (period 22 dp).
SW, SH, GAP = 18 * RES, 14 * RES, 4 * RES
off = math.tan(math.radians(14)) * SH / 2   # horizontal shift of the top edge from centre
x0 = 1 + off                                  # the tile is exactly one period wide
seg = shape(SW + GAP, SH,
            [(x0 + off, 0), (x0 + off + SW, 0), (x0 - off + SW, SH), (x0 - off, SH)])

# Each sprite sits in a border of copies of its own edge pixels (E px), so filtering at a sprite's
# edge reads its own colour, not the transparent gap: a stretched 8 px centre tile otherwise shows
# a dark band at each end (seen in the first menu screenshots).
E = 4


def extruded(im):
    w, h = im.size
    out = Image.new("RGBA", (w + 2 * E, h + 2 * E))
    out.paste(im, (E, E))
    out.paste(im.crop((0, 0, 1, h)).resize((E, h)), (0, E))
    out.paste(im.crop((w - 1, 0, w, h)).resize((E, h)), (w + E, E))
    out.paste(out.crop((0, E, w + 2 * E, E + 1)).resize((w + 2 * E, E)), (0, 0))
    out.paste(out.crop((0, h + E - 1, w + 2 * E, h + E)).resize((w + 2 * E, E)), (0, h + E))
    return out


parts = [("cap-l", cap_l), ("cap-r", cap_r), ("solid", solid), ("block", block), ("cut", cut)]
width = sum(p.width + 2 * E for _, p in parts)
height = max(p.height for _, p in parts) + 2 * E
sheet = Image.new("RGBA", (width, height), (255, 255, 255, 0))
x = 0
rects = []
for name, im in parts:
    sheet.paste(extruded(im), (x, 0))
    rects.append("\thud-%s: %dpx %dpx %dpx %dpx;" % (name, x + E, E, im.width, im.height))
    x += im.width + 2 * E
sheet.save(os.path.join(HERE, "hud-shapes.png"))
# The slider segment repeats (fit repeat-x), which RmlUi does not allow for a sprite: its own
# file, at 1 px per dp (a plain image's natural size).
seg.resize((22, 14), Image.LANCZOS).save(os.path.join(HERE, "hud-seg.png"))

# Background slant: the design's 520 x 720 panel at right: -120px, skewX(-14deg), colour #24272c.
# On a 1280 x 720 page its left edge runs from x 970 (top) to 790 (bottom); drawn from x 790 to
# the right edge, at 2 px per dp. port.rcss places it with "contain right".
BW, BH = 490 * 2, 720 * 2
bg = Image.new("L", (BW * SS, BH * SS), 0)
ImageDraw.Draw(bg).polygon([(180 * 2 * SS, 0), (BW * SS, 0), (BW * SS, BH * SS), (0, BH * SS)],
                           fill=255)
a = bg.resize((BW, BH), Image.LANCZOS)
slant = Image.new("RGBA", (BW, BH), (0x24, 0x27, 0x2C, 0))
slant.putalpha(a)
slant.save(os.path.join(HERE, "bg-slant.png"))

print("@spritesheet hud {\n\tsrc: hud-shapes.png;\n\tresolution: %dx;\n%s\n}" % (RES, "\n".join(rects)))
