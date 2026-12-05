"""Workshop preview image (512x512) for the settings item.
Usage: python workshop/make_preview.py workshop/preview.png   (needs Pillow; uses Windows fonts)"""
import sys
from PIL import Image, ImageDraw, ImageFont

W = H = 512
img = Image.new('RGB', (W, H), (24, 22, 30))
d = ImageDraw.Draw(img)


def font(size, bold=True):
    for name in (('segoeuib.ttf' if bold else 'segoeui.ttf'), 'arialbd.ttf'):
        try:
            return ImageFont.truetype('C:/Windows/Fonts/' + name, size)
        except OSError:
            pass
    return ImageFont.load_default()


def centered(y, text, f, fill):
    w = d.textlength(text, font=f)
    d.text(((W - w) / 2, y), text, font=f, fill=fill)


# speed lines
for i, y in enumerate(range(60, 190, 18)):
    d.line([(40 + i * 12, y), (W - 40 - i * 12, y)], fill=(60 + i * 10, 40, 90 + i * 8), width=4)
centered(68, 'HIGH FPS', font(92), (255, 255, 255))
centered(196, 'SETTINGS', font(56), (255, 214, 102))
centered(262, 'in Mod Config Menu', font(32, bold=False), (220, 220, 230))

# menu mock
d.rounded_rectangle([60, 315, W - 60, 437], radius=10, fill=(44, 40, 56), outline=(120, 110, 150), width=2)
d.text((80, 323), '< FPS limit: 144 >', font=font(28), fill=(255, 255, 255))
d.text((80, 361), 'G-Sync / FreeSync / VRR: enabled', font=font(21, bold=False), fill=(190, 230, 190))
d.text((80, 395), 'FPS counter: on', font=font(21, bold=False), fill=(190, 230, 190))

d.rectangle([0, H - 62, W, H], fill=(200, 40, 40))
centered(H - 52, 'REQUIRES HIGH FPS DLL', font(36), (255, 255, 255))
assert img.size == (W, H)
img.save(sys.argv[1])
print('ok')
