"""Renders the speedometer cluster images into a folder:

  face.png               see-through dial face, 0-160 mph, lime markings
  needle_0000..0640.png  the yellow needle, one picture per 0.25 mph (cropped)
  arc_00..50.png         the vehicle-condition arc on the right, 0..100 % in 2 % steps (cropped)
  parts.txt              where each cropped picture sits on the canvas: name x y w h, as fractions

ViceHook can draw images but not rotate them, so every needle and arc position is its own
picture. All images share one canvas (wider than tall, to fit the arc), so the mod draws them
at the same spot. Usage: python make_dial.py <output folder>
"""
import math
import os
import sys

from PIL import Image, ImageChops, ImageDraw, ImageFilter, ImageFont

OUT = sys.argv[1]
H_PX = 512                 # final height; width is CANVAS_W * H_PX
CANVAS_W = 1.22            # canvas width / height
SS = 3
S = H_PX * SS
W = int(S * CANVAS_W)
C = (S / 2, S / 2)         # dial centre
R = S * 0.47
MAX_MPH = 160
STEPS_PER_MPH = 4
START, SWEEP = 225.0, 270.0
REDLINE = 130

LIME = (170, 230, 60)
YELLOW = (240, 225, 40)
RED = (235, 55, 45)
FONT = "C:/Windows/Fonts/bahnschrift.ttf"

ARC_R = R * 1.13
ARC_FROM, ARC_TO = -42.0, 42.0     # degrees, right side, filled from the bottom up


def font(size, weight=600):
    f = ImageFont.truetype(FONT, int(size))
    f.set_variation_by_axes([weight, 100])
    return f


def ang(mph):
    return math.radians(START - SWEEP * mph / MAX_MPH)


def pt(mph, r):
    a = ang(mph)
    return (C[0] + r * math.cos(a), C[1] - r * math.sin(a))


def canvas():
    return Image.new("RGBA", (W, S), (0, 0, 0, 0))


def with_shadow(layer, blur=S * 0.005, strength=0.8, offset=S * 0.002):
    a = layer.getchannel("A").filter(ImageFilter.GaussianBlur(blur)).point(lambda v: int(v * strength))
    sh = Image.new("RGBA", layer.size, (0, 0, 0, 0))
    sh.putalpha(a)
    sh = ImageChops.offset(sh, int(offset), int(offset))
    out = canvas()
    out.alpha_composite(sh)
    out.alpha_composite(layer)
    return out


PARTS = []


def finish(img, name, crop=False):
    img = img.resize((int(W / SS), H_PX), Image.LANCZOS)
    if crop:
        bb = img.getchannel("A").point(lambda v: 255 if v > 2 else 0).getbbox()
        if bb is None:
            return
        cw, ch = img.size
        PARTS.append("%s %.6f %.6f %.6f %.6f" % (name, bb[0] / cw, bb[1] / ch, (bb[2] - bb[0]) / cw, (bb[3] - bb[1]) / ch))
        img = img.crop(bb)
    img.save(os.path.join(OUT, name), optimize=True)


def face():
    img = canvas()
    d = ImageDraw.Draw(img)
    cx, cy = C
    # see-through face with a soft rim
    d.ellipse([cx - R, cy - R, cx + R, cy + R], fill=(150, 155, 160, 150))
    d.ellipse([cx - R * 0.975, cy - R * 0.975, cx + R * 0.975, cy + R * 0.975], fill=(14, 16, 18, 165))

    marks = canvas()
    m = ImageDraw.Draw(marks)
    ra = R * 0.90
    box = [cx - ra, cy - ra, cx + ra, cy + ra]
    deg = lambda v: -math.degrees(ang(v))
    m.arc(box, start=deg(REDLINE), end=deg(MAX_MPH), fill=RED + (220,), width=int(R * 0.07))
    for mph in range(0, MAX_MPH + 1, 2):
        major, mid = mph % 20 == 0, mph % 10 == 0
        r_in = R * (0.78 if major else 0.83 if mid else 0.885)
        width = int(S * (0.009 if major else 0.006 if mid else 0.003))
        col = (LIME if mph < REDLINE else (255, 110, 95)) + (255 if (major or mid) else 190,)
        m.line([pt(mph, r_in), pt(mph, R * 0.93)], fill=col, width=width)
    f = font(S * 0.075)
    for mph in range(0, MAX_MPH + 1, 20):
        m.text(pt(mph, R * 0.63), str(mph), font=f, fill=(LIME if mph < REDLINE else (255, 110, 95)) + (255,), anchor="mm")
    m.text((cx, cy - R * 0.30), "mph", font=font(S * 0.040, 400), fill=(200, 200, 200, 200), anchor="mm")
    # window for the heading readout (the mod writes into it)
    bw, bh, by = R * 0.34, R * 0.17, cy + R * 0.50
    m.rounded_rectangle([cx - bw / 2, by - bh / 2, cx + bw / 2, by + bh / 2], radius=int(bh * 0.2),
                        fill=(0, 0, 0, 170), outline=(90, 95, 100, 200), width=int(S * 0.003))

    # empty condition arc track and its icon
    ab = [cx - ARC_R, cy - ARC_R, cx + ARC_R, cy + ARC_R]
    m.arc(ab, start=-ARC_TO, end=-ARC_FROM, fill=(0, 0, 0, 150), width=int(S * 0.030))
    m.arc(ab, start=-ARC_TO, end=-ARC_FROM, fill=(255, 255, 255, 60), width=int(S * 0.020))
    ix, iy = cx + ARC_R + S * 0.045, cy
    ir = S * 0.032
    m.ellipse([ix - ir, iy - ir, ix + ir, iy + ir], fill=(0, 0, 0, 200), outline=(220, 220, 220, 220), width=int(S * 0.004))
    m.text((ix, iy), "+", font=font(S * 0.055, 700), fill=(255, 255, 255, 235), anchor="mm")

    img.alpha_composite(with_shadow(marks))
    finish(img, "face.png")


def needle(step):
    mph = step / STEPS_PER_MPH
    layer = canvas()
    d = ImageDraw.Draw(layer)
    cx, cy = C
    a = ang(mph)
    ux, uy = math.cos(a), -math.sin(a)
    px, py = -uy, ux
    tip, tail = R * 0.88, R * 0.14
    wb, wt = S * 0.011, S * 0.003
    d.polygon([
        (cx + ux * tip + px * wt, cy + uy * tip + py * wt),
        (cx + ux * tip - px * wt, cy + uy * tip - py * wt),
        (cx - ux * tail - px * wb, cy - uy * tail - py * wb),
        (cx - ux * tail + px * wb, cy - uy * tail + py * wb),
    ], fill=YELLOW + (250,))
    cr = S * 0.055
    d.ellipse([cx - cr, cy - cr, cx + cr, cy + cr], fill=(8, 8, 10, 255))
    finish(with_shadow(layer, blur=S * 0.007, offset=S * 0.004), "needle_%04d.png" % step, crop=True)


def arc(step):
    frac = step / 50.0
    layer = canvas()
    if frac > 0:
        d = ImageDraw.Draw(layer)
        cx, cy = C
        ab = [cx - ARC_R, cy - ARC_R, cx + ARC_R, cy + ARC_R]
        top = ARC_FROM + (ARC_TO - ARC_FROM) * frac          # filled from ARC_FROM (bottom) upward
        col = LIME if frac > 0.5 else YELLOW if frac > 0.25 else RED
        d.arc(ab, start=-top, end=-ARC_FROM, fill=col + (240,), width=int(S * 0.020))
    finish(layer, "arc_%02d.png" % step, crop=True)


if __name__ == "__main__":
    os.makedirs(OUT, exist_ok=True)
    face()
    for v in range(MAX_MPH * STEPS_PER_MPH + 1):
        needle(v)
    for s in range(51):
        arc(s)
    with open(os.path.join(OUT, "parts.txt"), "w") as fh:
        fh.write("canvas %.4f\n" % CANVAS_W)
        fh.write("\n".join(PARTS) + "\n")
    print("done")
