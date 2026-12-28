"""Hace la clave de Port Dev: la que abre la página PORT DEV de la pausa en unas gafas (src/world/bug_marks.h).

    python tools/clave_port_dev.py <carpeta fuera del repositorio>

Después, con las gafas conectadas:

    adb push <carpeta>/port_dev.txt /sdcard/Android/data/io.f3quest/files/port_dev.txt

Es un secreto: no se sube al repositorio, no va en el APK y no se le da a nadie.
"""
import secrets
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    folder = Path(sys.argv[1]).resolve()
    if folder == ROOT or ROOT in folder.parents:
        sys.exit("Dentro del repositorio no: se podría subir sin querer.")
    folder.mkdir(parents=True, exist_ok=True)
    path = folder / "port_dev.txt"
    if path.exists():
        sys.exit(f"Ya hay una en {path}: se queda como está.")
    path.write_text(secrets.token_hex(32), encoding="ascii")
    print(f"Clave guardada en {path}")


if __name__ == "__main__":
    main()
