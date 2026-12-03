"""Draw SpeedyFTP's 3DS icon (48x48) and banner (256x128) into meta/.

Same look as ftpd's art (green on black, folder outline), with a slanted
name and speed streaks. Needs Pillow and a bold TTF, e.g. DejaVu Sans Bold:
    python tools/make-art.py /usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf
"""
import os
import sys

from PIL import Image, ImageDraw, ImageFont

GREEN = (0, 255, 0, 255)
DIM = (0, 150, 0, 255)
BLACK = (0, 0, 0, 255)
SS = 8  # supersampling factor
SLANT = 0.22  # italic shear

root = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "meta")
font_path = sys.argv[1]


def slanted_text(text, size, fill):
    """Render text, sheared to lean forward, on a transparent layer."""
    font = ImageFont.truetype(font_path, size)
    l, t, r, b = font.getbbox(text)
    w, h = r - l, b - t
    pad = int(h * SLANT) + 2
    layer = Image.new("RGBA", (w + pad * 2, h + 4), (0, 0, 0, 0))
    ImageDraw.Draw(layer).text((pad - l, 2 - t), text, font=font, fill=fill)
    # x' = x + SLANT * (y - h): lean the top to the right
    sheared = layer.transform(layer.size, Image.AFFINE, (1, SLANT, -SLANT * layer.size[1], 0, 1, 0),
                              resample=Image.BICUBIC)
    return sheared.crop(sheared.getbbox())


def streaks(draw, x_right, y_top, y_bottom, lengths, width, fill):
    """Horizontal speed lines ending at x_right, spread from y_top to y_bottom."""
    n = len(lengths)
    for i, length in enumerate(lengths):
        y = y_top + (y_bottom - y_top) * (i + 0.5) / n
        draw.rounded_rectangle((x_right - length, y - width / 2, x_right, y + width / 2), radius=width / 2,
                               fill=fill)


def icon():
    s = 48 * SS
    im = Image.new("RGBA", (s, s), BLACK)
    d = ImageDraw.Draw(im)
    text = slanted_text("SFTP", 13 * SS, GREEN)
    x = s - text.width - 3 * SS
    y = 14 * SS
    streaks(d, x + 3 * SS, y + 2 * SS, y + text.height - 2 * SS, [6 * SS, 3 * SS, 5 * SS], 1.5 * SS, DIM)
    im.alpha_composite(text, (x, y))
    # underline swoosh: a long streak under the name
    d.rounded_rectangle((6 * SS, 35 * SS, 42 * SS, 37 * SS), radius=SS, fill=GREEN)
    d.rounded_rectangle((12 * SS, 39 * SS, 36 * SS, 40.5 * SS), radius=SS, fill=DIM)
    return im.resize((48, 48), Image.LANCZOS)


def banner():
    w, h = 256 * SS, 128 * SS
    im = Image.new("RGBA", (w, h), (0, 0, 0, 0))
    d = ImageDraw.Draw(im)
    # folder, as on ftpd's banner: tab top-left, body below
    line = 3 * SS
    body = (34 * SS, 24 * SS, 222 * SS, 122 * SS)
    d.rounded_rectangle(body, radius=6 * SS, fill=BLACK, outline=GREEN, width=line)
    tab = [(34 * SS, 30 * SS), (34 * SS, 10 * SS), (84 * SS, 10 * SS), (98 * SS, 24 * SS)]
    d.polygon(tab + [(34 * SS, 24 * SS)], fill=BLACK)
    d.line(tab, fill=GREEN, width=line, joint="curve")
    text = slanted_text("SpeedyFTP", 25 * SS, GREEN)
    x = body[2] - text.width - 12 * SS
    y = 58 * SS
    # streaks run out past the folder's left edge
    streaks(d, x + 4 * SS, y + 3 * SS, y + text.height - 3 * SS, [34 * SS, 20 * SS, 28 * SS], 3 * SS, DIM)
    im.alpha_composite(text, (x, y))
    return im.resize((256, 128), Image.LANCZOS)


icon().save(os.path.join(root, "icon.png"))
banner().save(os.path.join(root, "banner.png"))
print("wrote meta/icon.png and meta/banner.png")
