"""Hace una copia "rusa" de un plugin en inglés para probar los textos en Windows-1251 sin tener la edición rusa.

  python tools/ruso_de_mentira.py <Fallout3.esm> <salida.esm>

Cambia cada letra latina de los textos que se leen por una cirílica, byte a byte: los tamaños no cambian. Respeta las variables
(%s, &-sNombre;, <...>). No es una traducción. El resultado es un dato del juego: no se sube ni se reparte.
"""
import re
import struct
import sys
import zlib

LATIN = "abcdefghijklmnopqrstuvwxyz"
RUSSIAN = "абцдефгхийклмнопярстувшыжз"
TABLE = bytes.maketrans((LATIN + LATIN.upper()).encode(), (RUSSIAN + RUSSIAN.upper()).encode("cp1251"))
# Registro -> subregistros con texto
SHOWN = {b"FULL", b"DESC", b"NAM1", b"ITXT", b"CNAM", b"NNAM", b"RNAM", b"TNAM", b"EPF2"}
ONLY = {b"NAM1": {b"INFO"}, b"CNAM": {b"QUST"}, b"NNAM": {b"QUST"}, b"RNAM": {b"TERM", b"INFO"}, b"TNAM": {b"NOTE"}, b"DESC": None, b"EPF2": {b"PERK"}}
KEEP = re.compile(rb"%[0-9.]*[a-z]|&[^;\s]*;?|<[^>]*>")


def translate(b):
    out, at = b"", 0
    for m in KEEP.finditer(b):
        out += b[at:m.start()].translate(TABLE) + m.group()
        at = m.end()
    return out + b[at:].translate(TABLE)


def body(kind, data):
    out, p, big = bytearray(data), 0, None
    while p + 6 <= len(data):
        t, n = data[p:p + 4], struct.unpack_from("<H", data, p + 4)[0]
        p += 6
        if t == b"XXXX":
            big = struct.unpack_from("<I", data, p)[0]
            p += n
            continue
        if big is not None:
            n, big = big, None
        s = data[p:p + n]
        # Un texto acaba en cero y no trae otros: así no se toca un formID que se llame igual
        if t in SHOWN and (ONLY.get(t) is None or kind in ONLY[t]) and n > 1 and s[-1] == 0 and all(c >= 32 or c in (9, 10, 13) for c in s[:-1]):
            out[p:p + n] = translate(s)
        p += n
    return bytes(out)


def walk(d, a, b, out):
    while a < b:
        kind, size = d[a:a + 4], struct.unpack_from("<I", d, a + 4)[0]
        if kind == b"GRUP":
            at = len(out)
            out += d[a:a + 24]
            walk(d, a + 24, a + size, out)
            struct.pack_into("<I", out, at + 4, len(out) - at)
            a += size
            continue
        flags = struct.unpack_from("<I", d, a + 8)[0]
        data = d[a + 24:a + 24 + size]
        if kind != b"TES4":
            if flags & 0x40000:
                new = body(kind, zlib.decompress(data[4:]))
                data = struct.pack("<I", len(new)) + zlib.compress(new, 1)
            else:
                data = body(kind, data)
        out += kind + struct.pack("<I", len(data)) + d[a + 8:a + 24] + data
        a += 24 + size


def main():
    d = open(sys.argv[1], "rb").read()
    out = bytearray()
    walk(d, 0, len(d), out)
    open(sys.argv[2], "wb").write(out)


main()
