#!/usr/bin/env python3
"""
tuya_switch.py — puente Tuya local <-> MQTT para un interruptor Smart Life.

Hermano de tuya_bulb.py: expone un modulo interruptor Tuya (el que va detras
del interruptor de pared) como una LUZ on/off en Home Assistant, via MQTT
Discovery. Se le habla DIRECTO por la LAN (puerto 6668), sin nube ni app.

Como el interruptor de pared sigue funcionando (switch_type = flip), el puente
consulta el estado real cada POLL_S segundos: si alguien lo usa a mano, HA se
entera enseguida.

Config por entorno (systemd EnvironmentFile=~/homelab/tuya-<slug>.env), porque
la local_key es un SECRETO y no va al repo:
  TUYA_DEV_ID, TUYA_LOCAL_KEY, TUYA_IP, [TUYA_VERSION=3.3], [BROKER=127.0.0.1]
  [TUYA_SLUG=interruptor], [TUYA_NAME=Interruptor], [TUYA_DP=1]

El DP del rele se ve en el mapping de devices.json (codigo "switch_1").
"""
import json
import logging
import os
import queue
import time

import paho.mqtt.client as mqtt
import tinytuya

logging.basicConfig(level=logging.INFO, format="%(asctime)s %(message)s")
log = logging.getLogger("tuya-switch")

DEV_ID    = os.environ.get("TUYA_DEV_ID", "")
LOCAL_KEY = os.environ.get("TUYA_LOCAL_KEY", "")
DEV_IP    = os.environ.get("TUYA_IP", "")
VERSION   = float(os.environ.get("TUYA_VERSION", "3.3"))
BROKER    = os.environ.get("BROKER", "127.0.0.1")
SLUG      = os.environ.get("TUYA_SLUG", "interruptor")
NAME      = os.environ.get("TUYA_NAME", "Interruptor")
DP        = os.environ.get("TUYA_DP", "1")

T_SET   = "labo/actuador/%s/set"   % SLUG
T_STATE = "labo/actuador/%s/state" % SLUG
T_AVAIL = "labo/actuador/%s/avail" % SLUG
T_DISC  = "homeassistant/light/labo_%s/config" % SLUG

POLL_S      = 3     # rapido: el interruptor de pared se usa a mano
REBUSCAR_CADA = 10  # vueltas sin respuesta antes de rebuscar la IP en la LAN
HEARTBEAT_S = 60    # republica el estado aunque no cambie


def buscar_ip():
    """Busca el dispositivo por su ID en la LAN (descubrimiento UDP de Tuya).

    Los Tuya cambian de IP solos: el router les da otra, o se re-emparejan y
    vuelven con MAC nueva (ya paso dos veces). En vez de quedar muerto hasta que
    alguien edite el .env, el puente se busca solo. El descubrimiento NO precisa
    la clave local: los dispositivos se anuncian por UDP con su id.
    """
    try:
        for ip, info in tinytuya.deviceScan(False, 8).items():
            if info.get("gwId") == DEV_ID:
                return ip
    except Exception as e:
        log.info("no se pudo escanear la red: %s", e)
    return None


# Luz on/off, esquema por defecto de MQTT light: HA manda "ON"/"OFF" en texto.
DISCOVERY = {
    "name": None,                  # hereda el del device (no duplica el id)
    "unique_id": "labo_%s" % SLUG,
    "command_topic": T_SET,
    "state_topic": T_STATE,
    "availability_topic": T_AVAIL,
    "payload_on": "ON",
    "payload_off": "OFF",
    "device": {"identifiers": ["labo_%s" % SLUG], "name": NAME,
               "manufacturer": "Tuya", "model": "WiFi Single-Gang Switch"},
}


class Switch:
    """Envuelve tinytuya: reconecta solo y nunca lanza hacia afuera."""

    def __init__(self):
        self.dev = None
        self.ip = DEV_IP
        self.fallos = 0

    def fallo(self, que):
        """Una vuelta sin respuesta: busca la IP de nuevo cada tantas.

        Rebusca al PRIMER fallo y despues cada REBUSCAR_CADA. Esperar a las 10
        vueltas son ~6 minutos con la luz muerta, y el caso mas comun es
        justamente el primero: el puente arranca con la IP del .env y el
        aparato ya se mudo. Como los fallos solo se reinician cuando el aparato
        contesta, una racha larga sigue escaneando espaciado y no zumba.
        """
        self.dev = None                  # fuerza reconexion la proxima
        self.fallos += 1
        if self.fallos != 1 and self.fallos % REBUSCAR_CADA:
            return
        ip = buscar_ip()
        if ip and ip != self.ip:
            log.info("%s cambio de IP: %s -> %s (conviene actualizar el .env)",
                     que, self.ip, ip)
            self.ip = ip
        elif ip:
            log.info("%s responde en %s pero rechaza la clave: "
                     "corre refrescar_clave.py", que, ip)
        else:
            log.info("%s no aparece en la red (apagado, o en otra red)", que)

    def ensure(self):
        if self.dev is None:
            try:
                d = tinytuya.OutletDevice(DEV_ID, self.ip, LOCAL_KEY)
                d.set_version(VERSION)
                # Una conexion por consulta, y no un socket persistente. Con el
                # socket abierto, el interruptor empuja su estado cada vez que
                # cambia (la pared, o despues de una orden), y tinytuya devuelve
                # el PRIMER mensaje que encuentra en el socket, no la respuesta
                # a la pregunta. Cada empujon que nadie leia dejaba las lecturas
                # una vuelta mas atrasadas: el poll informaba el estado de hace
                # varios segundos y pisaba el que acababa de pedir HA.
                d.set_socketPersistent(False)
                self.dev = d
                log.info("interruptor Tuya listo (%s, v%s, DP %s)", self.ip, VERSION, DP)
            except Exception as e:
                log.info("no se pudo conectar: %s", e)
                self.fallo("el interruptor")
                return False
        return True

    def read(self):
        """True/False segun el rele, o None si no responde."""
        if not self.ensure():
            return None
        try:
            st = self.dev.status()
            if isinstance(st, dict) and DP in st.get("dps", {}):
                self.fallos = 0
                return bool(st["dps"][DP])
            log.info("respuesta rara: %s", st)
        except Exception as e:
            log.info("status fallo: %s", e)
        self.fallo("el interruptor")
        return None

    def write(self, on):
        if not self.ensure():
            return False
        try:
            self.dev.set_value(DP, bool(on))
            return True
        except Exception as e:
            log.info("set fallo: %s", e)
            self.fallo("el interruptor")
            return False


def main():
    if not DEV_ID or not LOCAL_KEY or not DEV_IP:
        raise SystemExit("Faltan TUYA_DEV_ID / TUYA_LOCAL_KEY / TUYA_IP "
                         "(se sacan con `python3 -m tinytuya wizard`)")

    sw = Switch()
    ultimo = {"on": None, "pub": 0.0}

    def publicar(c, on):
        c.publish(T_STATE, "ON" if on else "OFF", retain=True)
        ultimo["on"], ultimo["pub"] = on, time.time()

    # Lo ultimo que se le dijo al broker. Va en un dict, y no en una variable
    # suelta, para que on_connect pueda invalidarlo desde el hilo de red.
    publicado = {"avail": None}

    def on_connect(c, userdata, flags, rc, properties=None):
        log.info("MQTT conectado (%s)", rc)
        c.publish(T_DISC, json.dumps(DISCOVERY), retain=True)
        c.subscribe(T_SET)
        # Reconectar no es volver al estado anterior. Si el broker se
        # reinicio, disparo nuestro Last Will y dejo un "offline" RETENIDO con
        # nuestro nombre; como el aparato no habia cambiado, el bucle no tenia
        # nada nuevo que decir y ese offline se quedaba pegado para siempre.
        # HA mostraba la luz muerta con el aparato sano al lado. Por eso al
        # reconectar se olvida lo ya dicho y se vuelve a decir todo.
        publicado["avail"] = None
        ultimo["pub"] = 0          # y que el heartbeat reponga el estado

    # Las ordenes de HA llegan en el hilo de red de paho, pero las ejecuta el
    # bucle principal. Antes se escribian ahi mismo, en paralelo con el poll:
    # una lectura que habia salido ANTES de la orden volvia DESPUES, con el
    # estado viejo, y apagaba en HA la luz que se acababa de encender.
    ordenes = queue.Queue()

    def on_message(c, userdata, msg):
        cmd = msg.payload.decode(errors="replace").strip().upper()
        if cmd in ("ON", "OFF"):
            ordenes.put(cmd == "ON")

    # paho 2.x pide declarar la API de callbacks; la 1.x no la conoce.
    try:
        cli = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2)
    except AttributeError:
        cli = mqtt.Client()
    cli.will_set(T_AVAIL, "offline", retain=True)
    cli.on_connect = on_connect
    cli.on_message = on_message
    cli.connect(BROKER, 1883, keepalive=30)
    cli.loop_start()

    while True:
        # Esperar la orden ES la pausa del poll: si llega una, se atiende al
        # toque, y la lectura de abajo ya sale despues de escribir.
        try:
            pedido = ordenes.get(timeout=POLL_S)
        except queue.Empty:
            pedido = None
        if pedido is not None:
            log.info("HA pide %s", "ON" if pedido else "OFF")
            if sw.write(pedido):
                publicar(cli, pedido)     # feedback inmediato; la lectura confirma

        on = sw.read()
        avail = "online" if on is not None else "offline"
        if avail != publicado["avail"]:
            cli.publish(T_AVAIL, avail, retain=True)
            log.info("interruptor %s", "alcanzable" if on is not None else "INALCANZABLE")
            publicado["avail"] = avail
        if on is not None and (on != ultimo["on"] or time.time() - ultimo["pub"] >= HEARTBEAT_S):
            if on != ultimo["on"]:
                log.info("rele -> %s", "ON" if on else "OFF")
            publicar(cli, on)


if __name__ == "__main__":
    main()
