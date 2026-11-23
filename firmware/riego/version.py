# version.py — script de PlatformIO: pasa el commit al firmware como FW_VERSION,
# para que el nodo riego lo publique en labo/nodo/riego/version y servidor/desplegar.sh
# pueda decir si esta atrasado respecto del repo. Mismo formato que el HomeDeck
# (ESP-IDF lo saca solo): el hash corto, con -dirty si habia cambios sin commit.
import subprocess
Import("env")

def git(*args):
    try:
        return subprocess.check_output(["git", *args], cwd=env["PROJECT_DIR"],
                                       stderr=subprocess.DEVNULL, text=True).strip()
    except Exception:
        return ""

v = git("rev-parse", "--short=7", "HEAD") or "sin-git"
if git("status", "--porcelain", "--untracked-files=no", "--", "."):
    v += "-dirty"
env.Append(CPPDEFINES=[("FW_VERSION", '\\"%s\\"' % v)])
print("FW_VERSION =", v)
