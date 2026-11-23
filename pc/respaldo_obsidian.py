#!/usr/bin/env python3
"""
respaldo_obsidian.py — respaldo CON HISTORIA de las bóvedas de Obsidian del PC.

POR QUÉ HACE FALTA
  LiveSync sincroniza, no respalda: si una nota se borra o se corrompe en un
  dispositivo, el cambio llega a todos en segundos, y la réplica de CouchDB
  también lo recibe. Mientras las bóvedas vivían en Google Drive, su historial
  hacía de respaldo; eso se perdió con la mudanza del 02-10-2026.

  Este script deja, una vez al día, una foto de %USERPROFILE%\\Documents\\Obsidian
  en un repositorio de restic en el servidor. Las fotos comparten los bloques
  que no cambiaron (deduplicación), así que guardar muchas cuesta casi lo mismo
  que guardar una.

  Respalda TODO, incluidas las carpetas con punto (.generador, .claude, .obsidian),
  que LiveSync no hace viajar y solo existen en este PC.

CÓMO LLEGA
  restic por SFTP al Mac mini, con una clave SSH propia del usuario "respaldo",
  que no tiene consola y está encerrado en /srv/respaldo. El repositorio
  va cifrado con una clave que vive en este PC y en el gestor de contraseñas: el
  servidor guarda bloques que no puede leer, igual que con CouchDB.

CÓMO AVISA (igual que backup-servidor.sh)
  Publica por MQTT, retenido:
    labo/respaldo/obsidian/resultado   "ok", o el motivo si falló
    labo/respaldo/obsidian/ultimo_ok   fecha ISO del último respaldo BUENO
  y, si falla, una alerta a labo/alerta/respaldo (celular y HomeDeck). Se anuncia
  a HA como dos sensores del dispositivo "PC escritorio". Si el script ni siquiera
  corre, no puede avisar: eso lo cubre la automatización respaldo_obsidian_viejo.

  Lo corre la tarea "HomeLab - respaldo de Obsidian" (la crea
  instalar-respaldo.ps1), con pythonw: sin ventana. El log queda en
  %LOCALAPPDATA%\\homelab\\respaldo-obsidian.log.

Uso a mano, con consola, para ver qué pasa:
    py respaldo_obsidian.py
    py respaldo_obsidian.py --init        (crea el repositorio, una sola vez)
    py respaldo_obsidian.py --snapshots   (lista las fotos que hay)
"""

import argparse
import datetime
import json
import os
import shutil
import socket
import subprocess
import sys

try:
    import paho.mqtt.client as mqtt
except ImportError:          # sin paho se respalda igual; solo no avisa
    mqtt = None

# --- Dónde está cada cosa ---------------------------------------------------
LOCAL = os.environ.get("LOCALAPPDATA") or os.path.expanduser("~")
DIR = os.path.join(LOCAL, "homelab")
LOG = os.path.join(DIR, "respaldo-obsidian.log")
CLAVE_REPO = os.path.join(DIR, "respaldo-obsidian.pass")   # la del cifrado de restic
CLAVE_SSH = os.path.join(DIR, "respaldo-obsidian_ed25519")   # la de entrar por SFTP
ULTIMO_OK = os.path.join(DIR, "respaldo-obsidian.ultimo-ok")

# "respaldo" y no macmini: un usuario que solo puede SFTP, encerrado en
# /srv/respaldo (ver servidor/ssh/20-respaldo.conf). Por eso la ruta es /obsidian.
SERVIDOR = "respaldo@192.168.1.104"
REPO = "sftp:%s:/obsidian" % SERVIDOR
CARPETA = os.path.join(os.path.expanduser("~"), "Documents", "Obsidian")

BROKER = "192.168.1.104"
UID = "pc_escritorio"                        # el dispositivo del agente (pc_agente.py)
DEVICE = {"identifiers": [UID], "name": "PC escritorio"}
T_RESULTADO = "labo/respaldo/obsidian/resultado"
T_ULTIMO_OK = "labo/respaldo/obsidian/ultimo_ok"
T_ALERTA = "labo/alerta/respaldo"

# Una hora alcanza de sobra (la primera foto, ~200 MB por la LAN, tarda un par
# de minutos). Es un tope para que un SSH colgado no deje la tarea viva días.
TIMEOUT_S = 3600

# Ruido que cambia a cada rato y no vale la pena guardar con historia. El resto
# de .obsidian (plugins, temas, atajos) sí entra: no viaja con LiveSync.
# Sin "/" a propósito: un patrón sin separador calza con el nombre en cualquier
# nivel, y así no depende de que restic en Windows lea "/" o "\".
EXCLUIR = [
    "workspace*.json",       # .obsidian/workspace.json: qué pestañas estaban abiertas
    ".trash",                # la papelera de Obsidian: ya se borró a propósito
]


def politica_retencion():
    """Los argumentos de `restic forget`: qué fotos se quedan y cuáles se van.

    La foto se saca una vez al día (cuando el PC está prendido). Cada --keep-*
    guarda la última foto de cada período, y las reglas se suman: una foto que
    cumple cualquiera de ellas se queda.

      --keep-daily N     la última de cada uno de los últimos N días con foto
      --keep-weekly N    la última de cada una de las últimas N semanas
      --keep-monthly N   la última de cada uno de los últimos N meses
      --keep-yearly N    la última de cada uno de los últimos N años
      --keep-within 30d  todas las de los últimos 30 días

    Lo que se decide acá es hasta dónde se puede volver atrás, y con qué
    detalle. El espacio casi no pesa: con la deduplicación, una foto de un día
    en que se editaron dos notas ocupa lo que esas dos notas.
    """
    # Por defecto, prudente: una semana día a día, un mes semana a semana y
    # medio año mes a mes (lo mismo que el respaldo del servidor: ~6 meses).
    return ["--keep-daily", "7", "--keep-weekly", "4", "--keep-monthly", "6"]


# --- Log ----------------------------------------------------------------------
def log(msg):
    linea = "%s  %s" % (datetime.datetime.now().strftime("%Y-%m-%d %H:%M:%S"), msg)
    print(linea)
    try:
        os.makedirs(DIR, exist_ok=True)
        with open(LOG, "a", encoding="utf-8") as f:
            f.write(linea + "\n")
    except OSError:
        pass


# --- restic -------------------------------------------------------------------
def buscar_restic():
    """restic.exe: en el PATH, o donde lo deja winget (que a veces no entra al
    PATH de una tarea programada hasta reiniciar la sesión)."""
    exe = shutil.which("restic")
    if exe:
        return exe
    links = os.path.join(LOCAL, "Microsoft", "WinGet", "Links", "restic.exe")
    return links if os.path.exists(links) else None


def base(exe):
    """restic apuntando al repositorio, con su clave y su SSH."""
    # El ssh de Windows (C:\\Windows\\System32\\OpenSSH). BatchMode: si algo le
    # pide contraseña o confirmar la huella, falla en vez de quedarse esperando
    # a nadie. La huella del servidor la acepta instalar-respaldo.ps1 una vez.
    ssh = ('ssh -i "%s" -o IdentitiesOnly=yes -o BatchMode=yes '
           '-o ServerAliveInterval=30 %s -s sftp' % (CLAVE_SSH, SERVIDOR))
    return [exe, "-r", REPO, "--password-file", CLAVE_REPO, "-o", "sftp.command=" + ssh]


def restic(exe, *args, timeout=TIMEOUT_S):
    """Corre restic contra el repositorio. Devuelve (código, última línea)."""
    cmd = base(exe) + list(args)
    try:
        p = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout,
                           encoding="utf-8", errors="replace",
                           creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    except subprocess.TimeoutExpired:
        return 1, "restic %s no terminó en %d s" % (args[0], timeout)
    salida = (p.stdout + p.stderr).strip()
    for linea in salida.splitlines()[-15:]:
        log("  | " + linea)
    return p.returncode, salida.splitlines()[-1] if salida else ""


# --- MQTT ---------------------------------------------------------------------
def credenciales():
    """Usuario y clave del broker: el mismo mqtt.env del agente (instalar.ps1)."""
    if os.environ.get("HOMELAB_MQTT_USER"):
        return os.environ["HOMELAB_MQTT_USER"], os.environ.get("HOMELAB_MQTT_PASS")
    try:
        with open(os.path.join(DIR, "mqtt.env"), encoding="utf-8-sig") as f:
            datos = dict(l.strip().split("=", 1) for l in f if "=" in l)
        return datos.get("usuario"), datos.get("clave")
    except OSError:
        return None, None


def publicar(mensajes):
    """mensajes: lista de (topic, payload, retenido). Si el broker no está, el
    respaldo ya se hizo igual: avisar es lo secundario."""
    if mqtt is None:
        log("(sin paho-mqtt: no aviso nada)")
        return
    cid = "respaldo-obsidian-%s" % socket.gethostname()
    try:
        cli = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=cid)
    except (AttributeError, TypeError):
        cli = mqtt.Client(client_id=cid)
    usuario, clave = credenciales()
    if usuario:
        cli.username_pw_set(usuario, clave)
    try:
        cli.connect(BROKER, 1883, 30)
        cli.loop_start()
        for topic, payload, ret in mensajes:
            cli.publish(topic, payload, qos=1, retain=ret).wait_for_publish(10)
        cli.loop_stop()
        cli.disconnect()
    except (OSError, RuntimeError, ValueError) as e:
        log("(no pude avisar por MQTT: %s)" % e)


def anuncios():
    """Discovery de HA, retenido: idempotente, va en cada corrida."""
    def sensor(sufijo, nombre, topic, extra):
        cfg = {"name": nombre, "unique_id": "%s_%s" % (UID, sufijo),
               "default_entity_id": "sensor.%s_%s" % (UID, sufijo),
               "state_topic": topic, "device": DEVICE, **extra}
        return ("homeassistant/sensor/%s_%s/config" % (UID, sufijo), json.dumps(cfg), True)
    msgs = [
        sensor("respaldo_obsidian_ultimo", "Último respaldo Obsidian", T_ULTIMO_OK,
               {"device_class": "timestamp", "icon": "mdi:notebook-heart"}),
        sensor("respaldo_obsidian", "Respaldo Obsidian", T_RESULTADO,
               {"icon": "mdi:backup-restore"}),
    ]
    try:
        with open(ULTIMO_OK, encoding="utf-8") as f:
            msgs.append((T_ULTIMO_OK, f.read().strip(), True))
    except OSError:
        pass
    return msgs


def fallo(motivo):
    log("ERROR: " + motivo)
    publicar(anuncios() + [
        (T_RESULTADO, motivo, True),
        (T_ALERTA, json.dumps({"origen": "Obsidian", "nivel": "aviso", "msg": motivo}), False),
    ])
    sys.exit(1)


# --- Lo que hace ----------------------------------------------------------------
def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[1])
    ap.add_argument("--init", action="store_true", help="crear el repositorio (una vez)")
    ap.add_argument("--snapshots", action="store_true", help="listar las fotos")
    ap.add_argument("--carpeta", default=CARPETA, help="qué respaldar (%(default)s)")
    args = ap.parse_args()

    exe = buscar_restic()
    if not exe:
        fallo("No se respaldó Obsidian: falta restic en el PC")
    for f, que in ((CLAVE_REPO, "la clave del repositorio"), (CLAVE_SSH, "la clave SSH")):
        if not os.path.exists(f):
            fallo("No se respaldó Obsidian: falta %s (%s)" % (que, f))

    if args.init:
        codigo, ultima = restic(exe, "init")
        sys.exit(codigo)
    if args.snapshots:
        sys.exit(subprocess.call(base(exe) + ["snapshots"]))

    # Una carpeta vacía o que no está también "se respalda bien", y esa foto
    # vacía empuja a las buenas fuera de la retención. Mejor no hacerla.
    if not os.path.isdir(args.carpeta) or not os.listdir(args.carpeta):
        fallo("No se respaldó Obsidian: %s no existe o está vacía" % args.carpeta)

    log("=== inicio: %s ===" % args.carpeta)

    # Un respaldo cortado (PC apagado a la mitad) deja un candado viejo, y
    # entonces todos los siguientes fallan con "repository is already locked".
    # unlock solo quita los candados de procesos que ya no existen.
    restic(exe, "unlock", timeout=120)

    excl = [a for patron in EXCLUIR for a in ("--exclude", patron)]
    codigo, ultima = restic(exe, "backup", args.carpeta, "--tag", "obsidian",
                            "--host", socket.gethostname(), *excl)
    # 3 = "se respaldó, pero hubo archivos que no se pudieron leer" (uno abierto
    # y bloqueado por otro programa). La foto sirve; se avisa en el resultado.
    if codigo not in (0, 3):
        fallo("Falló el respaldo de Obsidian: %s" % (ultima or "restic salió con %d" % codigo))

    retencion = politica_retencion()
    c2, u2 = restic(exe, "forget", "--tag", "obsidian", "--prune", *retencion)
    if c2 != 0:
        log("forget/prune falló (la foto de hoy quedó igual): " + u2)

    # Una vez por semana, que el repositorio esté sano. Sin --read-data es rápido:
    # revisa la estructura, no relee cada bloque.
    if datetime.date.today().weekday() == 6:
        c3, u3 = restic(exe, "check")
        if c3 != 0:
            fallo("El repositorio del respaldo de Obsidian tiene errores: " + u3)

    ahora = datetime.datetime.now().astimezone().isoformat(timespec="seconds")
    with open(ULTIMO_OK, "w", encoding="utf-8") as f:
        f.write(ahora)
    resultado = "ok" if codigo == 0 else "ok, con archivos que no se pudieron leer"
    log("=== fin: %s ===" % resultado)
    publicar(anuncios() + [(T_RESULTADO, resultado, True)])


if __name__ == "__main__":
    main()
