"""Las dos imágenes propias de Año Nuevo (el cartel y la corona del bar de Moriarty) en android/assets/new_year.pak.
   python empaqueta.py <cartel.png> <corona.png>"""
import io, struct, sys
from pathlib import Path
import numpy as np
from PIL import Image, ImageFilter

def dds(im, lado, formato):
    """Con todos sus mips"""
    def cruda(w):
        b = io.BytesIO(); im.resize((w, w), Image.LANCZOS).resize((max(4, w),) * 2).save(b, "DDS", pixel_format=formato); return b.getvalue()
    niveles, w = [], lado
    while w >= 1: niveles.append(cruda(w)[128:]); w //= 2
    c = bytearray(cruda(lado)[:128]); struct.pack_into("<I", c, 8, struct.unpack_from("<I", c, 8)[0] | 0x20000)
    struct.pack_into("<I", c, 28, len(niveles)); struct.pack_into("<I", c, 108, 0x401008)
    return bytes(c) + b"".join(niveles)

cartel = Image.open(sys.argv[1]).convert("RGB")
corona = Image.open(sys.argv[2]).convert("RGBA")
# Los restos rojos del recorte: el borde, un poco más adentro, y detrás el verde de las ramas
a = corona.getchannel("A").point(lambda v: 255 if v > 200 else 0).filter(ImageFilter.MinFilter(3)).filter(ImageFilter.GaussianBlur(1))
rgb = np.array(corona.convert("RGB")); r, g, b = (rgb[..., k].astype(int) for k in range(3))
puro = (r > 200) & (g < 40) & (b < 40) | (g > 200) & (b < 60)
m = np.array(a); m[puro] = 0; rgb[m < 128] = (38, 48, 30)
corona = Image.fromarray(np.dstack([rgb, m]).astype("u1"), "RGBA")
out = b"F3NY"
for t in (dds(cartel, 1024, "DXT1"), dds(corona, 512, "DXT5")): out += struct.pack("<I", len(t)) + t
(Path(__file__).parents[2] / "android" / "assets" / "new_year.pak").write_bytes(out)
import zlib; print(len(out) // 1024, "KB;", len(zlib.compress(out, 9)) // 1024, "KB en el APK")
