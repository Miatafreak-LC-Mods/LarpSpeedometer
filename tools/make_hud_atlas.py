"""Makes the artwork for SpeedoHUD.dll (the in-game renderer), one set per theme:

  <out>\<theme>.bin   1024x3072 premultiplied RGBA:
                        y=0     speedometer plate (1024x839)        y=864   glyph row "0123456789NESW" (72x96 cells)
                        y=1024  speedometer markings                y=1888  glyph row "R"
                        y=2048  tachometer plate (512x512) and, at x=512, its markings
                        y=2560  LED row: seven-segment 0-9, r, n and all segments (76x128 cells)
                        y=2704  LED windows: one digit (92x128 at x=0) and three digits (216x128 at x=100)
                        y=2840  the theme's own digits 0-9 in white (96x120 cells): the mod draws the speedometer's numbers
                                with them, so the dial's range can follow the vehicle's top speed
                      The needles and the condition arc are drawn by the mod's shader, so they are not in here.
  <out>\<theme>.ini   what the mod needs to know about the theme: needle colour, tachometer scale, speedometer range, LED readouts

A theme is a dict below. The mod picks one by the game's vehicle class (the scanner's Type); "tuner" is also hud.bin, the
look for every class without a theme of its own.
Usage: python make_hud_atlas.py <output folder> [theme ...]
"""
import math
import os
import sys

from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

OUT = sys.argv[1]
AW, AH, FACE_H = 1024, 3072, 839
TACH_Y, TACH = 2048, 512
MARKS_Y = 1024
GLYPH_Y, GLYPH_W, GLYPH_H, GLYPH_FONT = 864, 72, 96, 74
GLYPH_Y2 = 1888
LED_Y, LED_W, LED_H, LED_DIGIT_H, LED_ADV, LED_PAD = 2560, 76, 128, 84, 58, 8     # the same numbers are in SpeedoHUD.cpp
LED_WIN_Y, LED_WIN3_X = 2704, 100
DIG_Y, DIG_W, DIG_H, DIG_FONT = 2840, 96, 120, 88                                # the same numbers are in SpeedoHUD.cpp
SS = 3
START, SWEEP = 225.0, 270.0
ARC_FROM, ARC_TO = -42.0, 42.0
F = "C:/Windows/Fonts/"

ALU = [(1.0, (60, 62, 66, 255)), (0.983, (205, 208, 212, 255)), (0.951, (120, 123, 128, 255)), (0.936, (20, 20, 22, 255))]
# rim: rings from the outside in, as (radius, colour), radius 1 = the dial's edge; the last one is the face.
# tick: inner end of the long / middle / short marks, then their widths. redstyle: arc, wedge, blocks or dash.
THEMES = {
    # modern import look: see-through face, lime markings, yellow needle. Also hud.bin.
    "tuner": dict(rim=[(1.0, (150, 155, 160, 150)), (0.975, (14, 16, 18, 165))], rim_solid=False,
                  font=("bahnschrift.ttf", 600), num=0.223, s_num=0.16, num_r=0.60, s_num_r=0.63,
                  mark=(170, 230, 60), red_c=(235, 55, 45), red_text=(255, 110, 95), tick=(0.76, 0.83, 0.885, 0.011, 0.007, 0.004),
                  redstyle="arc", needle=(240, 225, 40), labels=("x1000", "rpm", "mph"), label_c=(200, 200, 200),
                  tach_max=8, tach_red=6.5, speed_max=160, speed_red=130, speed_minor=2, led=0),
    # modern commuter car: plain and thin
    "sedan": dict(rim=[(1.0, (70, 74, 80, 255)), (0.968, (18, 19, 22, 235))], font=("segoeui.ttf", None), num=0.20, s_num=0.15, num_r=0.62, s_num_r=0.66,
                  mark=(235, 238, 242), red_c=(225, 50, 45), tick=(0.80, 0.86, 0.895, 0.009, 0.005, 0.003),
                  redstyle="arc", needle=(240, 60, 50), labels=("1/min x 1000", "", "mph"), label_c=(200, 204, 210),
                  tach_max=7, tach_red=6, speed_max=140, led=1),
    # chunky off-roader: heavy numerals and ticks, amber redline
    "suv": dict(rim=[(1.0, (40, 42, 44, 255)), (0.936, (60, 62, 64, 255)), (0.904, (16, 17, 18, 235))], font=("bahnschrift.ttf", 700), num=0.27, s_num=0.19, num_r=0.58, s_num_r=0.64,
                mark=(245, 245, 240), red_c=(255, 140, 0), tick=(0.74, 0.80, 0.84, 0.020, 0.010, 0.006),
                redstyle="blocks", needle=(255, 150, 20), labels=("RPM", "x1000", "MPH"), label_c=(230, 230, 225),
                tach_max=6, tach_red=5, speed_max=140, led=1),
    # classic American look: chrome double rim, cream serif numerals, red wedge, orange needle
    "muscle": dict(rim=[(1.0, (225, 227, 232, 255)), (0.962, (120, 122, 128, 255)), (0.936, (232, 234, 238, 255)), (0.904, (8, 8, 9, 240))],
                   font=("georgiab.ttf", None), num=0.255, s_num=0.175, num_r=0.57, s_num_r=0.64,
                   mark=(240, 232, 205), red_c=(205, 35, 28), tick=(0.76, 0.82, 0.86, 0.013, 0.008, 0.004),
                   redstyle="wedge", needle=(250, 95, 30), labels=("RPM", "x 1000", "MPH"), label_font="georgiai.ttf", label_c=(240, 232, 205),
                   tach_max=6, tach_red=5, speed_max=160, led=0),
    # Italian sports car: solid yellow faces with black numerals, aluminium rim (tach_face / tach_mark apply to both dials)
    "sport": dict(rim=ALU + [(0.919, (10, 10, 12, 240))], tach_face=(250, 205, 0, 255), tach_mark=(12, 12, 14),
                  font=("framd.ttf", None), num=0.24, s_num=0.145, num_r=0.62, s_num_r=0.67,
                  mark=(245, 245, 240), red_c=(215, 25, 30), tick=(0.78, 0.84, 0.875, 0.013, 0.007, 0.004), plain_red=True,
                  redstyle="arc", needle=(230, 45, 30), labels=("giri/min x 1000", "", "mph"), label_font="framdit.ttf", label_c=(235, 235, 230),
                  tach_max=10, tach_red=8.5, speed_max=220, led=1),
    # diesel: numbered in hundreds, green economy band
    "truck": dict(rim=[(1.0, (150, 152, 150, 255)), (0.957, (30, 31, 30, 255)), (0.936, (12, 13, 12, 240))], font=("ariblk.ttf", None), num=0.18, s_num=0.15, num_r=0.60, s_num_r=0.64,
                  mark=(250, 250, 245), red_c=(220, 40, 35), tick=(0.77, 0.83, 0.87, 0.016, 0.009, 0.005),
                  redstyle="arc", needle=(250, 250, 245), labels=("RPM x100", "DIESEL", "MPH"), label_font="arialbi.ttf", label_c=(230, 230, 225),
                  green=(1.1, 1.6), tach_max=3, tach_red=2.5, speed_max=100, led=1),
    # 1970s pickup: slab numerals on a warm brown face, dashed redline
    "pickup": dict(rim=[(1.0, (205, 200, 188, 255)), (0.957, (60, 52, 44, 255)), (0.936, (24, 22, 20, 240))], font=("ROCKB.TTF", None), num=0.265, s_num=0.185, num_r=0.57, s_num_r=0.63,
                   mark=(240, 225, 190), red_c=(215, 70, 30), tick=(0.75, 0.82, 0.86, 0.016, 0.009, 0.005),
                   redstyle="dash", needle=(245, 120, 35), labels=("RPM", "X 1000", "MPH"), label_font="ROCK.TTF", label_c=(240, 225, 190),
                   tach_max=5, tach_red=4, speed_max=120, led=0),
}


def fnt(name, size, weight=None):
    f = ImageFont.truetype(F + name, int(size))
    if weight:
        f.set_variation_by_axes([weight, 100])
    return f


def with_shadow(layer, blur, offset, strength=0.8):
    a = layer.getchannel("A").filter(ImageFilter.GaussianBlur(blur)).point(lambda v: int(v * strength))
    sh = Image.new("RGBA", layer.size, (0, 0, 0, 0))
    sh.putalpha(a)
    sh = ImageChops.offset(sh, int(offset), int(offset))
    out = Image.new("RGBA", layer.size, (0, 0, 0, 0))
    out.alpha_composite(sh)
    out.alpha_composite(layer)
    return out


def dial(t, size, cx, cy, r, vmax, red, major, mid, minor, label_of, num_size, num_r, mark, face=None, numbers=True):
    """One dial on a canvas of `size`: returns (plate, markings). Values run 0..vmax over the 270 degree sweep."""
    plate = Image.new("RGBA", size, (0, 0, 0, 0))
    marks = Image.new("RGBA", size, (0, 0, 0, 0))
    solid = t.get("rim_solid", True)                 # a see-through theme keeps its rim on the plate, so it fades with it
    pd, md = ImageDraw.Draw(plate), ImageDraw.Draw(marks)
    box = lambda rr: [cx - r * rr, cy - r * rr, cx + r * rr, cy + r * rr]
    rings = list(t["rim"])
    if face:
        rings[-1] = (rings[-1][0], face)
    for i, (rr, col) in enumerate(rings):
        last = i == len(rings) - 1
        if last or not solid:                         # the face (coloured or not) is the plate: hud.ini's background sets how solid it is
            pd.ellipse(box(rr), fill=col)
        else:
            md.ellipse(box(rr), fill=col)
    if solid:                                         # the rim is a ring: cut the face out of the markings layer
        hole = Image.new("L", size, 0)
        ImageDraw.Draw(hole).ellipse(box(t["rim"][-1][0]), fill=255)
        marks.paste((0, 0, 0, 0), mask=hole)
        md = ImageDraw.Draw(marks)
    k = t["rim"][-1][0] / 0.968                       # everything on the face scales with the visible face
    a_of = lambda v: math.radians(START - SWEEP * v / vmax)
    p = lambda v, rr: (cx + r * rr * k * math.cos(a_of(v)), cy - r * rr * k * math.sin(a_of(v)))
    arc = lambda v0, v1, rr, col, w: md.arc(box(rr * k), start=-math.degrees(a_of(v0)), end=-math.degrees(a_of(v1)), fill=col, width=int(r * w * k))
    t_maj, t_mid, t_min, w_maj, w_mid, w_min = t["tick"]
    rc, t_out = t["red_c"], 0.93
    if "green" in t and face is None and vmax == t["tach_max"]:
        arc(t["green"][0], t["green"][1], 0.90, (60, 190, 80, 230), 0.065)
    style = t["redstyle"] if red < vmax else "none"
    if style == "arc":
        arc(red, vmax, 0.90, rc + (230,), 0.07)
    if style == "wedge":
        arc(red, vmax, t_out, rc + (235,), t_out - t_maj + 0.01)
    if style in ("blocks", "dash"):
        n_seg = max(3, int(round((vmax - red) / vmax * (30 if style == "blocks" else 60))))
        for i in range(n_seg):
            v0 = red + (vmax - red) * i / n_seg
            v1 = red + (vmax - red) * (i + (0.82 if style == "blocks" else 0.55)) / n_seg
            arc(v0, v1, t_out if style == "blocks" else 0.90, rc + (240,), 0.10 if style == "blocks" else 0.065)
    steps = int(round(vmax / minor))
    for i in range(steps + 1):
        v = i * minor
        is_major = abs(v / major - round(v / major)) < 1e-6
        is_mid = abs(v / mid - round(v / mid)) < 1e-6
        inred = v >= red - 1e-6
        col = (255, 255, 255) if inred and style == "wedge" else t.get("red_text", rc) if inred and not t.get("plain_red") else mark
        md.line([p(v, t_maj if is_major else t_mid if is_mid else t_min), p(v, t_out)],
                fill=col + (255 if is_major or is_mid else 195,), width=max(1, int(r * 2.128 * (w_maj if is_major else w_mid if is_mid else w_min))))
    f = fnt(t["font"][0], r * num_size * k, t["font"][1])
    v = 0.0
    while numbers and v <= vmax + 1e-6:
        inred = v >= red - 1e-6 and not t.get("plain_red")
        md.text(p(v, num_r), label_of(v), font=f, fill=(t.get("red_text", rc) if inred else mark) + (255,), anchor="mm")
        v += major
    return plate, marks, md


def label(md, t, text, x, y, size, col=None):
    if text:
        md.text((x, y), text, font=fnt(t.get("label_font", t["font"][0]), size, 400 if t["font"][1] else None), fill=(col or t["label_c"]) + (200,), anchor="mm")


def speedo_face(t):
    S = FACE_H * SS
    size, cx, cy, r = (AW * SS, S), S / 2, S / 2, S * 0.47
    top = t["speed_max"]
    step = 10 if top <= 100 else 20
    plate, marks, md = dial(t, size, cx, cy, r, top, t.get("speed_red", top + 1), step, step / 2, t.get("speed_minor", 5),
                            lambda v: str(int(round(v))), t["s_num"] * (0.85 if top / step > 9 else 1), t["s_num_r"], t.get("tach_mark", t["mark"]), face=t.get("tach_face"), numbers=False)   # the mod draws the numbers
    k = t["rim"][-1][0] / 0.968
    label(md, t, t["labels"][2], cx, cy - r * 0.30 * k, S * 0.040, t.get("tach_mark") if t.get("tach_face") else None)
    bw, bh, by = r * 0.34, r * 0.17, cy + r * 0.50
    md.rounded_rectangle([cx - bw / 2, by - bh / 2, cx + bw / 2, by + bh / 2], radius=int(bh * 0.2), fill=(0, 0, 0, 170), outline=(90, 95, 100, 200), width=int(S * 0.003))
    arc_r = r * 1.09
    ix, iy, ir = cx + arc_r + S * 0.045, cy, S * 0.032
    md.ellipse([ix - ir, iy - ir, ix + ir, iy + ir], fill=(0, 0, 0, 200), outline=(220, 220, 220, 220), width=int(S * 0.004))
    md.text((ix, iy), "+", font=fnt("bahnschrift.ttf", S * 0.055, 700), fill=(255, 255, 255, 235), anchor="mm")
    marks = with_shadow(marks, S * 0.005, S * 0.002, 0.8 if not t.get("tach_face") else 0.35)
    # condition bar: the full length, faint; the shader draws the solid part over it. No shadow under it.
    faint = Image.new("RGBA", size, (0, 0, 0, 0))
    ImageDraw.Draw(faint).arc([cx - arc_r, cy - arc_r, cx + arc_r, cy + arc_r], start=-ARC_TO, end=-ARC_FROM, fill=(170, 230, 60, 77), width=int(S * 0.020))
    marks.alpha_composite(faint)
    return plate.resize((AW, FACE_H), Image.LANCZOS), marks.resize((AW, FACE_H), Image.LANCZOS)


def tach_face(t):
    n = TACH * SS
    c, r = n / 2, n * 0.47
    mx, red = float(t["tach_max"]), float(t["tach_red"])
    low = mx <= 4                                    # a diesel's scale: numbered in hundreds, every 500
    plate, marks, md = dial(t, (n, n), c, c, r, mx, red, 0.5 if low else 1, 0.5, 0.1 if low else 0.2,
                            (lambda v: str(int(round(v * 10)))) if low else (lambda v: str(int(round(v)))),
                            t["num"] * (0.8 if mx > 9 else 1), t["num_r"], t.get("tach_mark", t["mark"]), face=t.get("tach_face"))
    k = t["rim"][-1][0] / 0.968
    lc = t.get("tach_mark") if t.get("tach_face") else None
    label(md, t, t["labels"][0], c, c - r * 0.30 * k, n * 0.050, lc)
    label(md, t, t["labels"][1], c, c + r * 0.72 * k, n * 0.050, lc)
    marks = with_shadow(marks, n * 0.005, n * 0.002, 0.8 if not t.get("tach_face") else 0.35)
    return plate.resize((TACH, TACH), Image.LANCZOS), marks.resize((TACH, TACH), Image.LANCZOS)


def glyphs(chars="0123456789NESW"):
    row = Image.new("RGBA", (AW, GLYPH_H), (0, 0, 0, 0))
    d = ImageDraw.Draw(row)
    f = fnt("bahnschrift.ttf", GLYPH_FONT, 600)
    for i, ch in enumerate(chars):
        d.text((i * GLYPH_W + GLYPH_W / 2, GLYPH_H / 2), ch, font=f, fill=(255, 255, 255, 255), anchor="mm")
    return row


SEG = ["abcdef", "bc", "abged", "abgcd", "fgbc", "afgcd", "afgedc", "abc", "abcdefg", "abcdfg", "eg", "ceg", "abcdefg"]   # 0-9, r, n, all


def digit_row(t):
    """The theme's digits in white, for the speedometer's numbers (the mod tints and places them)."""
    row = Image.new("RGBA", (AW, DIG_H), (0, 0, 0, 0))
    d = ImageDraw.Draw(row)
    f = fnt(t["font"][0], DIG_FONT, t["font"][1])
    for i in range(10):
        d.text((i * DIG_W + DIG_W / 2, DIG_H / 2), str(i), font=f, fill=(255, 255, 255, 255), anchor="mm")
    return row


def digit_advance(t):
    f = fnt(t["font"][0], DIG_FONT, t["font"][1])
    return max(f.getlength(str(i)) for i in range(10)) / DIG_FONT


def led_row():
    """Seven-segment cells in white (the mod tints them): lit segments with a soft glow. The last cell has every segment, for the unlit look."""
    s = SS
    row = Image.new("RGBA", (AW * s, LED_H * s), (0, 0, 0, 0))
    h, w = LED_DIGIT_H * s, LED_DIGIT_H * 0.56 * s
    th, sl = h * 0.13, 0.10
    for i, segs in enumerate(SEG):
        cell = Image.new("RGBA", (LED_W * s, LED_H * s), (0, 0, 0, 0))
        d = ImageDraw.Draw(cell)
        x0, y0, m, g = (LED_W * s - w) / 2, (LED_H * s - h) / 2, h / 2, th * 0.12
        hbar = lambda y: [(th * 0.5 + g, y), (th + g, y - th / 2), (w - th - g, y - th / 2), (w - th * 0.5 - g, y), (w - th - g, y + th / 2), (th + g, y + th / 2)]
        vbar = lambda x, a, b: [(x, a + g), (x + th / 2, a + th / 2 + g), (x + th / 2, b - th / 2 - g), (x, b - g), (x - th / 2, b - th / 2 - g), (x - th / 2, a + th / 2 + g)]
        shapes = {"a": hbar(th / 2), "g": hbar(m), "d": hbar(h - th / 2), "f": vbar(th / 2, th / 2, m), "b": vbar(w - th / 2, th / 2, m),
                  "e": vbar(th / 2, m, h - th / 2), "c": vbar(w - th / 2, m, h - th / 2)}
        for name in segs:
            d.polygon([(x0 + x + (m - y) * sl, y0 + y) for x, y in shapes[name]], fill=(255, 255, 255, 255))
        if i < 12:                                   # glow round lit digits only
            glow = Image.new("RGBA", cell.size, (255, 255, 255, 0))
            glow.putalpha(cell.getchannel("A").filter(ImageFilter.GaussianBlur(h * 0.07)).point(lambda v: int(v * 0.6)))
            glow.alpha_composite(cell)
            cell = glow
        row.alpha_composite(cell, (i * LED_W * s, 0))
    return row.resize((AW, LED_H), Image.LANCZOS)


def led_window(digits):
    s = SS
    w, h = (LED_W + (digits - 1) * LED_ADV + 2 * LED_PAD) * s, LED_H * s
    img = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)
    inset = 6 * s
    d.rounded_rectangle([inset, inset, w - 1 - inset, h - 1 - inset], radius=14 * s, fill=(78, 80, 84, 255))
    d.rounded_rectangle([inset + 3 * s, inset + 3 * s, w - 1 - inset - 3 * s, h - 1 - inset - 3 * s], radius=11 * s, fill=(5, 5, 6, 255))
    return img.resize((w // s, h // s), Image.LANCZOS)


if __name__ == "__main__":
    os.makedirs(OUT, exist_ok=True)
    row1, row2, leds, win1, win3 = glyphs(), glyphs("R"), led_row(), led_window(1), led_window(3)
    for name, t in THEMES.items():
        if len(sys.argv) > 2 and name not in sys.argv[2:]:
            continue
        atlas = Image.new("RGBA", (AW, AH), (0, 0, 0, 0))
        plate, marks = speedo_face(t)
        atlas.alpha_composite(plate, (0, 0))
        atlas.alpha_composite(marks, (0, MARKS_Y))
        atlas.alpha_composite(row1, (0, GLYPH_Y))
        atlas.alpha_composite(row2, (0, GLYPH_Y2))
        tplate, tmarks = tach_face(t)
        atlas.alpha_composite(tplate, (0, TACH_Y))
        atlas.alpha_composite(tmarks, (TACH, TACH_Y))
        atlas.alpha_composite(leds, (0, LED_Y))
        atlas.alpha_composite(win1, (0, LED_WIN_Y))
        atlas.alpha_composite(win3, (LED_WIN3_X, LED_WIN_Y))
        atlas.alpha_composite(digit_row(t), (0, DIG_Y))
        r, g, b, a = atlas.split()
        pm = Image.merge("RGBA", (ImageChops.multiply(r, a), ImageChops.multiply(g, a), ImageChops.multiply(b, a), a))
        with open(os.path.join(OUT, name + ".bin"), "wb") as fh:
            fh.write(pm.tobytes())
        with open(os.path.join(OUT, name + ".ini"), "w") as fh:
            fh.write("[hud]\nneedle=%02X%02X%02X\ntach_max=%g\ntach_red=%g\nspeed_max=%g\nled=%d\n" % (t["needle"] + (t["tach_max"], t["tach_red"], t["speed_max"], t["led"])))
            top = t["speed_max"]; step = 10 if top <= 100 else 20; kk = t["rim"][-1][0] / 0.968
            numc = t.get("tach_mark", t["mark"]); redc = t.get("red_text", t["red_c"])
            fh.write("; the speedometer's numbers: how many steps the dial has, their size and distance from the centre (in dial radii), colours\n")
            fh.write("speed_steps=%d\nnum_size=%.4f\nnum_r=%.4f\nnum_advance=%.3f\nnumber=%02X%02X%02X\nnumber_red=%02X%02X%02X\nspeed_red=%.4f\nnumber_shadow=%d\n" % (
                (round(top / step), t["s_num"] * (0.85 if top / step > 9 else 1) * kk, t["s_num_r"] * kk, digit_advance(t)) + numc + redc +
                (t["speed_red"] / top if "speed_red" in t else 2, 0 if t.get("tach_face") else 1)))
            if t.get("tach_face"):
                fh.write("; a coloured face only reads when it is solid: this look ignores hud.ini's background\nbackground=100\n")
        print(name)
    print("done")
