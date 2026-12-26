"""Junta las figuras ya aligeradas (aligera.py, con Blender) en android/assets/origami.pak.
   python empaqueta.py <carpeta con low/>"""
import io, struct, sys
from pathlib import Path
import numpy as np
from PIL import Image

FIGURAS = eval((Path(__file__).parent / "figuras.txt").read_text(encoding="utf-8"))

def dds(im):
    """DXT1 con todos sus mips"""
    niveles, w = [], im.size[0]
    while w >= 1:
        b = io.BytesIO(); im.resize((w, w), Image.LANCZOS if w < im.size[0] else Image.NEAREST).resize((max(4, w),) * 2).save(b, "DDS", pixel_format="DXT1")
        niveles.append(b.getvalue()[128:]); w //= 2
    c = bytearray(io_cabecera(im)); struct.pack_into("<I", c, 8, struct.unpack_from("<I", c, 8)[0] | 0x20000)
    struct.pack_into("<I", c, 28, len(niveles)); struct.pack_into("<I", c, 108, 0x401008)
    return bytes(c) + b"".join(niveles)

def io_cabecera(im):
    b = io.BytesIO(); im.save(b, "DDS", pixel_format="DXT1"); return b.getvalue()[:128]

low = Path(sys.argv[1]) / "low"
out = [b"F3OR", struct.pack("<II", 1, len(FIGURAS))]
for nombre, (fichero, frente, tumbada) in FIGURAS.items():
    d = np.load(low / f"{fichero}.npz"); p, n, u = d["p"].copy(), d["n"].copy(), d["u"].copy()
    if tumbada:  # boca arriba: lo que era el frente mira al techo
        a = np.radians(frente); f = np.array([np.sin(a), np.cos(a), 0]); r = np.array([-np.cos(a), np.sin(a), 0]); z = np.array([0, 0, 1.])
        g = lambda v: np.stack([v @ r, v @ z, v @ f], 1)
        p, n, frente = g(p), g(n), 180  # con la cabeza lejos de quien mira
    p -= [(p[:, 0].min() + p[:, 0].max()) / 2, (p[:, 1].min() + p[:, 1].max()) / 2, p[:, 2].min()]
    p /= (p.max(0) - p.min(0)).max()
    u = np.clip(np.stack([u[:, 0], 1 - u[:, 1]], 1), 0, 1)
    v = np.zeros(len(p), np.dtype([("p", "<i2", 3), ("n", "i1", 4), ("u", "<u2", 2)]))
    v["p"] = np.round(p * 32767); v["n"][:, :3] = np.round(n * 127); v["u"] = np.round(u * 65535)
    q, idx = np.unique(v, return_inverse=True)
    # en el orden en que se usan: la GPU aprovecha más y se comprime mejor
    vistos = np.full(len(q), -1); orden = []
    for i in idx.ravel():
        if vistos[i] < 0: vistos[i] = len(orden); orden.append(i)
    q, idx = q[orden], vistos[idx.ravel()].astype("<u2"); assert len(q) < 65536
    t = dds(Image.open(low / f"{fichero}.png").convert("RGB"))
    out += [nombre.encode().ljust(32, b"\0"), struct.pack("<fIII", frente, len(q), len(idx), len(t)), q.tobytes(), idx.tobytes(), t]
    print(f"{nombre}: {len(q)} vértices, {len(idx) // 3} triángulos, {len(t) // 1024} KB de textura")
b = b"".join(out); dest = Path(__file__).parents[2] / "android" / "assets" / "origami.pak"; dest.write_bytes(b)
import zlib; print(len(b) // 1024, "KB;", len(zlib.compress(b, 9)) // 1024, "KB en el APK")
