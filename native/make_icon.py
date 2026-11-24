# Generates app.ico (run manually; the .ico is committed). Needs Pillow.
from PIL import Image, ImageDraw
S = 1024
im = Image.new("RGBA", (S, S), (0, 0, 0, 0))
d = ImageDraw.Draw(im)
d.rounded_rectangle((0, 0, S - 1, S - 1), radius=S // 5, fill=(17, 17, 17, 255))
n, pad = 5, S * 0.17
step = (S - 2 * pad) / (n - 1)
for r in range(n):
    for c in range(n):
        x, y = pad + c * step, pad + r * step
        if r in (0, n - 1) or c in (0, n - 1):
            rad, col = S * 0.062, (255, 255, 255, 255)
        else:
            rad, col = S * 0.03, (60, 60, 60, 255)
        if (r, c) == (2, 2):
            rad, col = S * 0.13, (215, 25, 33, 255)
        d.ellipse((x - rad, y - rad, x + rad, y + rad), fill=col)
im.save("app.ico", sizes=[(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (256, 256)])
