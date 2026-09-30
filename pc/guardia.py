#!/usr/bin/env python3
"""
guardia.py — deja pasar el inicio de sesion automatico SOLO si lo pidio el HomeDeck.

El PC entra solo a la sesion en cada arranque (autologon, ver instalar-inicio.ps1),
y este guardia corre apenas empieza la sesion, lanzado por una tarea programada
"al iniciar sesion". Busca en el broker un permiso del HomeDeck:

    labo/nodo/pc/permiso = "<epoch>:<hmac-sha256 hex>"     (retenido)

donde el hmac es de "pc:entrar:<epoch>" con la clave de permiso.key, que solo
tienen el HomeDeck (secrets.h) y este PC. Si el permiso es valido, reciente y
no se uso antes, lo consume y se va. En CUALQUIER otro caso bloquea la sesion.

FALLA CERRADO
  Sin clave, sin credenciales, sin red, sin broker, permiso viejo, firma mala,
  una excepcion: todo termina en LockWorkStation. Y un vigilante bloquea igual
  a los PLAZO_S segundos si nada de lo anterior termino. Lo unico que deja la
  sesion abierta es un permiso bueno.

POR QUE UNA FIRMA Y NO LA LLAVE DEL BROKER
  El ACL le niega el topic a los anonimos, pero cualquier cliente con las
  credenciales "fleet" (los agentes de los PC, por ejemplo) podria escribirlo.
  El broker no sabe dar "solo escritura para uno" mientras fleet tenga '#'. La
  firma si: sin la clave no hay permiso valido, venga de donde venga.

SOLO AL ARRANCAR
  Si el equipo lleva mas de MAX_UPTIME_S encendido, esta sesion no es la del
  autologon (alguien cerro sesion y entro a mano): no hay nada que vigilar.
"""
import ctypes
import hashlib
import hmac
import os
import socket
import sys
import threading
import time

# pc_agente.py vive al lado: de ahi salen el broker, las credenciales y el log.
sys.argv = sys.argv[:1]          # pc_agente parsea argumentos al importarse
import pc_agente as ag           # noqa: E402

import paho.mqtt.client as mqtt  # noqa: E402

NODO         = "pc"
T_PERMISO    = "labo/nodo/%s/permiso" % NODO
PLAZO_S      = 8       # sin veredicto en este tiempo, se bloquea
ESPERA_RET_S = 1.5     # tras suscribirse, cuanto esperar el retenido
VIGENCIA_S   = 180     # antiguedad maxima del permiso
FUTURO_S     = 60      # tolerancia a relojes desfasados
MAX_UPTIME_S = 300

CARPETA  = os.path.dirname(os.path.abspath(__file__))
F_CLAVE  = os.path.join(CARPETA, "permiso.key")
F_ULTIMO = os.path.join(CARPETA, "permiso.ultimo")

_fin = threading.Event()


def log(*p):
    ag.log("guardia:", *p)


def bloquear(motivo):
    log("BLOQUEA -", motivo)
    ctypes.windll.user32.LockWorkStation()
    _fin.set()


def uptime_s():
    return ctypes.windll.kernel32.GetTickCount64() / 1000.0


def leer(ruta):
    try:
        with open(ruta, encoding="utf-8") as f:
            return f.read().strip()
    except OSError:
        return ""


def validar(payload, clave):
    """None si el permiso sirve; si no, el motivo."""
    ts_txt, _, firma = payload.partition(":")
    try:
        ts = int(ts_txt)
    except ValueError:
        return "permiso mal formado"
    esperada = hmac.new(clave.encode(), ("%s:entrar:%d" % (NODO, ts)).encode(),
                        hashlib.sha256).hexdigest()
    if not hmac.compare_digest(esperada, firma.lower()):
        return "firma invalida"
    ahora = time.time()
    if ts < ahora - VIGENCIA_S:
        return "permiso vencido (%d s)" % (ahora - ts)
    if ts > ahora + FUTURO_S:
        return "permiso del futuro (%d s): relojes desfasados?" % (ts - ahora)
    ultimo = leer(F_ULTIMO)
    if ultimo.isdigit() and ts <= int(ultimo):
        return "permiso ya usado"
    return None


def main():
    if uptime_s() > MAX_UPTIME_S:
        log("sesion abierta a mano (uptime %d s): nada que vigilar" % uptime_s())
        return

    # El vigilante va primero: pase lo que pase despues, a los PLAZO_S hay
    # veredicto.
    vig = threading.Timer(PLAZO_S, lambda: _fin.is_set() or bloquear("sin veredicto a tiempo"))
    vig.daemon = True
    vig.start()

    clave = leer(F_CLAVE)
    if len(clave) < 32:
        return bloquear("falta permiso.key")
    usuario, pw = ag.credenciales()
    if not usuario:
        return bloquear("sin credenciales del broker (el topic no es anonimo)")

    suscrito = threading.Event()
    estado = {"veredicto": None}

    def on_connect(c, u, flags, rc=0, props=None):
        c.subscribe(T_PERMISO, qos=1)

    def on_subscribe(c, u, mid, *resto):
        suscrito.set()

    def on_message(c, u, msg):
        p = msg.payload.decode(errors="replace").strip()
        if not p:
            return                              # retenido ya borrado
        motivo = validar(p, clave)
        if motivo:
            estado["veredicto"] = motivo
            return
        # Consumirlo: anotarlo y borrarlo del broker. Si no se pudiera anotar,
        # se bloquea: un permiso que no se puede marcar como usado es
        # reutilizable.
        try:
            with open(F_ULTIMO, "w", encoding="utf-8") as f:
                f.write(p.partition(":")[0])
        except OSError as e:
            estado["veredicto"] = "no se pudo anotar el permiso: %s" % e
            return
        # _fin primero: que el vigilante no bloquee en el medio.
        _fin.set()
        estado["veredicto"] = "ok"
        log("permiso del HomeDeck valido: la sesion queda abierta")
        c.publish(T_PERMISO, b"", qos=1, retain=True)

    cid = "guardia-%s" % socket.gethostname()
    try:
        cli = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=cid)
    except (AttributeError, TypeError):
        cli = mqtt.Client(client_id=cid)
    cli.username_pw_set(usuario, pw)
    cli.on_connect, cli.on_subscribe, cli.on_message = on_connect, on_subscribe, on_message

    # Tras el arranque la red puede tardar un par de segundos: se reintenta
    # hasta que el vigilante corte.
    while not _fin.is_set():
        try:
            cli.connect(ag.BROKER, ag.PORT, keepalive=10)
            break
        except OSError:
            time.sleep(0.5)
    if _fin.is_set():
        return
    cli.loop_start()

    if suscrito.wait(timeout=PLAZO_S) and not _fin.is_set():
        limite = time.time() + ESPERA_RET_S
        while estado["veredicto"] is None and time.time() < limite:
            time.sleep(0.05)

    v = estado["veredicto"]
    if v == "ok":
        time.sleep(0.5)                       # que salga el borrado del retenido
    elif not _fin.is_set():
        bloquear(v or "no hay permiso")
    cli.loop_stop()
    cli.disconnect()


if __name__ == "__main__":
    try:
        main()
    except Exception as e:                    # falla cerrado, siempre
        bloquear("error: %r" % e)
