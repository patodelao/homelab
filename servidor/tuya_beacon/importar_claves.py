#!/usr/bin/env python3
"""
importar_claves.py — arma el .env del puente con las claves de tuya-beacon-linux.

Las claves de una ampolleta Beacon Mesh salen en dos pasos, con la herramienta
tuya-beacon-linux clonada en el servidor (ver README):

    sudo ~/tuya-beacon-linux/bin/tuya-beacon capture   # apagar y prender desde la app
    ~/tuya-beacon-linux/bin/tuya-beacon login          # QR en Smart Life -> localKey

Eso deja keys.json y seq.json en ~/.config/tuya-beacon-linux/. Este script los
lee y escribe ~/homelab/tuya-beacon-<slug>.env (chmod 600) para el servicio
homelab-beacon@<slug>. Nunca imprime una clave.

La secuencia importa: la ampolleta ignora toda orden con un numero que no sea
mayor al ultimo que vio de este origen, y la herramienta ya gasto algunos en
las pruebas. Por eso el .env lleva TB_SEQ_INICIAL con la siguiente libre.

    python3 importar_claves.py <slug> "<Nombre en HA>" [lampara]
"""
import json
import os
import sys
from pathlib import Path

CONFIG = Path.home() / ".config" / "tuya-beacon-linux"


def main():
    if len(sys.argv) < 3:
        raise SystemExit(__doc__.strip().splitlines()[-1].strip())
    slug, nombre = sys.argv[1], sys.argv[2]
    lampara = sys.argv[3] if len(sys.argv) > 3 else "lamp"
    if not slug.replace("_", "").isalnum():
        raise SystemExit("el slug va en minusculas, numeros y _ (ej: luz_bt)")
    claves = json.loads((CONFIG / "lamps" / lampara / "keys.json").read_text())
    try:
        seq = json.loads((CONFIG / "seq.json").read_text()).get("seq", 1000)
    except OSError:
        seq = 1000
    destino = Path.home() / "homelab" / ("tuya-beacon-%s.env" % slug)
    lineas = [
        "# Claves de la ampolleta Beacon Mesh '%s'. SECRETO: chmod 600, nunca al repo." % nombre,
        "# Las armo importar_claves.py desde ~/.config/tuya-beacon-linux.",
        "TB_SLUG=%s" % slug,
        "TB_NOMBRE='%s'" % nombre.replace("'", ""),
        "TB_LOCAL_KEY='%s'" % claves["localkey"],
        "TB_BEACON_KEY=%s" % claves["beaconkey"],
        "TB_NODO=%s" % claves["dst"],
        "TB_SEQ_INICIAL=%d" % (seq + 10),   # margen por si quedo algo en vuelo
        "BROKER=127.0.0.1",
    ]
    fd = os.open(destino, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w") as f:
        os.fchmod(f.fileno(), 0o600)
        f.write("\n".join(lineas) + "\n")
    print("escrito %s (nodo %s, secuencia inicial %d)" % (destino, claves["dst"], seq + 10))
    print("siguiente: sudo systemctl enable --now homelab-beacon@%s" % slug)


if __name__ == "__main__":
    main()
