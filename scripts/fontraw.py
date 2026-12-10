"""Vuelca una textura de la fuente (PNG indexado) a .raw para test_font, y al revés, la vuelve a
PNG con la paleta del original y una vista ampliada de las filas de medio ancho.

    python scripts/fontraw.py dump font01.png font01.raw
    python scripts/fontraw.py load font01.raw font01.png salida.png vista.png
"""
import struct
import sys

from PIL import Image


def dump(png, raw):
    im = Image.open(png)
    pal, trns = im.getpalette(), im.info["transparency"]
    alpha = bytes(trns[i] if i < len(trns) else 255 for i in range(16))
    gray = bytes(pal[i * 3] for i in range(16))
    with open(raw, "wb") as f:
        f.write(struct.pack("<HH", *im.size) + alpha + gray + im.tobytes())


def load(raw, orig, out, view):
    d = open(raw, "rb").read()
    w, h = struct.unpack_from("<HH", d)
    im = Image.frombytes("P", (w, h), d[36:])
    o = Image.open(orig)
    im.putpalette(o.getpalette())
    im.info["transparency"] = o.info["transparency"]
    im.save(out, transparency=o.info["transparency"])
    rgba = im.convert("RGBA")
    bg = Image.new("RGBA", rgba.size, (40, 40, 60, 255))
    bg.alpha_composite(rgba)
    bg.crop((0, 0, 512, 48)).resize((2048, 192), Image.NEAREST).save(view)


if __name__ == "__main__":
    {"dump": dump, "load": load}[sys.argv[1]](*sys.argv[2:])
