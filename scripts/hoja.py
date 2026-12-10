"""Une capturas del modo de prueba en una sola imagen para revisarlas de un vistazo.

    python scripts/hoja.py <carpeta> [desde_s] [hasta_s] [cada_n] [columnas]

Usa las capturas del renderizador GL (frame_*_gl.ppm) y escribe <carpeta>/hoja.png,
con el segundo de cada captura en la esquina.
"""
import glob
import os
import sys

from PIL import Image, ImageDraw

folder = sys.argv[1]
start = float(sys.argv[2]) if len(sys.argv) > 2 else 0
end = float(sys.argv[3]) if len(sys.argv) > 3 else 1e9
every = int(sys.argv[4]) if len(sys.argv) > 4 else 1
cols = int(sys.argv[5]) if len(sys.argv) > 5 else 6

files = []
for f in sorted(glob.glob(os.path.join(folder, "frame_*_gl.ppm"))):
    ms = int(os.path.basename(f)[6:12])
    if start * 1000 <= ms <= end * 1000:
        files.append((ms, f))
files = files[::every][:48]
if not files:
    sys.exit("sin capturas en ese intervalo")
ims = [Image.open(f).convert("RGB") for _, f in files]
w, h = ims[0].size
rows = (len(ims) + cols - 1) // cols
sheet = Image.new("RGB", (w * cols, h * rows))
draw = ImageDraw.Draw(sheet)
for i, ((ms, _), im) in enumerate(zip(files, ims)):
    x, y = (i % cols) * w, (i // cols) * h
    sheet.paste(im, (x, y))
    draw.rectangle((x, y + h - 22, x + 52, y + h), fill=(0, 0, 0))
    draw.text((x + 4, y + h - 20), f"{ms / 1000:.0f}s", fill=(255, 255, 0))
scale = 2 / 3 if cols >= 5 else 1
sheet = sheet.resize((int(sheet.width * scale), int(sheet.height * scale)))
out = os.path.join(folder, "hoja.png")
sheet.save(out)
print(out, len(ims), "capturas")
