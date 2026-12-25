"""Generate the ASCII Wallpaper icon (mint prompt on a deep terminal tile)."""
from pathlib import Path
from PIL import Image, ImageDraw, ImageFilter

ROOT = Path(__file__).resolve().parent
S = 1024


def lerp(a, b, t):
    return tuple(round(a[i] + (b[i] - a[i]) * t) for i in range(len(a)))


# Rounded-square mask and deep green-blue vertical gradient.
mask = Image.new("L", (S, S), 0)
ImageDraw.Draw(mask).rounded_rectangle((44, 44, S - 44, S - 44), radius=224, fill=255)

gradient = Image.new("RGBA", (S, S), (0, 0, 0, 0))
pix = gradient.load()
for y in range(S):
    t = y / (S - 1)
    base = lerp((25, 47, 53), (7, 15, 24), t)
    for x in range(S):
        # Gentle light falloff from the upper-left corner.
        d = min(1.0, ((x - 210) ** 2 + (y - 170) ** 2) ** 0.5 / 850.0)
        pix[x, y] = lerp(base, (8, 17, 25), d) + (255,)
icon = Image.new("RGBA", (S, S), (0, 0, 0, 0))
icon.paste(gradient, (0, 0), mask)

# Subtle inner rim.
rim = Image.new("RGBA", (S, S), (0, 0, 0, 0))
ImageDraw.Draw(rim).rounded_rectangle((72, 72, S - 72, S - 72), radius=198, outline=(73, 140, 112, 150), width=14)
icon = Image.alpha_composite(icon, Image.composite(rim, Image.new("RGBA", (S, S), (0, 0, 0, 0)), mask))

# Faint ASCII texture in the tile, visible mostly at large sizes.
texture = Image.new("RGBA", (S, S), (0, 0, 0, 0))
td = ImageDraw.Draw(texture)
try:
    from PIL import ImageFont
    font = ImageFont.truetype(r"C:\Windows\Fonts\consola.ttf", 58)
    rows = ["01001", "::..", "++**#", "::.."]
    for row, y in enumerate((160, 205, 795, 840)):
        for col in range(0, 26):
            ch = rows[row][(col + row) % len(rows[row])]
            td.text((150 + col * 32, y), ch, font=font, fill=(110, 190, 155, 20))
except Exception:
    pass
texture.putalpha(Image.composite(texture.getchannel("A"), Image.new("L", (S, S), 0), mask))
icon = Image.alpha_composite(icon, texture)

chevron = [(292, 302), (492, 512), (292, 722)]
bar = [(568, 712), (750, 712)]
line_w = 112

# Soft glow behind the prompt.
glow = Image.new("RGBA", (S, S), (0, 0, 0, 0))
gd = ImageDraw.Draw(glow)
gd.line(chevron, fill=(83, 230, 151, 180), width=line_w, joint="curve")
for p in (chevron[0], chevron[-1]):
    r = line_w // 2
    gd.ellipse((p[0] - r, p[1] - r, p[0] + r, p[1] + r), fill=(83, 230, 151, 180))
gd.line(bar, fill=(255, 183, 91, 150), width=line_w)
for p in (bar[0], bar[-1]):
    r = line_w // 2
    gd.ellipse((p[0] - r, p[1] - r, p[0] + r, p[1] + r), fill=(255, 183, 91, 150))
glow = glow.filter(ImageFilter.GaussianBlur(38))
icon = Image.alpha_composite(icon, Image.composite(glow, Image.new("RGBA", (S, S), (0, 0, 0, 0)), mask))

# Colored dots: a quiet hint of the colored ASCII video palette.
dots = Image.new("RGBA", (S, S), (0, 0, 0, 0))
dd = ImageDraw.Draw(dots)
for cx, color in ((742, (94, 218, 255, 255)), (824, (255, 131, 174, 255)), (906, (255, 208, 112, 255))):
    rr = 18
    dd.ellipse((cx - rr, 206 - rr, cx + rr, 206 + rr), fill=color)
icon = Image.alpha_composite(icon, dots)

# Main prompt: mint chevron, warm amber cursor.
draw = ImageDraw.Draw(icon)
draw.line(chevron, fill=(119, 237, 165, 255), width=line_w, joint="curve")
for p in (chevron[0], chevron[-1]):
    r = line_w // 2
    draw.ellipse((p[0] - r, p[1] - r, p[0] + r, p[1] + r), fill=(119, 237, 165, 255))
draw.line(bar, fill=(255, 194, 107, 255), width=line_w)
for p in (bar[0], bar[-1]):
    r = line_w // 2
    draw.ellipse((p[0] - r, p[1] - r, p[0] + r, p[1] + r), fill=(255, 194, 107, 255))

# Crisp highlight along the top of the chevron for a polished large icon.
highlight = Image.new("RGBA", (S, S), (0, 0, 0, 0))
hd = ImageDraw.Draw(highlight)
hd.line([(296, 316), (476, 498)], fill=(205, 255, 224, 120), width=24, joint="curve")
for p in ((296, 316), (476, 498)):
    rr = 12
    hd.ellipse((p[0] - rr, p[1] - rr, p[0] + rr, p[1] + rr), fill=(205, 255, 224, 120))
icon = Image.alpha_composite(icon, highlight.filter(ImageFilter.GaussianBlur(5)))

icon.save(ROOT / "app.png")
icon.resize((256, 256), Image.Resampling.LANCZOS).save(ROOT / "app-256.png")
icon.save(ROOT / "app.ico", format="ICO", sizes=[(16, 16), (20, 20), (24, 24), (32, 32), (40, 40), (48, 48), (64, 64), (128, 128), (256, 256)])
print("icon generated", (ROOT / "app.ico").stat().st_size)
