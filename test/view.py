import sys, numpy as np
from PIL import Image
for mode in ("sdr", "hdr"):
    a = np.fromfile(sys.argv[1] + f"/out-{mode}.raw", dtype=np.uint32).reshape(1080, 1920)
    rgb = np.stack([(a >> s) & 1023 for s in (0, 10, 20)], -1).astype(np.float64) / 1023
    if mode == "hdr":   # PQ -> nits -> show 203 nits as white, 2020 -> 709
        m1, m2, c1, c2, c3 = 0.1593017578125, 78.84375, 0.8359375, 18.8515625, 18.6875
        e = np.power(rgb, 1 / m2); lin = np.power(np.maximum(e - c1, 0) / (c2 - c3 * e), 1 / m1) * 10000 / 203
        M = np.array([[1.6605, -0.5876, -0.0728], [-0.1246, 1.1329, -0.0083], [-0.0182, -0.1006, 1.1187]])
        rgb = np.power(np.clip(lin @ M.T, 0, 1), 1 / 2.2)
    Image.fromarray((rgb * 255 + 0.5).astype(np.uint8)).crop((1020, 640, 1920, 1080)).save(sys.argv[1] + f"/out-{mode}.png")
