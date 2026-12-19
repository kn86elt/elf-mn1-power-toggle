#!/usr/bin/env python3
"""Generate ElfMn1Toggle.ico / icon.png.

Motif: a portrait spatial-reality display (ELF-MN1) with a 3D cube
floating in front of it and a power indicator. Drawn at 4x and
downscaled so small tray sizes stay readable.
"""
from PIL import Image, ImageDraw

S = 1024  # supersampled canvas


def lerp(a, b, t):
    return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(3))


def draw():
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    d = ImageDraw.Draw(img)

    # background: rounded square, deep navy -> indigo diagonal gradient
    bg = Image.new("RGBA", (S, S))
    bd = ImageDraw.Draw(bg)
    top, bottom = (13, 27, 62), (46, 16, 101)
    for y in range(S):
        bd.line([(0, y), (S, y)], fill=lerp(top, bottom, y / S) + (255,))
    mask = Image.new("L", (S, S), 0)
    ImageDraw.Draw(mask).rounded_rectangle([8, 8, S - 8, S - 8], radius=210, fill=255)
    img.paste(bg, (0, 0), mask)
    d = ImageDraw.Draw(img)

    # soft glow behind the display
    glow = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    gd = ImageDraw.Draw(glow)
    for r in range(340, 0, -20):
        a = int(70 * (1 - r / 340))
        gd.ellipse([512 - r, 500 - r, 512 + r, 500 + r], fill=(56, 189, 248, a))
    img.alpha_composite(glow)
    d = ImageDraw.Draw(img)

    # display body: portrait rounded rectangle (ELF-MN1 is 1:2 portrait)
    x0, y0, x1, y1 = 322, 130, 702, 890
    d.rounded_rectangle([x0, y0, x1, y1], radius=56, fill=(10, 15, 35, 255),
                        outline=(226, 232, 240, 255), width=26)
    # screen gradient
    scr = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    sd = ImageDraw.Draw(scr)
    stop, sbot = (8, 47, 73), (88, 28, 135)
    for y in range(y0, y1):
        sd.line([(x0, y), (x1, y)], fill=lerp(stop, sbot, (y - y0) / (y1 - y0)) + (255,))
    smask = Image.new("L", (S, S), 0)
    ImageDraw.Draw(smask).rounded_rectangle([x0 + 26, y0 + 26, x1 - 26, y1 - 26],
                                            radius=38, fill=255)
    img.paste(scr, (0, 0), smask)
    d = ImageDraw.Draw(img)

    # 3D cube floating in the screen (isometric)
    cx, cy, r = 512, 470, 150
    top_v = [(cx, cy - r), (cx + r * 0.87, cy - r * 0.5),
             (cx, cy), (cx - r * 0.87, cy - r * 0.5)]
    left_v = [(cx - r * 0.87, cy - r * 0.5), (cx, cy),
              (cx, cy + r), (cx - r * 0.87, cy + r * 0.5)]
    right_v = [(cx, cy), (cx + r * 0.87, cy - r * 0.5),
               (cx + r * 0.87, cy + r * 0.5), (cx, cy + r)]
    d.polygon(top_v, fill=(125, 211, 252, 255))
    d.polygon(left_v, fill=(56, 189, 248, 255))
    d.polygon(right_v, fill=(167, 139, 250, 255))
    for poly in (top_v, left_v, right_v):
        d.line(poly + [poly[0]], fill=(240, 249, 255, 255), width=10, joint="curve")

    # eye-tracking dots above the cube
    for dx in (-70, 70):
        d.ellipse([cx + dx - 17, 232, cx + dx + 17, 266], fill=(226, 232, 240, 255))

    # power indicator at the bottom of the screen
    d.ellipse([cx - 20, 762, cx + 20, 802], fill=(74, 222, 128, 255))

    # stand
    d.rounded_rectangle([432, 912, 592, 946], radius=17, fill=(148, 163, 184, 255))

    return img


def main():
    master = draw()
    master.resize((256, 256), Image.LANCZOS).save("icon.png")
    sizes = [(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)]
    master.save("ElfMn1Toggle.ico", format="ICO", sizes=sizes)
    print("wrote icon.png and ElfMn1Toggle.ico")


if __name__ == "__main__":
    main()
