#!/usr/bin/env python3
"""
tuya_beacon_luz.py — puente MQTT -> ampolleta Tuya solo-Bluetooth (Beacon Mesh P2).

Mismo patron que tuya_bulb.py y led_ble.py: expone la ampolleta como una LUZ en
Home Assistant por MQTT Discovery (schema json), con encendido, brillo, blanco
calido/frio y color.

La diferencia es que esta ampolleta NO se conecta: no tiene WiFi ni GATT. La app
le habla con ANUNCIOS BLE cifrados (Tuya "Beacon Mesh P2") y ella nunca contesta.
El servidor emite esos mismos anuncios por HCI crudo (beacon_p2.py). Por eso:

  - El estado que ve HA es el ULTIMO QUE SE MANDO, no el real. Si alguien usa
    la app o el interruptor de pared, HA no se entera.
  - No hay forma de saber si esta energizada: la disponibilidad dice si el
    PUENTE anda (y si la radio acepto la orden), no si la ampolleta escucho.
  - Cada orden lleva una secuencia de 2 bytes que tiene que CRECER siempre. Se
    guarda en disco antes de emitir, asi un reinicio nunca repite un numero
    (la ampolleta ignoraria la orden en silencio). Tope: 65535.

Al prenderse vuelve SIEMPRE en blanco (TB_BLANCO_*), aunque la ultima vez haya
quedado de color: el color es de las escenas y del control a mano, mientras
esta prendida. Una orden de prender que trae color o temperatura se respeta.

Con TB_RELE, la ampolleta esta puesta en una lampara cuyo rele tambien se
maneja por MQTT, y las dos son UNA sola luz (ver la clase Lampara): prender
cierra el rele y despues le habla por Bluetooth; apagar corta la corriente.

Config por entorno (EnvironmentFile=/home/macmini/homelab/tuya-beacon-<slug>.env),
porque las claves son SECRETAS y no van al repo. La arma importar_claves.py:
  TB_LOCAL_KEY, TB_BEACON_KEY, TB_NODO, [TB_SEQ_INICIAL=1000]
  [TB_SLUG=luz_bt], [TB_NOMBRE=Luz Bluetooth], [TB_ESTADO=<archivo json>]
  [TB_ADAPTADOR=hci0], [BROKER=127.0.0.1]
  [TB_RELE=labo/nodo/rele]   topic base del rele de su lampara; vacio = sin rele
  [TB_BLANCO_MIRED=250], [TB_BLANCO_BRILLO=255]   el blanco al prender (250 = 4000 K)

Necesita CAP_NET_RAW (el servicio homelab-beacon@ se la da, sin ser root).
"""
import json
import logging
import os
import queue
import time

import paho.mqtt.client as mqtt

import beacon_p2 as p2

logging.basicConfig(level=logging.INFO, format="%(asctime)s %(message)s")
log = logging.getLogger("beacon")

SLUG   = os.environ.get("TB_SLUG", "luz_bt")
NOMBRE = os.environ.get("TB_NOMBRE", "Luz Bluetooth")
BROKER = os.environ.get("BROKER", "127.0.0.1")
ESTADO = os.environ.get("TB_ESTADO", "/home/macmini/homelab/tuya-beacon-%s.estado.json" % SLUG)

T_SET   = "labo/actuador/%s/set"   % SLUG
T_STATE = "labo/actuador/%s/state" % SLUG
T_AVAIL = "labo/actuador/%s/avail" % SLUG
T_DISC  = "homeassistant/light/labo_%s/config" % SLUG

RELE = os.environ.get("TB_RELE", "").strip("/")   # "" = la ampolleta no cuelga de un rele
BLANCO_MIRED  = int(os.environ.get("TB_BLANCO_MIRED", "250"))
BLANCO_BRILLO = int(os.environ.get("TB_BLANCO_BRILLO", "255"))

ARRANQUE_S = 2.0    # de cerrar el rele a que la ampolleta escucha
REPASO_S   = 5.0    # se le repite todo, por si arranco mas lento
MINIMO_S   = 30.0   # nunca menos que esto con corriente (ver Lampara)
RELE_S     = 5.0    # cuanto se espera que el rele confirme que cerro

ORIGEN = bytes.fromhex("8001")   # nuestra direccion: la app usa otra, asi las secuencias no chocan
SEQ_MAX = 0xFFFF
SEQ_AVISO = 60000

# Mapa de DPs del modulo "8003 pwmRGBCW" (el mismo que probo tuya-beacon-linux).
DP_POWER  = 1    # bool
DP_MODO   = 2    # enum: 0 blanco, 1 color
DP_BRILLO = 3    # 10..1000 (modo blanco)
DP_TEMP   = 4    # 0 (calido) .. 1000 (frio)
DP_COLOR  = 11   # raw: H (2 bytes, 0..359), S (0..100), V (0..100)

# HA trabaja en mireds: 154 = 6500 K (frio), 370 = 2700 K (calido).
MIRED_FRIO, MIRED_CALIDO = 154, 370

DISCOVERY = {
    "schema": "json",
    "name": None,                  # hereda el del device (no duplica el id)
    "unique_id": "labo_%s" % SLUG,
    "icon": "mdi:lightbulb-on-outline",
    "command_topic": T_SET,
    "state_topic": T_STATE,
    "availability_topic": T_AVAIL,
    "brightness": True,
    "supported_color_modes": ["hs", "color_temp"],
    "min_mireds": MIRED_FRIO,
    "max_mireds": MIRED_CALIDO,
    "device": {"identifiers": ["labo_%s" % SLUG], "name": NOMBRE,
               "manufacturer": "Tuya", "model": "8003 pwmRGBCW (Beacon Mesh, solo BT)"},
}

ESTADO_INICIAL = {"state": "ON", "brightness": 255, "color_mode": "color_temp",
                  "color_temp": 260, "hs": [0.0, 100.0]}


# --- de estado de HA a DPs (sin radio: lo prueban los tests) -----------------

def brillo_blanco(b255):
    """Brillo de HA (1..255) -> 10..1000 de la ampolleta."""
    return round(10 + (max(1, min(255, b255)) - 1) / 254 * 990)


def brillo_color(b255):
    """Brillo de HA (1..255) -> la V del color, 1..100."""
    return max(1, round(max(1, min(255, b255)) / 255 * 100))


def temp_tuya(mired):
    """Mireds de HA -> 0 (calido) .. 1000 (frio)."""
    m = max(MIRED_FRIO, min(MIRED_CALIDO, int(mired)))
    return round((MIRED_CALIDO - m) / (MIRED_CALIDO - MIRED_FRIO) * 1000)


def dps_para(nuevo, enviado):
    """Los DPs que hay que mandar para pasar de `enviado` a `nuevo`.

    Solo lo que cambio: cada bloque cuesta medio segundo de radio y una
    secuencia. `enviado` None (recien arrancado) manda todo.

    El encendido va SIEMPRE, cambie o no. La ampolleta no contesta, asi que
    `enviado` es lo que mandamos, no como esta: si se la prendio desde Smart
    Life o volvio la corriente del interruptor de pared (al volver la luz se
    prende sola), el puente cree que esta apagada y un "apagar" que se salteara
    por "ya esta apagada" no la apagaria nunca. El DP de encendido son 3 bytes:
    cabe en el mismo bloque que el brillo, asi que no cuesta radio de mas.
    """
    if nuevo["state"] == "OFF":
        return [(DP_POWER, p2.DP_BOOL, b"\x00")]
    dps = [(DP_POWER, p2.DP_BOOL, b"\x01")]
    if not enviado or enviado["state"] != "ON":
        enviado = None   # al prender, se repite el modo: pudo cambiar desde la app

    def cambio(*claves):
        return enviado is None or any(nuevo[k] != enviado[k] for k in claves)

    if nuevo["color_mode"] == "hs":
        if cambio("color_mode", "hs", "brightness"):
            h, s = nuevo["hs"]
            dps.append((DP_MODO, p2.DP_ENUM, b"\x01"))
            dps.append((DP_COLOR, p2.DP_RAW, (round(h) % 360).to_bytes(2, "big")
                        + bytes([max(0, min(100, round(s))), brillo_color(nuevo["brightness"])])))
    else:
        if cambio("color_mode"):
            dps.append((DP_MODO, p2.DP_ENUM, b"\x00"))
        if cambio("color_mode", "brightness"):
            dps.append((DP_BRILLO, p2.DP_VALUE, brillo_blanco(nuevo["brightness"]).to_bytes(4, "big")))
        if cambio("color_mode", "color_temp"):
            dps.append((DP_TEMP, p2.DP_VALUE, temp_tuya(nuevo["color_temp"]).to_bytes(4, "big")))
    return dps


def empaquetar(dps):
    """Reparte los DPs en payloads de hasta 16 bytes (lo que cabe en un bloque)."""
    paquetes, actual, largo = [], [], 0
    for dp in dps:
        n = 2 + len(dp[2])   # id + tipo/largo + valor
        if actual and largo + n > 16:
            paquetes.append(p2.dp_payload(actual))
            actual, largo = [], 0
        actual.append(dp)
        largo += n
    if actual:
        paquetes.append(p2.dp_payload(actual))
    return paquetes


def blanco(estado):
    """La luz de todos los dias: como queda siempre al prenderla."""
    estado.update(color_mode="color_temp", color_temp=BLANCO_MIRED, brightness=BLANCO_BRILLO)


def fundir(estado, cmd):
    """Suma una orden de HA al estado deseado (solo trae lo que cambia)."""
    estaba = estado["state"] == "ON"
    if "state" in cmd:
        estado["state"] = "ON" if str(cmd["state"]).upper() == "ON" else "OFF"
    elif any(k in cmd for k in ("brightness", "color", "color_temp")):
        estado["state"] = "ON"   # pedir un color es pedir la luz prendida
    if estado["state"] == "ON" and not estaba:
        blanco(estado)           # lo que la orden diga de color o brillo va encima
    if "brightness" in cmd:
        estado["brightness"] = max(1, min(255, int(cmd["brightness"])))
    if isinstance(cmd.get("color"), dict) and "h" in cmd["color"]:
        estado["hs"] = [float(cmd["color"]["h"]), float(cmd["color"].get("s", 100))]
        estado["color_mode"] = "hs"
    if "color_temp" in cmd:
        estado["color_temp"] = max(MIRED_FRIO, min(MIRED_CALIDO, int(cmd["color_temp"])))
        estado["color_mode"] = "color_temp"


def estado_json(estado):
    s = {"state": estado["state"], "brightness": estado["brightness"],
         "color_mode": estado["color_mode"]}
    if estado["color_mode"] == "hs":
        s["color"] = {"h": estado["hs"][0], "s": estado["hs"][1]}
    else:
        s["color_temp"] = estado["color_temp"]
    return json.dumps(s)


# --- disco: secuencia y ultimo estado -----------------------------------------

def leer_disco():
    try:
        with open(ESTADO) as f:
            d = json.load(f)
        return d if isinstance(d, dict) else {}
    except (OSError, ValueError):
        return {}


def escribir_disco(d):
    tmp = ESTADO + ".tmp"
    fd = os.open(tmp, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w") as f:
        json.dump(d, f)
        f.flush()
        os.fsync(f.fileno())
    os.replace(tmp, ESTADO)


class Ampolleta:
    def __init__(self):
        self.local_key = p2.key_from_string(os.environ["TB_LOCAL_KEY"])
        self.beacon_key = bytes.fromhex(os.environ["TB_BEACON_KEY"])
        self.nodo = bytes.fromhex(os.environ["TB_NODO"])
        self.radio = p2.Radio(os.environ.get("TB_ADAPTADOR", "hci0"))
        disco = leer_disco()
        # La secuencia parte de la mayor entre el disco y la del .env: al migrar
        # desde tuya-beacon-linux, el .env trae la que esa herramienta ya uso.
        self.seq = max(int(disco.get("seq", 0)), int(os.environ.get("TB_SEQ_INICIAL", "1000")))
        self.estado = dict(ESTADO_INICIAL, **disco.get("estado", {}))
        self.enviado = None

    def emitir(self, nuevo):
        """Manda lo que falta para llegar a `nuevo`. True si la radio lo acepto."""
        paquetes = empaquetar(dps_para(nuevo, self.enviado))
        if not paquetes:
            return True
        if self.seq + len(paquetes) > SEQ_MAX:
            log.error("secuencia agotada (65535): hay que re-emparejar y volver a capturar")
            return False
        primera = self.seq
        self.seq += len(paquetes)
        # Primero el disco, despues la radio: un corte en el medio pierde a lo
        # sumo unos numeros, nunca repite uno.
        escribir_disco({"seq": self.seq, "estado": nuevo})
        anuncios = [p2.advertisement(p2.build_frame(ORIGEN, self.nodo, primera + i, p,
                                                    self.local_key, self.beacon_key))
                    for i, p in enumerate(paquetes)]
        try:
            self.radio.advertise(anuncios)
        except (OSError, TimeoutError, RuntimeError) as e:
            log.info("la radio rechazo la orden: %s", e)
            self.enviado = None   # la proxima vez se manda todo
            return False
        self.enviado = dict(nuevo)
        if self.seq >= SEQ_AVISO:
            log.info("ojo: secuencia en %d de 65535", self.seq)
        return True


class Lampara:
    """La ampolleta y el rele que le da corriente, como una sola luz.

    Prender cierra el rele, espera que la ampolleta arranque y le manda el
    estado completo. Apagar abre el rele: queda apagada de verdad, la haya
    escuchado o no.

    El cuidado es no cortarle la corriente seguido: varios prendidos cortos
    seguidos la RESETEAN y se pierde el emparejamiento (y con el, las claves).
    Por eso, una vez con corriente la mantiene MINIMO_S: si se la apaga antes,
    se apaga por Bluetooth y el rele se abre cuando se cumplen.

    Si el rele lo mueve otro (el HomeDeck, la tarjeta de la lampara en HA), se
    lo sigue: prendido es blanco, apagado es apagado.

    No toca la red ni la radio: recibe `amp` (estado y emitir), `mover_rele`
    (publica ON/OFF) y el reloj, y asi se prueba en test_beacon.py.
    """

    def __init__(self, amp, mover_rele, reloj=time.monotonic):
        self.amp, self.mover_rele, self.reloj = amp, mover_rele, reloj
        self.rele = None         # True / False / None: todavia no dijo como esta
        self.t_corriente = 0.0   # desde cuando tiene corriente
        self.t_pedido = None     # cuando se pidio cerrar, hasta que confirme
        self.corte = None        # cuando abrir el rele
        self.emisiones = []      # cuando mandarle el estado completo
        self.ok = True           # la radio acepto lo ultimo

    def prendida(self):
        """Lo que se publica: con el rele abierto no hay luz, se haya pedido o no."""
        return self.amp.estado["state"] == "ON" and self.rele is True

    def ordenar(self, nuevo):
        ahora = self.reloj()
        self.amp.estado = nuevo
        if nuevo["state"] == "ON":
            self.corte = None
            if self.rele is not True:
                if self.t_pedido is None:
                    self._cerrar(ahora)
            elif ahora >= self.t_corriente + ARRANQUE_S:
                self.ok = self.amp.emitir(nuevo)
            # si esta arrancando, la emision pendiente lleva este estado
            return
        if self.t_pedido is not None or self.rele is True:
            desde = self.t_corriente if self.rele is True else ahora
            if self.rele is True and ahora >= desde + MINIMO_S:
                self._abrir()
                return
            self.corte = desde + MINIMO_S
            if self.rele is True and ahora >= desde + ARRANQUE_S:
                self.emisiones = []
                self.ok = self.amp.emitir(nuevo)
            return
        self._abrir()            # ya abierto, o sin saber: abrirlo no hace dano

    def al_rele(self, cerrado):
        """El rele publico su estado."""
        ahora, antes = self.reloj(), self.rele
        if not cerrado:
            if self.t_pedido is not None:
                return           # el eco de antes de pedirlo; si no cierra, vence en tick()
            self.rele, self.corte, self.emisiones = False, None, []
            self.amp.enviado = None
            self.amp.estado = dict(self.amp.estado, state="OFF")
            return
        self.rele, pedido, self.t_pedido = True, self.t_pedido, None
        if antes is True:
            return
        self.amp.enviado = None  # recien prendida: no se sabe como arranco
        if antes is None and pedido is None:
            # Arranco el puente con la lampara ya prendida: no se le toca el
            # color, solo se corrige lo que se creia apagado.
            self.t_corriente = ahora - MINIMO_S
            if self.amp.estado["state"] == "ON":
                return
        else:
            self.t_corriente = ahora
        if self.corte is not None:
            self.corte = self.t_corriente + MINIMO_S
        elif self.amp.estado["state"] != "ON":     # la prendio otro
            self.amp.estado = dict(self.amp.estado, state="ON")
            blanco(self.amp.estado)
        self.emisiones = [ahora + ARRANQUE_S, ahora + REPASO_S]

    def tick(self):
        """Lo que quedo para despues. True si cambio algo que publicar."""
        ahora = self.reloj()
        if self.t_pedido is not None and ahora >= self.t_pedido + RELE_S:
            log.info("el rele no confirmo que cerro: la lampara queda apagada")
            self.amp.estado = dict(self.amp.estado, state="OFF")
            self._abrir()
            return True
        if self.emisiones and ahora >= self.emisiones[0]:
            self.emisiones = [t for t in self.emisiones if t > ahora]
            self.amp.enviado = None
            self.ok = self.amp.emitir(self.amp.estado)
            return True
        if self.corte is not None and ahora >= self.corte:
            self._abrir()
        return False

    def espera(self, tope):
        """Segundos hasta lo proximo que hay que hacer, a lo sumo `tope`."""
        hitos = list(self.emisiones)
        if self.corte is not None:
            hitos.append(self.corte)
        if self.t_pedido is not None:
            hitos.append(self.t_pedido + RELE_S)
        return max(0.0, min([tope] + [t - self.reloj() for t in hitos]))

    def _cerrar(self, ahora):
        self.t_pedido = ahora
        self.mover_rele(True)

    def _abrir(self):
        self.corte, self.t_pedido, self.emisiones = None, None, []
        self.amp.enviado = None
        self.mover_rele(False)


class SinRele:
    """La ampolleta en un portalamparas cualquiera, con la misma cara que Lampara."""

    def __init__(self, amp):
        self.amp, self.ok = amp, True

    def prendida(self):
        return self.amp.estado["state"] == "ON"

    def ordenar(self, nuevo):
        self.ok = self.amp.emitir(nuevo)
        if self.ok:
            self.amp.estado = nuevo

    def tick(self):
        return False

    def espera(self, tope):
        return tope


def main():
    for v in ("TB_LOCAL_KEY", "TB_BEACON_KEY", "TB_NODO"):
        if not os.environ.get(v):
            raise SystemExit("Falta %s (ver README: lo arma importar_claves.py)" % v)
    amp = Ampolleta()

    try:
        cli = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2)
    except AttributeError:
        cli = mqtt.Client()
    cli.will_set(T_AVAIL, "offline", retain=True)

    luz = SinRele(amp)
    if RELE:
        luz = Lampara(amp, lambda on: cli.publish(RELE + "/set", "ON" if on else "OFF", qos=1))

    eventos = queue.Queue()      # ("orden", dict) | ("rele", bool) | ("red", bool) | ("hola", None)

    def on_connect(c, userdata, flags, rc, properties=None):
        log.info("MQTT conectado (rc=%s)", rc)
        c.publish(T_DISC, json.dumps(DISCOVERY), retain=True)
        c.subscribe(T_SET)
        if RELE:
            c.subscribe(RELE + "/state", qos=1)
            c.subscribe(RELE + "/status", qos=1)
        eventos.put(("hola", None))   # el Last Will pudo dejar un offline retenido

    def on_message(c, userdata, msg):
        if msg.topic == T_SET:
            try:
                cmd = json.loads(msg.payload)
            except Exception:
                return
            if isinstance(cmd, dict):
                eventos.put(("orden", cmd))
        elif msg.topic == RELE + "/state":
            eventos.put(("rele", msg.payload.strip().upper() == b"ON"))
        elif msg.topic == RELE + "/status":
            eventos.put(("red", msg.payload == b"online"))

    cli.on_connect = on_connect
    cli.on_message = on_message
    cli.connect(BROKER, 1883, keepalive=30)
    cli.loop_start()
    log.info("puente listo: %s (nodo %s, secuencia %d%s)", NOMBRE, amp.nodo.hex(), amp.seq,
             ", rele %s" % RELE if RELE else "")

    publicado = {"state": None, "avail": None}

    def publicar(que, topic, valor):
        if publicado[que] != valor:
            cli.publish(topic, valor, retain=True)
            publicado[que] = valor

    rele_en_red = not RELE       # sin su rele la lampara no se puede prender
    while True:
        try:
            lote = [eventos.get(timeout=luz.espera(30))]
        except queue.Empty:
            lote = []
        if lote and lote[0][0] == "orden":
            # Las ordenes que llegan juntas (una escena, un deslizador) se
            # funden y se emiten una sola vez.
            time.sleep(0.15)
            while not eventos.empty():
                lote.append(eventos.get_nowait())

        nuevo, ordenado = dict(amp.estado), False
        for que, dato in lote:
            if que == "orden":
                fundir(nuevo, dato)
                ordenado = True
                continue
            if ordenado:         # el rele cambio despues: primero lo pedido
                luz.ordenar(nuevo)
                ordenado = False
            if que == "rele":
                luz.al_rele(dato)
                log.info("rele %s", "ON" if dato else "OFF")
            elif que == "red":
                rele_en_red = dato
            else:
                publicado.update(state=None, avail=None)
            nuevo = dict(amp.estado)
        if ordenado:
            log.info("HA pide %s", estado_json(nuevo))
            luz.ordenar(nuevo)
            publicado["state"] = None   # toda orden se contesta, aunque no cambie nada
        luz.tick()

        if not lote and not luz.ok:
            # Sin esto, una falla dejaba la luz "no disponible" en HA para
            # siempre: HA no deja mandar ordenes a una luz no disponible, y sin
            # ordenes nunca se volvia a probar. Se prueba la radio sin emitir.
            try:
                amp.radio.stop_advertising()
                luz.ok = True
                log.info("la radio volvio a responder")
            except (OSError, TimeoutError, RuntimeError):
                pass
        publicar("state", T_STATE,
                 estado_json(dict(amp.estado, state="ON" if luz.prendida() else "OFF")))
        publicar("avail", T_AVAIL, "online" if luz.ok and rele_en_red else "offline")


if __name__ == "__main__":
    main()
