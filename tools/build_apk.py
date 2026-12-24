"""Construye el APK de F3Quest sin Gradle: NDK + CMake para la parte nativa, javac + d8 para la pequeña parte
Java, aapt2 para el manifiesto, zipalign y apksigner con la clave de depuración.

    python tools/build_apk.py [--install]
"""
import os
import re
import shutil
import subprocess
import sys
import zipfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SDK = Path(os.environ.get("ANDROID_SDK_ROOT", Path(os.environ["LOCALAPPDATA"]) / "Android" / "Sdk"))
NDK = SDK / "ndk" / "29.0.14206865"
BT = SDK / "build-tools" / "36.0.0"
PLATFORM = SDK / "platforms" / "android-35" / "android.jar"
CMAKE = SDK / "cmake" / "3.31.6" / "bin"
OUT = ROOT / "build-android"
APK = ROOT / "dist" / "F3quest.apk"
OPENXR_SO = ROOT / "third_party" / "openxr_loader_1.1.63" / "jni" / "arm64-v8a" / "libopenxr_loader.so"
FFMPEG_SO = [ROOT / "third_party" / "ffmpeg_7.1.1_bink" / "lib" / "arm64-v8a" / f"lib{n}.so" for n in ("avutil", "avcodec", "avformat")]
EXE = ".exe" if os.name == "nt" else ""
BAT = ".bat" if os.name == "nt" else ""


def run(*args, **kw):
    print(">", " ".join(str(a) for a in args[:4]), "..." if len(args) > 4 else "")
    subprocess.run([str(a) for a in args], check=True, **kw)


def stamp():
    """Versión del manifiesto y commit, con + si hay cambios sin guardar en git."""
    version = re.search(r'versionName="([^"]+)"', (ROOT / "android" / "AndroidManifest.xml").read_text(encoding="utf-8")).group(1)
    try:
        git = lambda *a: subprocess.run(["git", "-C", str(ROOT), *a], check=True, capture_output=True, text=True).stdout.strip()
        commit = git("rev-parse", "--short=7", "HEAD") + ("+" if git("status", "--porcelain", "--untracked-files=no") else "")
    except (OSError, subprocess.CalledProcessError):
        commit = "desconocido"
    return version, commit


def relay():
    """Servidor de salas del cooperativo por internet: --salas ws://..., o servidor/direccion.txt. Vacío: no hay."""
    at = sys.argv[sys.argv.index("--salas") + 1] if "--salas" in sys.argv else (ROOT / "servidor" / "direccion.txt").read_text(encoding="utf-8")
    at = at.strip().rstrip("/")
    if at and not re.fullmatch(r"wss?://[A-Za-z0-9.-]+(:\d+)?", at):
        sys.exit(f"dirección del servidor mal escrita: {at}")
    return at


def main():
    OUT.mkdir(exist_ok=True)
    APK.parent.mkdir(exist_ok=True)

    # 1. Parte nativa
    native = OUT / "native"
    version, commit = stamp()
    run(CMAKE / f"cmake{EXE}", "-S", ROOT, "-B", native, "-G", "Ninja", f"-DF3_VERSION={version}", f"-DF3_COMMIT={commit}", f"-DF3_RELAY={relay()}",
        f"-DCMAKE_MAKE_PROGRAM={CMAKE / ('ninja' + EXE)}",
        f"-DCMAKE_TOOLCHAIN_FILE={NDK / 'build' / 'cmake' / 'android.toolchain.cmake'}",
        "-DANDROID_ABI=arm64-v8a", "-DANDROID_PLATFORM=android-29", "-DCMAKE_BUILD_TYPE=Release")
    run(CMAKE / f"cmake{EXE}", "--build", native)
    # Sin símbolos de depuración: ocupan mucho y llevan las rutas del PC que compila. La de build-android los conserva
    host = "windows-x86_64" if os.name == "nt" else "darwin-x86_64" if sys.platform == "darwin" else "linux-x86_64"
    so = OUT / "libf3quest.so"
    run(NDK / "toolchains" / "llvm" / "prebuilt" / host / "bin" / f"llvm-strip{EXE}", "--strip-unneeded",
        "-o", so, native / "android" / "libf3quest.so")

    # 2. Java -> DEX
    classes = OUT / "classes"
    shutil.rmtree(classes, ignore_errors=True)
    classes.mkdir()
    sources = sorted(str(p) for p in (ROOT / "android" / "java").rglob("*.java"))
    run("javac", "-source", "11", "-target", "11", "-Xlint:-options", "-encoding", "UTF-8",
        "-classpath", PLATFORM, "-d", classes, *sources)
    dex = OUT / "dex"
    shutil.rmtree(dex, ignore_errors=True)
    dex.mkdir()
    class_files = sorted(str(p) for p in classes.rglob("*.class"))
    run(BT / f"d8{BAT}", "--release", "--min-api", "29", "--lib", PLATFORM, "--output", dex, *class_files,
        shell=False)

    # 3. Manifiesto, icono y portada -> APK base
    base = OUT / "base.apk"
    res = OUT / "res.zip"
    run(BT / f"aapt2{EXE}", "compile", "--dir", ROOT / "android" / "res", "-o", res)
    run(BT / f"aapt2{EXE}", "link", "-o", base, "--manifest", ROOT / "android" / "AndroidManifest.xml",
        "-I", PLATFORM, "-A", ROOT / "android" / "assets", res)

    # 4. Añadir DEX y librerías (sin comprimir y alineadas, como espera Android)
    unaligned = OUT / "unaligned.apk"
    with zipfile.ZipFile(base) as zin, zipfile.ZipFile(unaligned, "w") as zout:
        for item in zin.infolist():
            zout.writestr(item, zin.read(item.filename))
        zout.write(dex / "classes.dex", "classes.dex", compress_type=zipfile.ZIP_DEFLATED)
        for lib in (so, OPENXR_SO, *FFMPEG_SO):
            zout.write(lib, f"lib/arm64-v8a/{lib.name}", compress_type=zipfile.ZIP_DEFLATED)
    aligned = OUT / "aligned.apk"
    run(BT / f"zipalign{EXE}", "-f", "-p", "4", unaligned, aligned)

    # 5. Firma de depuración
    keystore = Path.home() / ".android" / "debug.keystore"
    run(BT / f"apksigner{BAT}", "sign", "--ks", keystore, "--ks-pass", "pass:android", "--key-pass", "pass:android",
        "--ks-key-alias", "androiddebugkey", "--out", APK, aligned)
    print(f"APK: {APK} ({APK.stat().st_size / 1e6:.1f} MB)")

    if "--install" in sys.argv:
        adb = SDK / "platform-tools" / f"adb{EXE}"
        run(adb, "install", "-r", APK)


if __name__ == "__main__":
    main()
