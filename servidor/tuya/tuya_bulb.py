#!/usr/bin/env python3
"""
tuya_bulb.py — puente Tuya local <-> MQTT para la ampolleta RGB (Westinghouse).

Mismo patron que led_ble.py (la tira ELK-BLEDOM): expone la ampolleta como una
LUZ en Home Assistant via MQTT Discovery. HA no necesita ninguna config: al
arrancar, el puente publica el 'config' retenido y HA la agrega sola.

  Tuya: se le habla DIRECTO por la LAN al puerto 6668 (protocolo local), sin
        pasar por la nube ni por la app Smart Life. Hace falta la local_key,
        que se saca UNA sola vez con `python3 -m tinytuya wizard` (ver README).
  MQTT: broker local 127.0.0.1 (la Mosquitto del servidor).
  Anuncios: la ampolleta se anuncia por UDP cada 5 s apenas entra al WiFi. El
        puente los escucha para saber al tiro que volvio (la apagan seguido
        en la pared) y con que IP, e insiste hasta que conteste.

Ventaja sobre el puente BLE: aca SI se puede LEER el estado real, asi que el
poll refleja en HA los cambios hechos desde la app o el interruptor de pared.

Prender sin pedir color es SIEMPRE blanco, con el brillo y la temperatura del
ultimo blanco: los colores son de las escenas o a mano, y no sobreviven a un
apagado. Ver aplicar().

Config por entorno (systemd EnvironmentFile=/home/macmini/homelab/tuya.env), porque
la local_key es un SECRETO y no va al repo:
  TUYA_DEV_ID, TUYA_LOCAL_KEY, TUYA_IP, [TUYA_VERSION=3.5], [BROKER=127.0.0.1]
  [TUYA_SLUG=ampolleta], [TUYA_NAME=Ampolleta]  <- cambialos para una 2da luz

Corre con:  python3 tuya_bulb.py   (servicio systemd homelab-tuya).
"""
import colorsys
import json
import logging
import os
import queue
import select
import socket
import threading
import time

import paho.mqtt.client as mqtt
import tinytuya

logging.basicConfig(level=logging.INFO, format="%(asctime)s %(message)s")
log = logging.getLogger("tuya")

DEV_ID    = os.environ.get("TUYA_DEV_ID", "")
LOCAL_KEY = os.environ.get("TUYA_LOCAL_KEY", "")
DEV_IP    = os.environ.get("TUYA_IP", "")
VERSION   = float(os.environ.get("TUYA_VERSION", "3.5"))
BROKER    = os.environ.get("BROKER", "127.0.0.1")

# SLUG identifica a ESTA ampolleta en los topics y en HA. Cambialo (junto con
# TUYA_NAME) para correr una segunda instancia del puente sin pisar a la primera.
SLUG  = os.environ.get("TUYA_SLUG", "ampolleta")
NAME  = os.environ.get("TUYA_NAME", "Ampolleta")
MODEL = os.environ.get("TUYA_MODEL", "RGB smart (Tuya)")

T_SET   = "labo/actuador/%s/set"   % SLUG
T_STATE = "labo/actuador/%s/state" % SLUG
T_AVAIL = "labo/actuador/%s/avail" % SLUG
T_DISC  = "homeassistant/light/labo_%s/config" % SLUG

POLL_S = 8          # cada cuanto releer el estado real de la ampolleta
REINTENTO_S = 2     # caida pero anunciandose: cada cuanto insistir hasta que conteste
CAIDA_S = 30        # caida y en silencio: cada cuanto probar igual, por si un anuncio se pierde
REBUSCAR_S = 300    # sin escucha de anuncios: cada cuanto escanear la LAN buscandola
PUERTO = 6668       # el del protocolo local de Tuya


def abrir_escucha():
    """Los sockets para escuchar los anuncios de los Tuya, o None.

    Todo Tuya conectado al WiFi se anuncia por difusion, cifrado, con su id y
    su IP: los 3.3 y 3.5 en el 6667, los viejos en el 6666. Medido el
    01-11-2026: la ampolleta, uno cada 5,0 s en el 6667. Es lo primero que hace
    al conectarse, venga con la IP que venga, asi que escucharlo es la forma
    mas rapida de saber que volvio. SO_REUSEPORT, como el escaneo de tinytuya:
    asi el puente del interruptor puede seguir escaneando en los mismos puertos.
    """
    socks = []
    try:
        for puerto in (tinytuya.UDPPORT, tinytuya.UDPPORTS):
            s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEPORT, 1)
            s.bind(("", puerto))
            socks.append(s)
        return socks
    except OSError as e:
        log.info("no se pueden escuchar los anuncios (%s): se la busca escaneando", e)
        for s in socks:
            s.close()
        return None


def escuchar_anuncios(socks, avisar):
    """Hilo: llama a avisar(ip) con cada anuncio de esta ampolleta."""
    while True:
        listos, _, _ = select.select(socks, [], [])
        for s in listos:
            try:
                d = json.loads(tinytuya.decrypt_udp(s.recvfrom(4096)[0]))
            except Exception:
                continue              # otro aparato, o algo que no es un anuncio
            if d.get("gwId") == DEV_ID and d.get("ip"):
                avisar(d["ip"])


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


DISCOVERY = {
    "schema": "json",
    "name": None,                  # hereda el del device (no duplica el id)
    "unique_id": "labo_%s" % SLUG,
    "command_topic": T_SET,
    "state_topic": T_STATE,
    "availability_topic": T_AVAIL,
    "brightness": True,
    "supported_color_modes": ["rgb", "color_temp"],
    "device": {"identifiers": ["labo_%s" % SLUG], "name": NAME,
               "manufacturer": "Tuya", "model": MODEL},
}

# Estado que publicamos a HA. color_mode dice cual de los dos manda.
state = {"state": "OFF", "brightness": 255, "color_mode": "rgb",
         "color": {"r": 255, "g": 255, "b": 255}, "color_temp": 300}

# El ultimo blanco: a lo que vuelve al prenderla sin pedir color. No hace falta
# guardarlo en disco: la ampolleta lo recuerda en los DP 22 y 23 aunque este en
# modo color, y cada lectura lo trae.
blanco = {"brightness": 255, "color_temp": 300}


def state_json():
    s = {"state": state["state"], "brightness": state["brightness"],
         "color_mode": state["color_mode"]}
    if state["color_mode"] == "rgb":
        s["color"] = state["color"]
    else:
        s["color_temp"] = state["color_temp"]
    return json.dumps(s)


class Bulb:
    """Envuelve tinytuya: reconecta sola y nunca lanza hacia afuera."""

    def __init__(self):
        self.dev = None
        self.ip = DEV_IP
        # Arranca como caida: hasta que conteste no se sabe si esta, ni si la
        # IP del .env sigue siendo la suya. Asi la primera consulta usa la
        # prueba corta y los anuncios valen desde el principio, y no se pierden
        # ~30 s con tinytuya reintentando una IP vieja.
        self.fallos = 1
        self.escucha = False    # True si el hilo de los anuncios esta escuchando
        self.anunciada = 0.0    # time.monotonic() del ultimo anuncio, estando caida
        self.anunciada_desde = 0.0
        self.rebuscar = 0.0     # time.monotonic() de la proxima busqueda de la IP

    def anuncio(self, ip):
        """Se anuncio en la LAN con esa IP: ya esta en el WiFi, aunque todavia
        no conteste. Despues de un corte, le cuesta arrancar."""
        ahora = time.monotonic()
        if ip != self.ip:
            log.info("la ampolleta se anuncia en otra IP: %s -> %s "
                     "(conviene actualizar el .env)", self.ip, ip)
            self.ip = ip
            self.dev = None
        if not self.anunciada_desde:
            log.info("la ampolleta se anuncia en %s: insistiendo hasta que conteste", ip)
            self.anunciada_desde = ahora
        self.anunciada = ahora

    def espera(self):
        """Cuanto esperar ordenes antes de la proxima consulta."""
        if not self.fallos or not self.escucha:
            return POLL_S
        if time.monotonic() - self.anunciada < 60:
            return REINTENTO_S       # esta en el WiFi y arrancando: insistir
        return CAIDA_S               # el anuncio la va a despertar antes

    def fallo(self, que, motivo=None):
        """Una vuelta sin respuesta.

        Del registro, solo el primer fallo de la racha y lo que cambie: la
        ampolleta queda seguido apagada en la pared, y cada vuelta dejaba dos o
        tres lineas, unas 3.800 al dia (01-11-2026). La IP nueva, si la hay, la
        traen los anuncios. Solo si no se pudo escucharlos se escanea la LAN:
        al PRIMER fallo, el caso mas comun (el puente arranca con la IP del
        .env y el aparato ya se mudo), y despues cada REBUSCAR_S.
        """
        self.dev = None                  # fuerza reconexion la proxima
        if self.fallos == 0 and motivo:
            log.info("%s no contesta: %s", que, motivo)
        self.fallos += 1
        if self.escucha or time.monotonic() < self.rebuscar:
            return
        self.rebuscar = time.monotonic() + REBUSCAR_S
        ip = buscar_ip()
        if ip and ip != self.ip:
            log.info("%s cambio de IP: %s -> %s (conviene actualizar el .env)",
                     que, self.ip, ip)
            self.ip = ip
        elif ip:
            log.info("%s responde en %s pero rechaza la clave: "
                     "corre refrescar_clave.py", que, ip)
        elif self.fallos == 1:
            log.info("%s no aparece en la red (apagada en la pared, o sin WiFi)", que)

    def _puerto_abierto(self):
        """Un solo intento, de 2 s, contra el puerto local."""
        try:
            socket.create_connection((self.ip, PUERTO), timeout=2).close()
            return True
        except OSError:
            return False

    def _connect(self):
        d = tinytuya.BulbDevice(DEV_ID, self.ip, LOCAL_KEY)
        d.set_version(VERSION)
        # Una conexion por consulta, igual que en tuya_switch.py. Con el socket
        # abierto, la ampolleta empuja su estado cada vez que cambia, y
        # tinytuya devuelve el PRIMER mensaje del socket, no la respuesta a la
        # pregunta: el poll queda leyendo estados viejos. En la v3.5 cada
        # conexion negocia una clave de sesion (dos mensajes cortos mas), que
        # cada 8 s en la LAN no se nota. Mantener el socket y vaciarlo antes de
        # preguntar saldria mas barato, pero depende de jugar con los timeouts
        # de tinytuya por dentro.
        d.set_socketPersistent(False)
        # Crear el objeto no toca la red: tinytuya conecta recien al consultar.
        # Por eso aca no se anota nada; hasta el 01-11-2026 decia "conectada"
        # cada 36 s con la ampolleta apagada en la pared.
        self.dev = d

    def ensure(self):
        """True si vale la pena preguntarle algo a la ampolleta.

        Mientras esta caida, antes de dejar que tinytuya lo intente se prueba el
        puerto: tinytuya reintenta por su cuenta, y cada consulta a una
        ampolleta apagada dejaba el puente ~36 s bloqueado, y con el las
        ordenes que iban llegando.
        """
        if self.fallos and not self._puerto_abierto():
            self.fallo("la ampolleta")
            return False
        if self.dev is None:
            try:
                self._connect()
            except Exception as e:
                self.fallo("la ampolleta", "no se pudo preparar: %s" % e)
                return False
        return True

    def status(self):
        """dict de DPS, o None si no responde."""
        if not self.ensure():
            return None
        try:
            st = self.dev.status()
            if isinstance(st, dict) and "dps" in st:
                if self.anunciada_desde:
                    log.info("contesto %.0f s despues del primer anuncio",
                             time.monotonic() - self.anunciada_desde)
                self.fallos = 0
                self.anunciada = self.anunciada_desde = 0.0
                self.rebuscar = 0.0
                return st["dps"]
            # Un dict con 'Error': no contesto (901 es la red) o contesto mal
            # (clave, version).
            motivo = "respuesta rara: %s" % st
        except Exception as e:
            motivo = "status fallo: %s" % e
        self.fallo("la ampolleta", motivo)
        return None

    def apply(self):
        """Manda el estado deseado escribiendo los DPS directamente.

        No se usan los helpers set_colour/set_brightness de tinytuya porque
        dependen de que adivine el "bulb type" y mandan escalas equivocadas.
        El mapping real de esta ampolleta (del wizard) es:
          20 switch_led (bool)         21 work_mode ("white"/"colour")
          22 bright_value_v2 (10-1000) 23 temp_value_v2 (0-1000)
          24 colour_data_v2 = HHHH SSSS VVVV en hex (h 0-360, s/v 0-1000)
        """
        if not self.ensure():
            return False
        try:
            if state["state"] != "ON":
                self.dev.set_value("20", False)
                return True

            dps = {"20": True}
            brillo = max(10, min(1000, round(state["brightness"] / 255 * 1000)))
            if state["color_mode"] == "rgb":
                c = state["color"]
                h, s, _ = colorsys.rgb_to_hsv(c["r"] / 255, c["g"] / 255, c["b"] / 255)
                # En modo color el brillo va en la V del propio color, no en el 22.
                dps["21"] = "colour"
                dps["24"] = "%04x%04x%04x" % (round(h * 360), round(s * 1000), brillo)
            else:
                # HA manda mireds (153 frio .. 500 calido) -> 0..1000 de Tuya.
                mired = max(153, min(500, int(state["color_temp"])))
                dps["21"] = "white"
                dps["23"] = round((500 - mired) / (500 - 153) * 1000)
                dps["22"] = brillo
            self.dev.set_multiple_values(dps)
            return True
        except Exception as e:
            self.fallo("la ampolleta", "apply fallo: %s" % e)
            return False


def dps_to_state(dps):
    """Traduce los data points de Tuya al estado que entiende HA.

    Las bombillas nuevas usan DPS 20-24; las viejas, 1-5. Se soportan las dos.
    """
    on = dps.get("20", dps.get("1"))
    if on is not None:
        state["state"] = "ON" if on else "OFF"

    mode = dps.get("21", dps.get("2"))
    if mode in ("colour", "color"):
        state["color_mode"] = "rgb"
    elif mode == "white":
        state["color_mode"] = "color_temp"

    # La escala la dice el DP, no el valor: los nuevos (22, 23) van hasta 1000
    # y los viejos (3, 4) hasta 255. Hasta el 20-10-2026 se adivinaba por el
    # numero, y en lo bajo fallaba: brillo 157 de 1000 (16 %) se leia como 157
    # de 255 (62 %), y HA mostraba la ampolleta mucho mas fuerte de lo que
    # estaba. La orden siguiente que no trajera brillo lo mandaba asi.
    bright, escala = (dps["22"], 1000) if "22" in dps else (dps.get("3"), 255)
    if isinstance(bright, int):
        # Normalizamos al 0-255 de HA. Es el brillo del BLANCO: en modo color
        # la ampolleta lo sigue informando, pero el que se ve es la V del color.
        blanco["brightness"] = max(1, min(255, round(bright / escala * 255)))
        if state["color_mode"] == "color_temp":
            state["brightness"] = blanco["brightness"]

    temp, escala = (dps["23"], 1000) if "23" in dps else (dps.get("4"), 255)
    if isinstance(temp, int):
        # 0 (calido) .. escala (frio)  ->  mireds 500..153
        state["color_temp"] = round(500 - temp / escala * (500 - 153))
        blanco["color_temp"] = state["color_temp"]

    raw = dps.get("24", dps.get("5"))
    if isinstance(raw, str) and len(raw) >= 12:
        # colour_data_v2: HHHH SSSS VVVV en hex (H 0-360, S/V 0-1000)
        try:
            h = int(raw[0:4], 16) / 360.0
            s = int(raw[4:8], 16) / 1000.0
            v = int(raw[8:12], 16) / 1000.0
            # El color va a brillo pleno y la V aparte, como brillo: mezclados,
            # un ambar al 5 % llegaba a HA como un color casi negro.
            r, g, b = colorsys.hsv_to_rgb(h, s, 1)
            if state["color_mode"] == "rgb":
                state["brightness"] = max(1, min(255, round(v * 255)))
            state["color"] = {"r": round(r * 255), "g": round(g * 255),
                              "b": round(b * 255)}
        except Exception:
            pass


def fundir(cmd):
    """Suma una orden de HA al estado deseado (solo trae lo que cambia)."""
    if "state" in cmd:
        state["state"] = "ON" if str(cmd["state"]).upper() == "ON" else "OFF"
    if "brightness" in cmd:
        state["brightness"] = max(1, min(255, int(cmd["brightness"])))
    if isinstance(cmd.get("color"), dict):
        col = cmd["color"]
        state["color"] = {"r": int(col.get("r", 255)),
                          "g": int(col.get("g", 255)),
                          "b": int(col.get("b", 255))}
        state["color_mode"] = "rgb"
    if "color_temp" in cmd:
        state["color_temp"] = int(cmd["color_temp"])
        state["color_mode"] = "color_temp"


def aplicar(cmds):
    """Suma varias ordenes juntas (una escena, el deslizador del brillo).

    La regla de la casa: prender una luz apagada sin pedir color la deja en el
    ultimo blanco. Asi el ambar de Buenas noches no aparece al dia siguiente.
    """
    estaba = state["state"] == "ON"
    for c in cmds:
        try:
            fundir(c)
        except (TypeError, ValueError):
            # Corre en el bucle principal: un valor raro no puede tumbar el
            # puente entero.
            log.info("orden rara de HA, se ignora: %s", c)
    if (state["state"] == "ON" and not estaba
            and not any("color" in c or "color_temp" in c for c in cmds)):
        state["color_mode"] = "color_temp"
        state["color_temp"] = blanco["color_temp"]
        if not any("brightness" in c for c in cmds):
            state["brightness"] = blanco["brightness"]


def main():
    if not DEV_ID or not LOCAL_KEY or not DEV_IP:
        raise SystemExit("Faltan TUYA_DEV_ID / TUYA_LOCAL_KEY / TUYA_IP "
                         "(ver README: se sacan con `python3 -m tinytuya wizard`)")

    bulb = Bulb()
    # paho 2.x pide declarar la version de la API de callbacks; 1.x no la
    # conoce. Mismo patron que pi_monitor.py y pc_presence.py.
    try:
        cli = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2)
    except AttributeError:
        cli = mqtt.Client()
    cli.will_set(T_AVAIL, "offline", retain=True)

    # Lo ultimo que se le dijo al broker. Va en un dict, y no en una variable
    # suelta, para que on_connect pueda invalidarlo desde el hilo de red.
    publicado = {"avail": None}

    def on_connect(c, userdata, flags, rc, properties=None):
        log.info("MQTT conectado (rc=%s)", rc)
        c.publish(T_DISC, json.dumps(DISCOVERY), retain=True)
        c.subscribe(T_SET)
        # Reconectar no es volver al estado anterior. Si el broker se
        # reinicio, disparo nuestro Last Will y dejo un "offline" RETENIDO con
        # nuestro nombre; como el aparato no habia cambiado, el bucle no tenia
        # nada nuevo que decir y ese offline se quedaba pegado para siempre.
        # HA mostraba la luz muerta con el aparato sano al lado. Por eso al
        # reconectar se olvida lo ya dicho y se vuelve a decir todo.
        publicado["avail"] = None

    # Las ordenes de HA llegan en el hilo de red de paho, pero las ejecuta el
    # bucle principal. Antes se aplicaban ahi mismo, en paralelo con el poll:
    # una lectura que habia salido ANTES de la orden volvia DESPUES y, al pasar
    # por dps_to_state, pisaba con el estado viejo el que se acababa de pedir.
    # (Y mientras se hablaba con la ampolleta, el hilo de MQTT quedaba parado.)
    ordenes = queue.Queue()

    def on_message(c, userdata, msg):
        try:
            cmd = json.loads(msg.payload)
        except Exception:
            return
        if isinstance(cmd, dict):
            ordenes.put(cmd)

    # Los anuncios entran a la misma cola, como una tupla ("anuncio", ip), asi
    # despiertan al bucle sin esperar el poll. Una orden de MQTT nunca es una
    # tupla: nadie de afuera puede mandar al puente a hablarle a otra IP.
    def al_anunciarse(ip):
        if bulb.fallos:       # en linea se anuncia igual cada 5 s: no interesa
            ordenes.put(("anuncio", ip))

    socks = abrir_escucha()
    if socks:
        bulb.escucha = True
        threading.Thread(target=escuchar_anuncios, args=(socks, al_anunciarse),
                         daemon=True).start()

    cli.on_connect = on_connect
    cli.on_message = on_message
    cli.connect(BROKER, 1883, keepalive=30)
    cli.loop_start()

    while True:
        # Esperar la orden ES la pausa del poll: si llega una, se atiende al
        # toque, y la lectura de abajo ya sale despues de escribir.
        try:
            cmd = ordenes.get(timeout=bulb.espera())
        except queue.Empty:
            cmd = None
        pendientes = []
        if cmd is not None:
            pendientes = [cmd]
            while not ordenes.empty():
                pendientes.append(ordenes.get_nowait())
            for p in pendientes:
                if isinstance(p, tuple):
                    bulb.anuncio(p[1])
            pendientes = [p for p in pendientes if isinstance(p, dict)]
        if pendientes:
            # Si llegaron varias juntas (una escena, el deslizador del brillo),
            # se funden y se escribe una sola vez: el resultado es el mismo.
            aplicar(pendientes)
            log.info("HA pide %s", state_json())
            if bulb.apply():
                cli.publish(T_STATE, state_json(), retain=True)

        dps = bulb.status()
        avail = "online" if dps else "offline"
        if avail != publicado["avail"]:
            cli.publish(T_AVAIL, avail, retain=True)
            log.info("ampolleta %s", "alcanzable" if dps else "INALCANZABLE")
            publicado["avail"] = avail
        if dps:
            # Refleja en HA lo que se haya cambiado desde la app o la pared.
            dps_to_state(dps)
            cli.publish(T_STATE, state_json(), retain=True)


if __name__ == "__main__":
    main()
