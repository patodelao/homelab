#!/usr/bin/env python3
"""refrescar_clave.py - actualiza la clave local (y la IP) de un puente Tuya.

La clave local de un dispositivo Tuya CAMBIA cada vez que se re-empareja en la
app o se vuelve a vincular la cuenta; cuando pasa, el puente dice
'Check device key or version' (Err 914) y la luz queda 'unavailable' en HA.
Este script la vuelve a sacar de ~/devices.json (que se refresca con el
wizard de tinytuya) y la escribe en el .env del servicio.

Uso:  python3 refrescar_clave.py <archivo.env> [IP]

NUNCA imprime la clave: solo dice si cambio (compara huellas SHA-256).
"""
import hashlib
import json
import os
import re
import shutil
import sys
import time

ENV = sys.argv[1]
IP_NUEVA = sys.argv[2] if len(sys.argv) > 2 else None
DEVICES = "/home/macmini/devices.json"


def huella(s):
    return hashlib.sha256(s.encode()).hexdigest()[:10]


def leer_env(ruta):
    datos = {}
    for linea in open(ruta):
        m = re.match(r"^([A-Z_]+)=(.*)$", linea.strip())
        if m:
            datos[m.group(1)] = m.group(2).strip().strip("'\"")
    return datos


env = leer_env(ENV)
dev_id = env.get("TUYA_DEV_ID")
print("dispositivo: %s" % dev_id)

devices = json.load(open(DEVICES))
info = next((d for d in devices if d.get("id") == dev_id), None)
if not info:
    sys.exit("ERROR: ese id no esta en devices.json (corre el wizard de tinytuya)")

clave_vieja = env.get("TUYA_LOCAL_KEY", "")
clave_nueva = info.get("key", "")
print("  nombre en la nube: %s" % info.get("name"))
print("  clave en el .env:  %s" % huella(clave_vieja))
print("  clave en la nube:  %s" % huella(clave_nueva))

cambios = []
if clave_nueva and clave_nueva != clave_vieja:
    cambios.append(("TUYA_LOCAL_KEY", clave_nueva))
if IP_NUEVA and IP_NUEVA != env.get("TUYA_IP"):
    cambios.append(("TUYA_IP", IP_NUEVA))

if not cambios:
    print("  sin cambios: el .env ya estaba al dia")
    sys.exit(0)

shutil.copyfile(ENV, ENV + ".bak-" + time.strftime("%Y%m%d-%H%M"))
texto = open(ENV).read()
for var, valor in cambios:
    nuevo = "%s='%s'" % (var, valor)
    texto, n = re.subn(r"(?m)^%s=.*$" % var, nuevo.replace("\\", "\\\\"), texto)
    if not n:
        texto = texto.rstrip("\n") + "\n" + nuevo + "\n"
    print("  actualizo %s%s" % (var, "" if var != "TUYA_IP" else " -> " + valor))
tmp = ENV + ".nuevo"
open(tmp, "w").write(texto)
os.chmod(tmp, 0o600)
os.replace(tmp, ENV)
print("  %s reescrito (chmod 600)" % os.path.basename(ENV))
