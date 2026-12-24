#!/usr/bin/env python3
"""El G.O.A.T. (CG03) de principio a fin con el jugador de prueba de las gafas (tools/f3jugador.h).

    python tools/prueba_goat.py <Fallout3.esm> [carpeta] [caso...]

La primera vez juega desde el nacimiento hasta el pasillo del examen y guarda ahí la partida (unos minutos). Falla (sale
con 1) si algún caso no llega a CG04.
"""
import concurrent.futures
import pathlib
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
F3INFO = ROOT / "build-pc" / "f3info.exe"
HABLA = "elige ready; usar CG03MrBrotchREF; etapa CG03 40 60; "
EXAMEN = "usar 2B793; etapa CG03 60 90; etapa CG03 70 400; levantar; "
SALE = "usar CG03MrBrotchREF; etapa CG03 80 200; andar 2B797 5; etapa CG03 100 60"
FIN = HABLA + EXAMEN + SALE
PASILLO = "andar 57AEB 20; esperar 8; "
CASOS = {
    "normal": FIN,
    "tarde": HABLA + "esperar 40; " + EXAMEN + SALE,
    "se_levanta": HABLA + "usar 2B793; esperar 3; levantar; esperar 25; " + EXAMEN + SALE,
    "sentado_antes": "usar 2B793; esperar 5; levantar; " + FIN,
    # Una pelea a medias: StopCombatAlarmOnActor sobre el jugador para a los que le atacan, y se sientan
    "pelea_butch": PASILLO + "pelear CG03ButchREF 10; " + FIN,
    "pelea_paul": PASILLO + "pelear CG03PaulHannonREF 10; " + FIN,
    "pelea_wally": PASILLO + "pelear CG03WallyMackREF 10; " + FIN,
    "pelea_susie": PASILLO + "pelear CG03SusieMackREF 10; " + FIN,
    # Y con alguien sin sentido
    "tumba_paul": PASILLO + "noquear CG03PaulHannonREF; " + FIN,
    "tumba_brotch": PASILLO + "noquear CG03MrBrotchREF; " + FIN,
}


def main():
    esm = sys.argv[1]
    out = pathlib.Path(sys.argv[2] if len(sys.argv) > 2 else ROOT / "build-pc" / "goat")
    out.mkdir(parents=True, exist_ok=True)
    save = out / "pasillo.sav"
    if not save.exists():
        subprocess.run([F3INFO, "partida", esm, "880", "--escena", "--guardar", "875", save], stdout=subprocess.DEVNULL, check=True)

    def run(name):
        log = out / (name + ".txt")
        with open(log, "wb") as f:
            subprocess.run([F3INFO, "partida", esm, "2400", "--cargar", save, "--hasta", "CG04", "--jugador", CASOS[name]], stdout=f, stderr=f)
        text = log.read_text(encoding="utf-8", errors="replace").splitlines()
        end = next((l for l in text if l.startswith("al cabo de")), "")
        why = next((l for l in text if "FALLO" in l), "")
        return "CG03 etapa 100" in end and not why, why or end

    bad = 0
    names = sys.argv[3:] or list(CASOS)
    with concurrent.futures.ThreadPoolExecutor(4) as pool:
        for name, (ok, why) in zip(names, pool.map(run, names)):
            print(("bien  " if ok else "FALLA ") + name + ("" if ok else ": " + why), flush=True)
            bad += not ok
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
