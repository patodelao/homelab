#!/usr/bin/env python3
"""
nuevo_tuya.py - prepara un dispositivo Tuya nuevo para el home-lab.

Lee ~/devices.json (lo genera el wizard de tinytuya), arma el .env del puente
con la clave local ENTRE COMILLAS y chmod 600, y dice que servicio activar.
La clave nunca se imprime.

Uso, en el servidor (despues de correr el wizard):
    ~/venv/bin/python ~/homelab/nuevo_tuya.py                     # lista
    ~/venv/bin/python ~/homelab/nuevo_tuya.py <id> <slug> "<Nombre en HA>"

El slug identifica al dispositivo en MQTT y en HA: minusculas, numeros y _
(ej. velador, luz_cocina). El tipo se deduce de la categoria de Tuya.
"""
import json
import os
import sys

DEVICES = os.path.expanduser("~/devices.json")
DESTINO = os.path.expanduser("~/homelab/tuya-%s.env")

# Categorias de Tuya: luces (puente tuya_bulb.py, DPS 20-24) e interruptores
# o enchufes (puente tuya_switch.py, un solo DP booleano).
LUCES = {"dj": "ampolleta", "dd": "tira", "xdd": "luz de techo",
         "fwd": "luz ambiente", "dc": "guirnalda"}
INTERRUPTORES = {"kg": "interruptor", "tdq": "modulo interruptor",
                 "cz": "enchufe", "pc": "zapatilla"}
SLUG_OK = set("abcdefghijklmnopqrstuvwxyz0123456789_")


def comillas(valor):
    """Comillas para un EnvironmentFile de systemd (las claves traen # ) } ])."""
    if chr(39) not in valor:
        return chr(39) + valor + chr(39)
    esc = valor.replace(chr(92), chr(92) * 2).replace(chr(34), chr(92) + chr(34))
    return chr(34) + esc + chr(34)


def dp_interruptor(d):
    """DP del rele, segun el mapping bajado por el wizard (suele ser el 1)."""
    for dp, m in (d.get("mapping") or {}).items():
        if isinstance(m, dict) and m.get("code") in ("switch_1", "switch"):
            return dp
    return "1"


def listar(devs):
    print("%-24s %-34s %-15s %-5s %s" % ("ID", "NOMBRE", "IP", "VER", "TIPO"))
    for d in devs:
        cat = d.get("category", "?")
        tipo = LUCES.get(cat) or INTERRUPTORES.get(cat) or ("no soportado (%s)" % cat)
        print("%-24s %-34s %-15s %-5s %s" % (d["id"], d.get("name", "")[:34],
              d.get("ip") or "?", d.get("version") or "?", tipo))


def main():
    devs = json.load(open(DEVICES))
    if len(sys.argv) != 4:
        listar(devs)
        print("\nPara preparar uno:  nuevo_tuya.py <id> <slug> \"<Nombre en HA>\"")
        return

    dev_id, slug, nombre = sys.argv[1:4]
    if not slug or not set(slug) <= SLUG_OK:
        sys.exit("slug invalido: solo minusculas, numeros y _ (ej. velador)")
    d = next((x for x in devs if x["id"] == dev_id), None)
    if d is None:
        sys.exit("No encuentro %s en %s. Corriste el wizard?" % (dev_id, DEVICES))
    if not d.get("key"):
        sys.exit("Ese dispositivo no tiene local_key en devices.json.")
    if not d.get("ip"):
        sys.exit("Sin IP en devices.json: prende el dispositivo y repeti el wizard.")

    cat = d.get("category")
    if cat in LUCES:
        servicio, extra = "homelab-tuya@" + slug, []
    elif cat in INTERRUPTORES:
        servicio, extra = "homelab-tuya-switch@" + slug, ["TUYA_DP=" + dp_interruptor(d)]
    else:
        sys.exit("Categoria '%s' no soportada todavia (ni luz ni interruptor)." % cat)

    ruta = DESTINO % slug
    if os.path.exists(ruta):
        sys.exit("Ya existe %s: no lo piso. Borralo si queres rehacerlo." % ruta)

    lineas = ["TUYA_DEV_ID=" + d["id"],
              "TUYA_LOCAL_KEY=" + comillas(d["key"]),
              "TUYA_IP=" + d["ip"],
              "TUYA_VERSION=" + str(d.get("version") or "3.3"),
              "BROKER=127.0.0.1",
              "TUYA_SLUG=" + slug,
              "TUYA_NAME=" + comillas(nombre)] + extra
    with open(ruta, "w") as f:
        f.write(chr(10).join(lineas) + chr(10))
    os.chmod(ruta, 0o600)

    tipo = LUCES.get(cat) or INTERRUPTORES.get(cat)
    print("OK: %s (%s, protocolo v%s, IP %s)" % (d.get("name"), tipo, d.get("version"), d["ip"]))
    print("    configuracion en %s (chmod 600)" % ruta)
    print("\nActivalo con:\n    sudo systemctl enable --now %s" % servicio)
    print("\nY reservale la IP %s en el router (MAC %s)." % (d["ip"], d.get("mac", "?")))


if __name__ == "__main__":
    main()
