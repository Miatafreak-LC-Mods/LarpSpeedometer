"""Makes the artwork for SpeedoHUD.dll (the in-game renderer), one set per theme:

  <out>\<theme>.bin   1024x3072 premultiplied RGBA: the dial plate (1024x839, top), its markings (at y=1024), the tachometer
                      plate (512x512 at 0,2048) and its markings (at 512,2048), and a glyph row
                      "0123456789NESW" (72x96 cells at y=864). The needle and the condition arc are
                      drawn by the mod's shader, so they are not in here.
  <out>\<theme>.ini   colours the shader needs (needle)
  <out>\<theme>-mockup.png   what it looks like at 67 mph, over a stand-in background

A theme is a dict below: add one to add a look (say, per vehicle class).
Usage: python make_hud_atlas.py <output folder>
"""
import math
import os
import sys

from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

OUT = sys.argv[1]
AW, AH, FACE_H = 1024, 3072, 839
TACH_Y, TACH = 2048, 512   # tachometer: plate at (0, TACH_Y), markings at (TACH, TACH_Y)
# the tachometer's scale is part of the theme: tach_max (x1000 rpm at the end of the dial) and tach_red (where the red starts).
# The game only has revs from idle to limit, so the mod puts the limit a little way into the red, whatever the numbers.
MARKS_Y = 1024          # the markings layer sits below the plate, so the plate can have its own opacity
GLYPH_Y, GLYPH_W, GLYPH_H, GLYPH_FONT = 864, 72, 96, 74
GLYPH_Y2 = 1888         # second glyph row (the first holds 14): R for reverse
SS = 3
S = FACE_H * SS
W = AW * SS
C = (S / 2, S / 2)
R = S * 0.47
MAX_MPH = 160
START, SWEEP = 225.0, 270.0
REDLINE = 130
ARC_R = R * 1.09
ARC_FROM, ARC_TO = -42.0, 42.0

THEMES = {
    # modern import look: see-through face, lime markings, yellow needle
    "tuner": dict(font="C:/Windows/Fonts/bahnschrift.ttf", weight=600,
                  rim=(150, 155, 160, 150), face=(14, 16, 18, 165),
                  mark=(170, 230, 60), number=(170, 230, 60), red=(235, 55, 45), red_text=(255, 110, 95),
                  label=(200, 200, 200), needle=(240, 225, 40), minor_step=2, tach_max=8, tach_red=6.5),
    # classic American look: chrome rim, black face, cream numerals, orange-red needle
    "muscle": dict(font="C:/Windows/Fonts/georgiab.ttf", weight=None,
                   rim=(214, 216, 220, 235), face=(8, 8, 9, 225),
                   mark=(238, 230, 205), number=(238, 230, 205), red=(200, 40, 30), red_text=(238, 230, 205),
                   label=(238, 230, 205), needle=(245, 90, 30), minor_step=5, tach_max=8, tach_red=6.5),
}


def font(t, size, weight=None):
    f = ImageFont.truetype(t["font"], int(size))
    if t["weight"]:
        f.set_variation_by_axes([weight or t["weight"], 100])
    return f


def ang(mph):
    return math.radians(START - SWEEP * mph / MAX_MPH)


def pt(mph, r):
    a = ang(mph)
    return (C[0] + r * math.cos(a), C[1] - r * math.sin(a))


def with_shadow(layer, blur=S * 0.005, strength=0.8, offset=S * 0.002):
    a = layer.getchannel("A").filter(ImageFilter.GaussianBlur(blur)).point(lambda v: int(v * strength))
    sh = Image.new("RGBA", layer.size, (0, 0, 0, 0))
    sh.putalpha(a)
    sh = ImageChops.offset(sh, int(offset), int(offset))
    out = Image.new("RGBA", layer.size, (0, 0, 0, 0))
    out.alpha_composite(sh)
    out.alpha_composite(layer)
    return out


def face(t):
    img = Image.new("RGBA", (W, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    cx, cy = C
    d.ellipse([cx - R, cy - R, cx + R, cy + R], fill=t["rim"])
    d.ellipse([cx - R * 0.975, cy - R * 0.975, cx + R * 0.975, cy + R * 0.975], fill=t["face"])

    marks = Image.new("RGBA", (W, S), (0, 0, 0, 0))
    m = ImageDraw.Draw(marks)
    ra = R * 0.90
    deg = lambda v: -math.degrees(ang(v))
    m.arc([cx - ra, cy - ra, cx + ra, cy + ra], start=deg(REDLINE), end=deg(MAX_MPH), fill=t["red"] + (220,), width=int(R * 0.07))
    for mph in range(0, MAX_MPH + 1, t["minor_step"]):
        major, mid = mph % 20 == 0, mph % 10 == 0
        r_in = R * (0.78 if major else 0.83 if mid else 0.885)
        width = int(S * (0.009 if major else 0.006 if mid else 0.003))
        col = (t["mark"] if mph < REDLINE else t["red_text"]) + (255 if (major or mid) else 190,)
        m.line([pt(mph, r_in), pt(mph, R * 0.93)], fill=col, width=width)
    f = font(t, S * 0.075)
    for mph in range(0, MAX_MPH + 1, 20):
        m.text(pt(mph, R * 0.63), str(mph), font=f, fill=(t["number"] if mph < REDLINE else t["red_text"]) + (255,), anchor="mm")
    m.text((cx, cy - R * 0.30), "MPH" if t is THEMES["muscle"] else "mph", font=font(t, S * 0.040, 400), fill=t["label"] + (200,), anchor="mm")
    bw, bh, by = R * 0.34, R * 0.17, cy + R * 0.50
    m.rounded_rectangle([cx - bw / 2, by - bh / 2, cx + bw / 2, by + bh / 2], radius=int(bh * 0.2),
                        fill=(0, 0, 0, 170), outline=(90, 95, 100, 200), width=int(S * 0.003))
    ab = [cx - ARC_R, cy - ARC_R, cx + ARC_R, cy + ARC_R]
    # condition bar: the full length, faint (70% see-through); the shader draws the solid part over it.
    # No track and no shadow under it, so it is added after the shadow pass.
    faint = Image.new("RGBA", (W, S), (0, 0, 0, 0))
    ImageDraw.Draw(faint).arc(ab, start=-ARC_TO, end=-ARC_FROM, fill=(170, 230, 60, 77), width=int(S * 0.020))
    ix, iy, ir = cx + ARC_R + S * 0.045, cy, S * 0.032
    m.ellipse([ix - ir, iy - ir, ix + ir, iy + ir], fill=(0, 0, 0, 200), outline=(220, 220, 220, 220), width=int(S * 0.004))
    gf = ImageFont.truetype("C:/Windows/Fonts/bahnschrift.ttf", int(S * 0.055))
    gf.set_variation_by_axes([700, 100])
    m.text((ix, iy), "+", font=gf, fill=(255, 255, 255, 235), anchor="mm")
    marks = with_shadow(marks)
    marks.alpha_composite(faint)
    return img.resize((AW, FACE_H), Image.LANCZOS), marks.resize((AW, FACE_H), Image.LANCZOS)


def tach_face(t):
    """The tachometer: 0..tach_max (x1000 rpm), same sweep and style as the speedometer."""
    TACH_MAX, TACH_RED = float(t["tach_max"]), float(t["tach_red"])
    n = TACH * SS
    c, r = n / 2, n * 0.47
    a_of = lambda v: math.radians(START - SWEEP * v / TACH_MAX)
    p_of = lambda v, rr: (c + rr * math.cos(a_of(v)), c - rr * math.sin(a_of(v)))
    img = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    d.ellipse([c - r, c - r, c + r, c + r], fill=t["rim"])
    d.ellipse([c - r * 0.975, c - r * 0.975, c + r * 0.975, c + r * 0.975], fill=t["face"])
    marks = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    m = ImageDraw.Draw(marks)
    ra = r * 0.90
    m.arc([c - ra, c - ra, c + ra, c + ra], start=-math.degrees(a_of(TACH_RED)), end=-math.degrees(a_of(TACH_MAX)),
          fill=t["red"] + (220,), width=int(r * 0.07))
    steps = int(TACH_MAX * 10)
    for i in range(0, steps + 1, 1 if t["minor_step"] <= 2 else 5):
        v = i / 10
        major, mid = i % 10 == 0, i % 5 == 0
        if not mid and i % 2:
            continue
        r_in = r * (0.76 if major else 0.83 if mid else 0.885)
        width = int(n * (0.011 if major else 0.007 if mid else 0.004))
        col = (t["mark"] if v < TACH_RED else t["red_text"]) + (255 if (major or mid) else 190,)
        m.line([p_of(v, r_in), p_of(v, r * 0.93)], fill=col, width=width)
    f = font(t, n * 0.105)
    for v in range(0, int(TACH_MAX) + 1):
        m.text(p_of(v, r * 0.60), str(v), font=f, fill=(t["number"] if v < TACH_RED else t["red_text"]) + (255,), anchor="mm")
    m.text((c, c - r * 0.30), "x1000", font=font(t, n * 0.050, 400), fill=t["label"] + (200,), anchor="mm")
    m.text((c, c + r * 0.72), "RPM" if t is THEMES["muscle"] else "rpm", font=font(t, n * 0.050, 400), fill=t["label"] + (200,), anchor="mm")
    return img.resize((TACH, TACH), Image.LANCZOS), with_shadow(marks, blur=n * 0.005, offset=n * 0.002).resize((TACH, TACH), Image.LANCZOS)


def glyphs(chars="0123456789NESW"):
    row = Image.new("RGBA", (AW, GLYPH_H), (0, 0, 0, 0))
    d = ImageDraw.Draw(row)
    f = ImageFont.truetype("C:/Windows/Fonts/bahnschrift.ttf", GLYPH_FONT)
    f.set_variation_by_axes([600, 100])
    for i, ch in enumerate(chars):
        d.text((i * GLYPH_W + GLYPH_W / 2, GLYPH_H / 2), ch, font=f, fill=(255, 255, 255, 255), anchor="mm")
    return row


def mockup(t, atlas, name):
    """Draws the needle, arc and readouts the way the shader does, for a preview."""
    f = atlas.crop((0, 0, AW, FACE_H))
    f.alpha_composite(atlas.crop((0, MARKS_Y, AW, MARKS_Y + FACE_H)))
    pad = 40
    th = int(FACE_H * 0.72)                 # the tachometer is drawn at 72% of the dial's height
    left = int(th * 0.93)
    bg = Image.new("RGBA", (AW + pad * 2 + left, FACE_H + pad * 2))
    px = bg.load()
    for y in range(bg.size[1]):
        for x in range(bg.size[0]):
            g = 96 + (x * 7 + y * 3) % 23
            px[x, y] = (g, g, g + 4, 255)
    ImageDraw.Draw(bg).polygon([(0, 150), (420, 0), (470, 0), (0, 190)], fill=(235, 225, 120, 255))
    big = Image.new("RGBA", (AW * SS, FACE_H * SS), (0, 0, 0, 0))
    d = ImageDraw.Draw(big)
    cx, cy = C
    ab = [cx - ARC_R, cy - ARC_R, cx + ARC_R, cy + ARC_R]
    d.arc(ab, start=-(ARC_FROM + (ARC_TO - ARC_FROM) * 0.72), end=-ARC_FROM, fill=(170, 230, 60, 240), width=int(S * 0.020))
    a = ang(67)
    ux, uy = math.cos(a), -math.sin(a)
    qx, qy = -uy, ux
    tip, tail, wb, wt = R * 0.88, R * 0.14, R * 0.0234, R * 0.0064
    d.polygon([(cx + ux * tip + qx * wt, cy + uy * tip + qy * wt), (cx + ux * tip - qx * wt, cy + uy * tip - qy * wt),
               (cx - ux * tail - qx * wb, cy - uy * tail - qy * wb), (cx - ux * tail + qx * wb, cy - uy * tail + qy * wb)],
              fill=t["needle"] + (250,))
    d.ellipse([cx - R * 0.117, cy - R * 0.117, cx + R * 0.117, cy + R * 0.117], fill=(8, 8, 10, 255))
    moving = with_shadow(big, blur=S * 0.007, offset=S * 0.004).resize((AW, FACE_H), Image.LANCZOS)
    tile = Image.new("RGBA", (AW, FACE_H), (0, 0, 0, 0))
    tile.alpha_composite(f)
    tile.alpha_composite(moving)
    td = ImageDraw.Draw(tile)
    gf = lambda s: ImageFont.truetype("C:/Windows/Fonts/bahnschrift.ttf", int(s))
    rr = FACE_H * 0.47
    td.text((FACE_H / 2 + 2, FACE_H / 2 + rr * 0.26 + 2), "67", font=gf(FACE_H * 0.070), fill=(0, 0, 0, 140), anchor="mm")
    td.text((FACE_H / 2, FACE_H / 2 + rr * 0.26), "67", font=gf(FACE_H * 0.070), fill=(255, 255, 255, 255), anchor="mm")
    td.text((FACE_H / 2, FACE_H / 2 + rr * 0.50), "NE", font=gf(FACE_H * 0.060), fill=(255, 190, 40, 255), anchor="mm")
    # tachometer at 3,400 rpm in 3rd
    TACH_MAX = float(t["tach_max"])
    tt = atlas.crop((0, TACH_Y, TACH, TACH_Y + TACH))
    tt.alpha_composite(atlas.crop((TACH, TACH_Y, TACH * 2, TACH_Y + TACH)))
    n = TACH * SS
    tb = Image.new("RGBA", (n, n), (0, 0, 0, 0))
    d2 = ImageDraw.Draw(tb)
    c2, r2 = n / 2, n * 0.47
    a = math.radians(START - SWEEP * 3.4 / TACH_MAX)
    ux, uy = math.cos(a), -math.sin(a)
    qx, qy = -uy, ux
    tip, tail, wb, wt = r2 * 0.88, r2 * 0.14, r2 * 0.030, r2 * 0.009
    d2.polygon([(c2 + ux * tip + qx * wt, c2 + uy * tip + qy * wt), (c2 + ux * tip - qx * wt, c2 + uy * tip - qy * wt),
                (c2 - ux * tail - qx * wb, c2 - uy * tail - qy * wb), (c2 - ux * tail + qx * wb, c2 - uy * tail + qy * wb)],
               fill=t["needle"] + (250,))
    d2.ellipse([c2 - r2 * 0.13, c2 - r2 * 0.13, c2 + r2 * 0.13, c2 + r2 * 0.13], fill=(8, 8, 10, 255))
    tt.alpha_composite(with_shadow(tb, blur=n * 0.007, offset=n * 0.004).resize((TACH, TACH), Image.LANCZOS))
    ImageDraw.Draw(tt).text((TACH / 2, TACH / 2 + TACH * 0.47 * 0.36), "3", font=gf(TACH * 0.11), fill=(255, 255, 255, 255), anchor="mm")
    bg.alpha_composite(tt.resize((th, th), Image.LANCZOS), (pad, pad + FACE_H - th))
    bg.alpha_composite(tile, (pad + left, pad))
    bg.convert("RGB").save(os.path.join(OUT, name + "-mockup.png"))


if __name__ == "__main__":
    os.makedirs(OUT, exist_ok=True)
    for name, t in THEMES.items():
        atlas = Image.new("RGBA", (AW, AH), (0, 0, 0, 0))
        plate, marks = face(t)
        atlas.alpha_composite(plate, (0, 0))
        atlas.alpha_composite(marks, (0, MARKS_Y))
        atlas.alpha_composite(glyphs(), (0, GLYPH_Y))
        atlas.alpha_composite(glyphs("R"), (0, GLYPH_Y2))
        tplate, tmarks = tach_face(t)
        atlas.alpha_composite(tplate, (0, TACH_Y))
        atlas.alpha_composite(tmarks, (TACH, TACH_Y))
        mockup(t, atlas, name)
        r, g, b, a = atlas.split()
        pm = Image.merge("RGBA", (ImageChops.multiply(r, a), ImageChops.multiply(g, a), ImageChops.multiply(b, a), a))
        with open(os.path.join(OUT, name + ".bin"), "wb") as fh:
            fh.write(pm.tobytes())
        with open(os.path.join(OUT, name + ".ini"), "w") as fh:
            fh.write("[hud]\nneedle=%02X%02X%02X\ntach_max=%g\ntach_red=%g\n" % (t["needle"] + (t["tach_max"], t["tach_red"])))
    print("done")
