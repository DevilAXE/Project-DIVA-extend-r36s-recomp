"""Genera el ícono de DivaExtendRecomp (launcher y juego): assets/icono.ico y assets/icono.png.

    python scripts/icono.py

Diseño original (no usa arte del juego ni de la personaje): un cuadrado redondeado turquesa
(#39C5BB, el color de la serie), una nota musical blanca con la bandera en rosa (#E4007F) y
dos destellos. Se dibuja a 1024 px y se reduce a los tamaños de Windows (16–256).
"""
import math
import os

from PIL import Image, ImageDraw, ImageFilter

S = 1024
TEAL_LIGHT, TEAL, TEAL_DARK = (134, 222, 214), (57, 197, 187), (16, 112, 118)
PINK, WHITE = (228, 0, 127), (255, 255, 255)


def lerp(a, b, t):
    return tuple(int(a[i] + (b[i] - a[i]) * t) for i in range(3))


def rounded_mask(size, radius):
    m = Image.new("L", (size, size), 0)
    ImageDraw.Draw(m).rounded_rectangle((0, 0, size - 1, size - 1), radius, fill=255)
    return m


def bezier(p0, p1, p2, p3, n=200):
    for i in range(n + 1):
        t = i / n
        u = 1 - t
        yield (u ** 3 * p0[0] + 3 * u * u * t * p1[0] + 3 * u * t * t * p2[0] + t ** 3 * p3[0],
               u ** 3 * p0[1] + 3 * u * u * t * p1[1] + 3 * u * t * t * p2[1] + t ** 3 * p3[1])


def stroke(draw, points, width_from, width_to, color):
    pts = list(points)
    for i, (x, y) in enumerate(pts):
        w = width_from + (width_to - width_from) * i / (len(pts) - 1)
        draw.ellipse((x - w / 2, y - w / 2, x + w / 2, y + w / 2), fill=color)


def sparkle(draw, cx, cy, r, color):
    # estrella de cuatro puntas: dos rombos finos cruzados
    k = r * 0.22
    draw.polygon([(cx, cy - r), (cx + k, cy), (cx, cy + r), (cx - k, cy)], fill=color)
    draw.polygon([(cx - r, cy), (cx, cy - k), (cx + r, cy), (cx, cy + k)], fill=color)


def build():
    # fondo: degradado diagonal turquesa claro → turquesa → oscuro
    bg = Image.new("RGB", (S, S))
    px = bg.load()
    for y in range(S):
        for x in range(S):
            t = (x * 0.45 + y * 0.55) / S
            px[x, y] = lerp(TEAL_LIGHT, TEAL, t / 0.6) if t < 0.6 else lerp(TEAL, TEAL_DARK, (t - 0.6) / 0.4)
    img = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    img.paste(bg, (0, 0), rounded_mask(S, 230))

    # brillo suave arriba a la izquierda
    glow = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    ImageDraw.Draw(glow).ellipse((-200, -260, 700, 520), fill=(255, 255, 255, 70))
    glow = glow.filter(ImageFilter.GaussianBlur(90))
    img = Image.alpha_composite(img, Image.composite(glow, Image.new("RGBA", (S, S)), rounded_mask(S, 230)))

    # sombra de la nota
    shadow = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    sd = ImageDraw.Draw(shadow)
    note = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    nd = ImageDraw.Draw(note)

    def draw_note(d, dx, dy, color_note, color_flag):
        # cabeza: elipse inclinada
        head = Image.new("L", (S, S), 0)
        ImageDraw.Draw(head).ellipse((300 + dx, 640 + dy, 590 + dx, 840 + dy), fill=255)
        head = head.rotate(22, center=(445 + dx, 740 + dy), resample=Image.BICUBIC)
        d.bitmap((0, 0), head, fill=color_note)
        # plica
        d.rounded_rectangle((540 + dx, 250 + dy, 592 + dx, 735 + dy), 26, fill=color_note)
        # bandera en curva, más fina al final
        stroke(d, bezier((566 + dx, 270 + dy), (700 + dx, 300 + dy), (800 + dx, 420 + dy), (735 + dx, 590 + dy)), 64, 22, color_flag)

    draw_note(sd, 14, 22, (0, 60, 66, 120), (0, 60, 66, 120))
    shadow = shadow.filter(ImageFilter.GaussianBlur(16))
    draw_note(nd, 0, 0, WHITE + (255,), PINK + (255,))
    img = Image.alpha_composite(img, shadow)
    img = Image.alpha_composite(img, note)

    # destellos
    spark = Image.new("RGBA", (S, S), (0, 0, 0, 0))
    spd = ImageDraw.Draw(spark)
    sparkle(spd, 250, 300, 95, WHITE + (235,))
    sparkle(spd, 330, 470, 45, WHITE + (200,))
    sparkle(spd, 800, 790, 55, (255, 220, 240, 220))
    img = Image.alpha_composite(img, spark)
    return img


def main():
    root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
    out = os.path.join(root, "assets")
    os.makedirs(out, exist_ok=True)
    img = build()
    img.resize((256, 256), Image.LANCZOS).save(os.path.join(out, "icono.png"))
    sizes = [(16, 16), (24, 24), (32, 32), (48, 48), (64, 64), (128, 128), (256, 256)]
    img.save(os.path.join(out, "icono.ico"), sizes=sizes)
    # vista previa de los tamaños pequeños (para revisar que se lea)
    prev = Image.new("RGBA", (16 + 24 + 32 + 48 + 64 + 128 + 256 + 8 * 8, 256), (40, 40, 40, 255))
    x = 8
    for w, _ in sizes:
        prev.alpha_composite(img.resize((w, w), Image.LANCZOS), (x, 256 - w))
        x += w + 8
    prev.save(os.path.join(root, "build", "icono_tamanos.png"))
    print("assets/icono.ico, assets/icono.png")


if __name__ == "__main__":
    main()
