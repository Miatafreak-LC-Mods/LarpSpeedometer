import sys
from PIL import Image, ImageDraw, ImageFont
d = sys.argv[1]
parts = {}
for ln in open(f"{d}/parts.txt"):
    s = ln.split()
    if len(s) == 5: parts[s[0]] = tuple(map(float, s[1:]))
f = Image.open(f"{d}/face.png"); W, H = f.size
def put(img, name):
    x, y, w, h = parts[name]; img.alpha_composite(Image.open(f"{d}/{name}"), (round(x * W), round(y * H)))
bg = Image.new("RGBA", (W + 60, H + 110))
px = bg.load()
for yy in range(bg.size[1]):
    for xx in range(bg.size[0]):
        g = 105 + (xx * 7 + yy * 3) % 23; px[xx, yy] = (g, g, g + 4, 255)
ImageDraw.Draw(bg).polygon([(0, 120), (300, 0), (330, 0), (0, 150)], fill=(235, 225, 120, 255))
t = Image.new("RGBA", f.size); t.alpha_composite(f); put(t, "arc_36.png"); put(t, "needle_0270.png")
td = ImageDraw.Draw(t); cx = W * 0.5 / 1.22
fb = lambda s: ImageFont.truetype("C:/Windows/Fonts/bahnschrift.ttf", s)
td.text((cx, H * (0.5 + 0.47 * 0.50)), "NE", font=fb(30), fill=(255, 190, 40), anchor="mm")
td.text((cx, H * (0.5 + 0.47 * 0.26)), "67", font=fb(36), fill=(255, 255, 255), anchor="mm")
bg.alpha_composite(t, (30, 20))
dr = ImageDraw.Draw(bg); bx, by, bw, bh = 30 + cx + 0.30 / 1.22 * W, 20 + H * 0.88, 0.40 * H * 1.6 * 9 / 16, 0.13 * H
dr.rectangle([bx, by, bx + bw, by + bh], fill=(70, 80, 30, 204))
dr.text((bx + bw - 6, by + bh * 0.2), "trip mi", font=fb(13), fill=(220, 240, 150), anchor="rm")
dr.text((bx + bw - 6, by + bh * 0.65), "012.4", font=fb(32), fill=(220, 240, 150), anchor="rm")
bg.save(f"{d}/../preview_cluster.png")
