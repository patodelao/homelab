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

Config por entorno (EnvironmentFile=/home/macmini/homelab/tuya-beacon-<slug>.env),
porque las claves son SECRETAS y no van al repo. La arma importar_claves.py:
  TB_LOCAL_KEY, TB_BEACON_KEY, TB_NODO, [TB_SEQ_INICIAL=1000]
  [TB_SLUG=luz_bt], [TB_NOMBRE=Luz Bluetooth], [TB_ESTADO=<archivo json>]
  [TB_ADAPTADOR=hci0], [BROKER=127.0.0.1]
  [TB_RELE=labo/nodo/rele], [TB_ARRANQUE_S=2]

Con TB_RELE la ampolleta va en una lampara cuyo enchufe es ese rele (el ESP-01
de la lampara de escritorio). Entonces el puente maneja las dos cosas como UNA
luz: apagar corta el rele, prender lo cierra, espera a que la ampolleta
arranque (TB_ARRANQUE_S) y le manda el color. Y si otro prende el rele (el
HomeDeck, el switch de HA), el puente se entera por labo/nodo/rele/state y la
deja en blanco igual.

Prender sin pedir color es SIEMPRE blanco, con el brillo y la temperatura del
ultimo blanco que tuvo: los colores son para escenas o a mano, y no sobreviven
a un apagado. Ver aplicar().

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
RELE   = os.environ.get("TB_RELE", "").strip("/")     # "" = sin rele: la ampolleta va siempre energizada
ARRANQUE_S = float(os.environ.get("TB_ARRANQUE_S", "2"))

T_SET   = "labo/actuador/%s/set"   % SLUG
T_STATE = "labo/actuador/%s/state" % SLUG
T_AVAIL = "labo/actuador/%s/avail" % SLUG
T_DISC  = "homeassistant/light/labo_%s/config" % SLUG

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
MIRED_BLANCO = 250   # 4000 K: el blanco de la primera vez, neutro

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
                  "color_temp": MIRED_BLANCO, "hs": [0.0, 100.0],
                  # el ultimo blanco: a lo que vuelve al prenderla sin pedir color
                  "blanco_brillo": 255, "blanco_temp": MIRED_BLANCO}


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


def fundir(estado, cmd):
    """Suma una orden de HA al estado deseado (solo trae lo que cambia)."""
    if "state" in cmd:
        estado["state"] = "ON" if str(cmd["state"]).upper() == "ON" else "OFF"
    elif any(k in cmd for k in ("brightness", "color", "color_temp")):
        estado["state"] = "ON"   # pedir un color es pedir la luz prendida
    if "brightness" in cmd:
        estado["brightness"] = max(1, min(255, int(cmd["brightness"])))
    if isinstance(cmd.get("color"), dict) and "h" in cmd["color"]:
        estado["hs"] = [float(cmd["color"]["h"]), float(cmd["color"].get("s", 100))]
        estado["color_mode"] = "hs"
    if "color_temp" in cmd:
        estado["color_temp"] = max(MIRED_FRIO, min(MIRED_CALIDO, int(cmd["color_temp"])))
        estado["color_mode"] = "color_temp"


def aplicar(estado, cmds):
    """El estado que sale de sumar `cmds` (ordenes de HA) a `estado`.

    La regla de la casa: prender una luz apagada sin pedir color la deja en
    BLANCO, con el ultimo blanco que tuvo. Asi lo cotidiano (el panel, el
    teclado, el HomeDeck, una automatizacion que solo dice "prender") siempre
    da blanco, y el naranja de Modo peli no aparece al dia siguiente. Una orden
    que trae color o temperatura manda ella.
    """
    nuevo = dict(estado)
    for c in cmds:
        fundir(nuevo, c)
    pide_color = any("color" in c or "color_temp" in c for c in cmds)
    if nuevo["state"] == "ON" and estado["state"] != "ON" and not pide_color:
        nuevo["color_mode"] = "color_temp"
        nuevo["color_temp"] = nuevo.get("blanco_temp", MIRED_BLANCO)
        if not any("brightness" in c for c in cmds):
            nuevo["brightness"] = nuevo.get("blanco_brillo", 255)
    if nuevo["state"] == "ON" and nuevo["color_mode"] == "color_temp":
        nuevo["blanco_brillo"] = nuevo["brightness"]
        nuevo["blanco_temp"] = nuevo["color_temp"]
    return nuevo


def recien_prendida(estado):
    """La ampolleta acaba de recibir corriente: vuelve al ultimo blanco."""
    return aplicar(dict(estado, state="OFF"), [{"state": "ON"}])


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


class Ecos:
    """Las ordenes nuestras al rele que esperan su eco en /state. El rele
    contesta a veces tarde (4 s): un eco que llega despues de otra orden
    nuestra es "viejo" y se ignora; uno que no calza con nada es "ajeno"
    (el HomeDeck, el boton, REL)."""
    VENCE_S = 10

    def __init__(self):
        self.pendientes = []                  # (valor, monotonic)

    def pedir(self, valor, ahora):
        self.pendientes.append((valor, ahora))

    def llega(self, valor, ahora):
        self.pendientes = [p for p in self.pendientes if ahora - p[1] < self.VENCE_S]
        for i, (v, _) in enumerate(self.pendientes):
            if v == valor:
                del self.pendientes[:i + 1]
                return "viejo" if self.pendientes else "nuestro"
        return "ajeno"


def main():
    for v in ("TB_LOCAL_KEY", "TB_BEACON_KEY", "TB_NODO"):
        if not os.environ.get(v):
            raise SystemExit("Falta %s (ver README: lo arma importar_claves.py)" % v)
    luz = Ampolleta()

    try:
        cli = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2)
    except AttributeError:
        cli = mqtt.Client()
    cli.will_set(T_AVAIL, "offline", retain=True)

    # Todo entra por una cola y lo atiende el bucle de abajo, uno a la vez:
    # ("ha", orden) de HA, ("rele", "ON"/"OFF") y ("rele_status", "online"...).
    ordenes = queue.Queue()
    publicado = {"avail": None}
    rele = {"on": None, "online": None}
    ecos = Ecos()

    def on_connect(c, userdata, flags, rc, properties=None):
        log.info("MQTT conectado (rc=%s)", rc)
        c.publish(T_DISC, json.dumps(DISCOVERY), retain=True)
        c.publish(T_STATE, estado_json(luz.estado), retain=True)
        c.subscribe(T_SET)
        if RELE:
            c.subscribe(RELE + "/state")
            c.subscribe(RELE + "/status")
        publicado["avail"] = None   # el Last Will pudo dejar un offline retenido

    def on_message(c, userdata, msg):
        texto = msg.payload.decode("utf-8", "replace").strip()
        if RELE and msg.topic == RELE + "/state":
            ordenes.put(("rele", texto.upper(), msg.retain))
            return
        if RELE and msg.topic == RELE + "/status":
            ordenes.put(("rele_status", texto, msg.retain))
            return
        try:
            cmd = json.loads(texto)
        except Exception:
            return
        if isinstance(cmd, dict):
            ordenes.put(("ha", cmd, False))

    cli.on_connect = on_connect
    cli.on_message = on_message
    cli.connect(BROKER, 1883, keepalive=30)
    cli.loop_start()
    log.info("puente listo: %s (nodo %s, secuencia %d%s)", NOMBRE, luz.nodo.hex(), luz.seq,
             ", rele %s" % RELE if RELE else "")

    def mandar_rele(on):
        ecos.pedir(on, time.monotonic())
        rele["on"] = on
        cli.publish(RELE + "/set", "ON" if on else "OFF")

    # La ampolleta recien energizada tarda en arrancar y no recuerda nada:
    # hay que mandarle TODO despues de ARRANQUE_S, dos veces (va sin acuse y
    # la primera puede caer justo mientras arranca). No se duerme aqui: el
    # bucle sigue atendiendo (un OFF a los 2 s se cumple al tiro) y el estado
    # se publica apenas se cierra el rele, para que el teclado y HA vean ON.
    arranque = {"estado": None, "envios": []}   # envios: monotonic de cada emision pendiente

    def arrancar(nuevo):
        ahora = time.monotonic()
        arranque["estado"] = dict(nuevo)
        arranque["envios"] = [ahora + ARRANQUE_S, ahora + ARRANQUE_S + 1.5]

    def cancelar_arranque():
        arranque["estado"], arranque["envios"] = None, []

    def atender_arranque():
        """Emite lo pendiente del arranque si ya toco. Devuelve si la radio anduvo."""
        if not arranque["envios"] or time.monotonic() < arranque["envios"][0]:
            return True
        arranque["envios"].pop(0)
        luz.enviado = None
        listo = luz.emitir(arranque["estado"])
        if not arranque["envios"]:
            arranque["estado"] = None
        return listo

    ok = True
    while True:
        if arranque["envios"] and time.monotonic() >= arranque["envios"][0]:
            ok = atender_arranque()
        espera = 30.0
        if arranque["envios"]:
            espera = max(0.0, arranque["envios"][0] - time.monotonic())
        try:
            tipo, dato, retenido = ordenes.get(timeout=espera)
        except queue.Empty:
            tipo = None
            if arranque["envios"]:
                continue                            # le toca al arranque, arriba

        if tipo == "rele_status":
            rele["online"] = dato == "online"
            if not rele["online"]:
                rele["on"] = None           # se reinicia o se corto la luz: no se sabe
        elif tipo == "rele":
            # El rele queda cerrado de costumbre: la ampolleta se prende y se
            # apaga por Bluetooth. Abierto, en cambio, no hay luz.
            eco = "ajeno" if retenido else ecos.llega(dato == "ON", time.monotonic())
            if eco == "viejo":
                continue                            # eco tardio de una orden ya superada
            nuestro = eco == "nuestro"
            antes, rele["on"] = rele["on"], dato == "ON"
            if rele["on"] and antes is False and not nuestro:
                # Lo cerro REL, el interruptor de HA o el HomeDeck: la
                # ampolleta arranca prendida, y se la deja en blanco.
                log.info("el rele se cerro por fuera: blanco")
                nuevo = recien_prendida(luz.estado)
                arrancar(nuevo)
                luz.estado = nuevo
            elif rele["on"] and antes is None:
                # El nodo volvio (un corte de luz, un reinicio) o arranca el
                # puente: la ampolleta pudo prenderse sola con la corriente, asi
                # que se le manda lo que tenia. Si estaba apagada, se apaga.
                log.info("rele cerrado al volver: se repone %s", luz.estado["state"])
                arrancar(luz.estado)
            elif not rele["on"]:
                if antes and not nuestro and not retenido:
                    log.info("el rele se abrio por fuera")
                cancelar_arranque()
                luz.estado = dict(luz.estado, state="OFF")
                luz.enviado = None                  # sin corriente olvida todo
            cli.publish(T_STATE, estado_json(luz.estado), retain=True)
        elif tipo == "ha":
            # Las ordenes que llegan juntas (una escena, un deslizador) se
            # funden y se emiten una sola vez.
            pendientes = [dato]
            time.sleep(0.15)
            while not ordenes.empty():
                t, d, r = ordenes.get_nowait()
                if t == "ha":
                    pendientes.append(d)
                else:
                    ordenes.put((t, d, r))          # lo del rele, para la vuelta siguiente
                    break
            nuevo = aplicar(luz.estado, pendientes)
            log.info("HA pide %s", estado_json(nuevo))
            if RELE and rele["online"] is not False:
                if nuevo["state"] == "OFF":
                    # Se apaga solo por Bluetooth: el rele sigue cerrado (asi
                    # no se le corta la corriente a la ampolleta a cada rato,
                    # que la puede resetear). Solo REL, HA o el HomeDeck lo abren.
                    cancelar_arranque()
                    ok = luz.emitir(nuevo)
                elif rele["on"] is not True:
                    mandar_rele(True)
                    arrancar(nuevo)
                    ok = True
                elif arranque["envios"]:
                    arranque["estado"] = dict(nuevo)  # aun arrancando: se manda esto
                    ok = True
                else:
                    ok = luz.emitir(nuevo)
            else:
                ok = luz.emitir(nuevo)              # sin rele (o caido): solo Bluetooth
            if ok:
                luz.estado = nuevo
            cli.publish(T_STATE, estado_json(luz.estado), retain=True)
        elif not ok:
            # Sin esto, una falla dejaba la luz "no disponible" en HA para
            # siempre: HA no deja mandar ordenes a una luz no disponible, y sin
            # ordenes nunca se volvia a probar. Se prueba la radio sin emitir.
            try:
                luz.radio.stop_advertising()
                ok = True
                log.info("la radio volvio a responder")
            except (OSError, TimeoutError, RuntimeError):
                pass
        avail = "online" if ok else "offline"
        if avail != publicado["avail"]:
            cli.publish(T_AVAIL, avail, retain=True)
            publicado["avail"] = avail


if __name__ == "__main__":
    main()
