#!/usr/bin/env python3
"""
teclado_mk16.py — puente Bluetooth <-> MQTT del teclado MK-16.

El MK-16 (Arduino Uno + HC-06, firmware en el proyecto de KiCad) vive en la
misma pieza que el servidor, así que le habla DIRECTO al Mac mini por
Bluetooth clásico: RFCOMM, el "puerto serie" del HC-06. Sin PC de por medio y
sin WiFi.

  Teclado -> servidor  K,<id>,<1|0>,<etiqueta>   tecla presionada / soltada
                       M,<id>                    tecla mantenida
                       I,<nombre>,<versión>,<crc>  al arrancar
                       ?                         pide el mapa de nuevo
  Servidor -> teclado  (cada línea termina en *<XOR en hex>)
                       H,<HH:MM>,<crc>,<activas> latido cada 5 s
                       L,<id>,<banderas>,<etiq>  una tecla del mapa
                       T,<texto> / A,<texto>     aviso breve / alerta
                       B,<contraste>             brillo de la pantalla

Qué hace con eso:
  - Traduce cada tecla a una acción según teclado.toml: luces directo a sus
    puentes (como el HomeDeck: andan aunque HA esté caído), escenas por
    labo/escena/set y órdenes al PC por labo/nodo/pc/cmd.
  - Le devuelve al teclado el resultado REAL de cada acción ("Pieza ON" recién
    cuando el puente de la luz confirma), qué teclas tienen su luz encendida
    (para el mapa en pantalla), la hora y las alertas del bus.
  - Publica cada tecla como disparador de Home Assistant (MQTT Discovery), así
    cualquier tecla se puede usar en una automatización sin tocar este archivo.
  - Recarga teclado.toml solo al guardarlo: cambiar una tecla no pide
    reiniciar nada ni reflashear el teclado.

Corre con el venv:  /home/macmini/venv/bin/python teclado_mk16.py
                    (servicio homelab-teclado)
"""
import asyncio
import json
import logging
import os
import socket
import time
import tomllib
import unicodedata
from dataclasses import dataclass
from pathlib import Path

import aiomqtt

logging.basicConfig(level=logging.INFO, format="%(asctime)s %(message)s")
log = logging.getLogger("teclado")

MAC     = os.environ.get("MK16_MAC", "98:D3:32:70:C8:BE")   # el HC-06
CANAL   = int(os.environ.get("MK16_CANAL", "1"))           # canal RFCOMM del SPP
BROKER  = os.environ.get("BROKER", "127.0.0.1")
MAPA    = Path(os.environ.get("MK16_MAPA", Path(__file__).resolve().with_name("teclado.toml")))
VERSION = "2026-10-06"

NODO      = "mk16"
T_STATUS  = f"labo/nodo/{NODO}/status"     # online = teclado enlazado
T_TECLA   = f"labo/nodo/{NODO}/tecla"      # "05_toque", "14_mantener"
T_MOSTRAR = f"labo/nodo/{NODO}/mostrar"    # texto que HA quiere en la pantalla
T_VERSION = f"labo/nodo/{NODO}/version"

LATIDO_S    = 5      # el teclado se da por solo a los 15 s sin nada
ESPERA_S    = 3.0    # cuánto se espera la confirmación de una acción
REPETIR_S   = 0.3    # ritmo de "repetir" mientras se mantiene una tecla
REPETIR_MAX = 40     # tope por si se pierde la línea de "soltada"
PAUSA_S     = 0.03   # entre líneas al teclado: no desbordar su buffer de 64 B

N_TECLAS   = 16
TECLA_ESC  = 0       # es del teclado: muestra el mapa y los datos del equipo
LARGO_ETIQ = 3       # lo que cabe en la caja grande y en el mapa
LARGO_TEXTO = 10     # lo que cabe en la línea inferior

MANTENER = 0x01      # banderas de la línea L, iguales a teclas.h
REPETIR  = 0x02

DEVICE = {"identifiers": [NODO], "name": "MK-16", "manufacturer": "casero",
          "model": "Arduino Uno + HC-06", "sw_version": VERSION}


# ---------------------------------------------------------------- protocolo

def crc8(datos):
    """CRC-8, polinomio 0x07. El mismo que Mapa::crc() en el firmware."""
    crc = 0
    for b in datos:
        crc ^= b
        for _ in range(8):
            crc = ((crc << 1) ^ 0x07) & 0xFF if crc & 0x80 else (crc << 1) & 0xFF
    return crc


def enmarcar(cuerpo):
    """Línea al teclado: cuerpo + '*' + XOR de sus bytes, como NMEA."""
    datos = cuerpo.encode("ascii", "replace")
    x = 0
    for b in datos:
        x ^= b
    return datos + b"*%02X\n" % x


def a_pantalla(texto, largo):
    """Lo que entiende la OLED: ASCII imprimible, sin tildes, recortado."""
    plano = unicodedata.normalize("NFKD", str(texto)).encode("ascii", "ignore").decode()
    return "".join(c for c in plano if " " <= c <= "~")[:largo]


# -------------------------------------------------------------------- mapa

VERBOS = {"luz", "luces", "escena", "pc", "mqtt", "nada"}


@dataclass
class Tecla:
    id: int
    etiqueta: str
    toque: list | None = None      # la acción partida en palabras
    mantener: list | None = None
    repetir: bool = False

    @property
    def banderas(self):
        return (MANTENER if self.mantener else 0) | (REPETIR if self.repetir else 0)


def leer_accion(texto, donde):
    if not texto:
        return None
    partes = str(texto).split()
    if partes[0] not in VERBOS:
        raise ValueError(f"{donde}: acción desconocida '{texto}'")
    if partes[0] == "luz" and (len(partes) < 3 or partes[2] not in
                               ("alternar", "encender", "apagar", "brillo")):
        raise ValueError(f"{donde}: se espera 'luz <slug> alternar|encender|apagar|brillo <±n>'")
    if partes[0] == "luz" and partes[2] == "brillo":
        if len(partes) != 4:
            raise ValueError(f"{donde}: falta el paso del brillo, p. ej. 'brillo +10'")
        int(partes[3])
    if partes[0] in ("escena", "pc") and len(partes) != 2:
        raise ValueError(f"{donde}: se espera '{partes[0]} <nombre>'")
    if partes[0] == "mqtt" and len(partes) < 3:
        raise ValueError(f"{donde}: se espera 'mqtt <topic> <payload>'")
    return partes


def cargar_mapa(ruta):
    """Lee teclado.toml. Lanza ValueError con un mensaje legible si algo no cuadra."""
    with open(ruta, "rb") as f:
        datos = tomllib.load(f)

    teclas = {}
    for clave, d in datos.get("teclas", {}).items():
        donde = f"tecla {clave}"
        try:
            n = int(clave)
        except ValueError:
            raise ValueError(f"{donde}: el número de tecla va de 1 a 15") from None
        if not 1 <= n < N_TECLAS:
            raise ValueError(f"{donde}: el número de tecla va de 1 a 15 (la 0 es la ESC)")
        t = Tecla(n, a_pantalla(d.get("etiqueta", ""), LARGO_ETIQ),
                  leer_accion(d.get("toque"), donde),
                  leer_accion(d.get("mantener"), donde),
                  bool(d.get("repetir", False)))
        if t.repetir and t.mantener:
            raise ValueError(f"{donde}: 'repetir' y 'mantener' no van juntos")
        if t.repetir and not t.toque:
            raise ValueError(f"{donde}: 'repetir' repite el toque, y no hay toque")
        teclas[n] = t

    return {
        "teclas": teclas,
        "luces": datos.get("luces", {}),
        "escenas": datos.get("escenas", {}),
        "pantalla": datos.get("pantalla", {}),
    }


def crc_mapa(teclas):
    """El crc que el teclado compara en cada latido (teclas 1 a 15)."""
    datos = bytearray()
    for n in range(1, N_TECLAS):
        t = teclas.get(n)
        datos.append(t.banderas if t else 0)
        datos += (t.etiqueta if t else "").encode("ascii").ljust(LARGO_ETIQ, b"\0")
    return crc8(datos)


def en_franja(franja, ahora=None):
    """'23:00-07:00' -> True si ahora cae adentro (cruza la medianoche)."""
    try:
        ini, fin = (int(h) * 60 + int(m) for h, m in
                    (p.split(":") for p in franja.split("-")))
    except (ValueError, AttributeError):
        return False
    t = time.localtime(ahora)
    m = t.tm_hour * 60 + t.tm_min
    return ini <= m < fin if ini <= fin else (m >= ini or m < fin)


# -------------------------------------------------------------- la casa

@dataclass
class Luz:
    encendida: bool = False
    online: bool = True       # sin topic avail se asume viva
    json: bool = False        # schema json de HA o "ON"/"OFF" plano
    brillo: int | None = None


def leer_luz(luz, payload):
    if payload.startswith("{"):
        try:
            d = json.loads(payload)
        except ValueError:
            return
        luz.json = True
        luz.encendida = str(d.get("state", "")).upper() == "ON"
        if isinstance(d.get("brightness"), (int, float)):
            luz.brillo = int(d["brightness"])
    else:
        luz.json = False
        luz.encendida = payload.strip().upper() == "ON"


ACK_PC = {"apagar:ok": "PC apaga", "cancelar:ok": "Cancelado", "bloquear:ok": "PC bloq."}
WOL_PC = {"enviado": "PC: WoL", "ya_encendido": "PC ya on",
          "encendido": "PC listo", "sin_aviso": "PC sin av."}


# ------------------------------------------------------------------ puente

class Puente:
    def __init__(self):
        self.cfg = cargar_mapa(MAPA)
        self.mapa_mtime = MAPA.stat().st_mtime
        self.luces = {}           # slug -> Luz
        self.pc_online = None
        self.objetivo = {}        # slug -> (encendida, brillo, instante): lo último pedido
        self.mqtt = None
        self.writer = None        # el teclado, si está enlazado
        self.lock_envio = asyncio.Lock()
        self.activas_enviadas = None
        self.contraste_enviado = None
        self.armadas = set()      # teclas con "mantener" esperando a ver qué pasa
        self.repeticiones = {}    # id -> tarea que repite el toque
        self.esperas = []         # (topic, condición, futuro)
        self.tareas = set()       # acciones en curso (asyncio solo guarda referencias débiles)
        self.usuario = os.environ.get("MQTT_USER")
        self.clave = os.environ.get("MQTT_PASS")

    # ---------- hacia el teclado ----------

    async def enviar(self, *cuerpos):
        w = self.writer
        if not w:
            return
        async with self.lock_envio:
            try:
                for c in cuerpos:
                    w.write(enmarcar(c))
                    await w.drain()
                    await asyncio.sleep(PAUSA_S)
            except OSError as e:
                log.info("no se pudo escribir al teclado: %s", e)
                w.close()

    async def aviso(self, texto):
        await self.enviar("T," + a_pantalla(texto, LARGO_TEXTO))

    def cuerpo_latido(self):
        return "H,%s,%02X,%04X" % (time.strftime("%H:%M"), crc_mapa(self.cfg["teclas"]),
                                   self.activas())

    async def enviar_latido(self):
        self.activas_enviadas = self.activas()
        await self.enviar(self.cuerpo_latido())

    async def enviar_mapa(self):
        teclas = self.cfg["teclas"]
        await self.enviar(*("L,%d,%d,%s" % (n, teclas[n].banderas if n in teclas else 0,
                                            teclas[n].etiqueta if n in teclas else "")
                            for n in range(1, N_TECLAS)))

    def contraste(self):
        p = self.cfg["pantalla"]
        noche = en_franja(p.get("noche", ""))
        return int(p.get("contraste_noche" if noche else "contraste", 8 if noche else 207))

    async def enviar_todo(self):
        self.contraste_enviado = self.contraste()
        await self.enviar("B,%d" % self.contraste_enviado)
        await self.enviar_mapa()
        await self.enviar_latido()

    # ---------- estado ----------

    def activa(self, accion):
        """¿Lo que controla esta acción está encendido? Para el mapa en pantalla."""
        if not accion:
            return False
        if accion[0] == "luz":
            luz = self.luces.get(accion[1])
            return bool(luz and luz.online and luz.encendida)
        # Solo la tecla que lo enciende: si se marcaran también bloquear,
        # cancelar y apagar, el PC encendido pintaría media fila del mapa.
        if accion[:2] == ["escena", "encender_pc"]:
            return bool(self.pc_online)
        return False

    def activas(self):
        m = 0
        for t in self.cfg["teclas"].values():
            if self.activa(t.toque or t.mantener):
                m |= 1 << t.id
        return m

    async def quizas_latido(self):
        """Si cambió qué está encendido, el teclado se entera ya y no al próximo latido."""
        if self.writer and self.activas() != self.activas_enviadas:
            await self.enviar_latido()

    # ---------- MQTT ----------

    async def publicar(self, topic, payload, retain=False):
        if not self.mqtt:
            raise ConnectionError("sin MQTT")
        await self.mqtt.publish(topic, payload, retain=retain)

    async def pedir(self, topic, payload, respuesta, condicion=lambda p: True):
        """Publica una orden y espera su confirmación en el topic respuesta.
        Devuelve el payload que la confirmó, o None si no llegó a tiempo."""
        fut = asyncio.get_running_loop().create_future()
        entrada = (respuesta, condicion, fut)
        self.esperas.append(entrada)     # antes de publicar: la respuesta puede ganarle
        try:
            await self.publicar(topic, payload)
            return await asyncio.wait_for(fut, ESPERA_S)
        except asyncio.TimeoutError:
            return None
        finally:
            self.esperas.remove(entrada)

    async def publicar_discovery(self):
        m = self.mqtt
        await m.publish(f"homeassistant/binary_sensor/{NODO}/enlace/config", json.dumps({
            "name": "Enlace", "unique_id": f"{NODO}_enlace", "state_topic": T_STATUS,
            "payload_on": "online", "payload_off": "offline",
            "device_class": "connectivity", "device": DEVICE}), retain=True)

        teclas = self.cfg["teclas"]
        for n in range(1, N_TECLAS):
            for gesto, tipo in (("toque", "button_short_press"), ("mantener", "button_long_press")):
                topic = f"homeassistant/device_automation/{NODO}/t{n:02d}_{gesto}/config"
                vale = n in teclas and (gesto == "toque" or teclas[n].mantener)
                cfg = {"automation_type": "trigger", "topic": T_TECLA,
                       "payload": f"{n:02d}_{gesto}", "type": tipo,
                       "subtype": f"tecla_{n:02d}", "device": DEVICE} if vale else None
                # payload vacío y retenido = HA borra el disparador
                await m.publish(topic, json.dumps(cfg) if cfg else "", retain=True)

    async def al_mensaje(self, msg):
        topic = msg.topic.value
        payload = msg.payload.decode("utf-8", "replace") if msg.payload else ""

        for t, condicion, fut in list(self.esperas):
            if t == topic and not fut.done() and condicion(payload):
                fut.set_result(payload)

        partes = topic.split("/")
        if topic.startswith("labo/actuador/") and len(partes) == 4:
            luz = self.luces.setdefault(partes[2], Luz())
            if partes[3] == "state":
                leer_luz(luz, payload)
            elif partes[3] == "avail":
                luz.online = payload == "online"
        elif topic == "labo/nodo/pc/estado":
            self.pc_online = payload == "online"
        elif topic == "labo/nodo/pc/wol" and payload in ("encendido", "sin_aviso"):
            await self.aviso(WOL_PC[payload])      # llega minutos después del pedido
        elif topic == T_MOSTRAR and payload:
            await self.aviso(payload)
        elif topic.startswith("labo/alerta/") and not msg.retain:
            await self.al_alerta(payload)
        await self.quizas_latido()

    async def al_alerta(self, payload):
        try:
            d = json.loads(payload)
        except ValueError:
            return
        # "temp 85°C (crítico)" -> "temp 85C": lo de entre paréntesis no entra
        texto = str(d.get("msg", "")).split(" (")[0].replace("°", "")
        if d.get("nivel") in ("alarma", "aviso"):
            await self.enviar("A," + a_pantalla(texto, LARGO_TEXTO))
        else:
            await self.aviso(texto)

    async def tarea_mqtt(self):
        while True:
            try:
                will = aiomqtt.Will(T_STATUS, "offline", retain=True)
                async with aiomqtt.Client(BROKER, identifier="homelab-teclado", will=will,
                                          username=self.usuario, password=self.clave) as m:
                    self.mqtt = m
                    await m.publish(T_STATUS, "online" if self.writer else "offline", retain=True)
                    await m.publish(T_VERSION, VERSION, retain=True)
                    await self.publicar_discovery()
                    for t in ("labo/actuador/+/state", "labo/actuador/+/avail",
                              "labo/nodo/pc/estado", "labo/nodo/pc/ack", "labo/nodo/pc/wol",
                              "labo/alerta/#", T_MOSTRAR):
                        await m.subscribe(t)
                    log.info("MQTT listo en %s (%s)", BROKER,
                             f"usuario {self.usuario}" if self.usuario else
                             "anónimo: las teclas del PC no van a andar")
                    async for msg in m.messages:
                        try:
                            await self.al_mensaje(msg)
                        except Exception:
                            log.exception("mensaje %s", msg.topic)
            except aiomqtt.MqttError as e:
                log.info("MQTT caído (%s), reintento en 5 s", e)
            except Exception:
                log.exception("MQTT")
            finally:
                self.mqtt = None
            await asyncio.sleep(5)

    # ---------- teclas ----------

    async def al_tecla(self, n, presionada):
        if not 0 < n < N_TECLAS:
            raise ValueError(f"tecla {n}")
        t = self.cfg["teclas"].get(n)
        if presionada:
            if t and t.mantener:
                self.armadas.add(n)       # el toque se decide al soltar
            else:
                await self.disparar(n, "toque")
        else:
            tarea = self.repeticiones.pop(n, None)
            if tarea:
                tarea.cancel()
            if n in self.armadas:         # soltada antes de llegar a "mantener"
                self.armadas.discard(n)
                await self.disparar(n, "toque")

    async def al_mantener(self, n):
        t = self.cfg["teclas"].get(n)
        if not t:
            return
        if t.mantener and n in self.armadas:
            self.armadas.discard(n)
            await self.disparar(n, "mantener")
        elif t.repetir and n not in self.repeticiones:
            self.repeticiones[n] = asyncio.create_task(self.repetir(t))

    async def repetir(self, t):
        try:
            for _ in range(REPETIR_MAX):
                await asyncio.sleep(REPETIR_S)
                await self.ejecutar(t.toque)
        finally:
            self.repeticiones.pop(t.id, None)

    async def disparar(self, n, gesto):
        if self.mqtt:
            await self.mqtt.publish(T_TECLA, f"{n:02d}_{gesto}")
        t = self.cfg["teclas"].get(n)
        accion = (t.toque if gesto == "toque" else t.mantener) if t else None
        if accion:
            # en una tarea aparte: esperar la confirmación no frena las teclas
            tarea = asyncio.create_task(self.ejecutar(accion))
            self.tareas.add(tarea)
            tarea.add_done_callback(self.tareas.discard)
        elif t and gesto == "toque" and t.mantener:
            await self.aviso("Mantenla")  # un toque a una tecla que pide mantener

    async def ejecutar(self, accion):
        try:
            verbo = accion[0]
            if verbo == "luz":
                await self.accion_luz(accion[1], accion[2], accion[3:])
            elif verbo == "luces":
                await self.apagar_luces()
            elif verbo == "escena":
                await self.accion_escena(accion[1])
            elif verbo == "pc":
                await self.accion_pc(accion[1])
            elif verbo == "mqtt":
                await self.publicar(accion[1], " ".join(accion[2:]))
        except ConnectionError:
            await self.aviso("Sin MQTT")
        except Exception:
            log.exception("acción %s", " ".join(accion))
            await self.aviso("Error")

    # ---------- acciones ----------

    def nombre_luz(self, slug):
        return self.cfg["luces"].get(slug, slug)

    def pedido(self, slug):
        """Lo último que se le pidió a la luz, si es reciente; si no, su estado.
        Así dos toques rápidos alternan dos veces aunque el puente todavía no
        haya confirmado el primero."""
        luz = self.luces[slug]
        o = self.objetivo.get(slug)
        if o and time.monotonic() - o[2] < ESPERA_S:
            return o[0], o[1]
        return luz.encendida, (luz.brillo or 255)

    async def accion_luz(self, slug, que, arg):
        nombre = self.nombre_luz(slug)
        luz = self.luces.get(slug)
        if luz is None:
            await self.aviso(f"{nombre} ?")       # su puente nunca publicó nada
            return
        if not luz.online:
            await self.aviso(f"{nombre} n/d")     # la tira, con el monitor apagado
            return

        encendida, brillo = self.pedido(slug)
        if que == "brillo":
            if not luz.json:
                await self.aviso("Sin brillo")
                return
            base = brillo if encendida else 0
            if base == 0 and int(arg[0]) < 0:
                await self.aviso(f"{nombre} OFF")
                return
            brillo = max(1, min(255, base + round(int(arg[0]) * 255 / 100)))
            self.objetivo[slug] = (True, brillo, time.monotonic())
            await self.publicar(f"labo/actuador/{slug}/set",
                                json.dumps({"state": "ON", "brightness": brillo}))
            await self.aviso(f"{nombre} {round(brillo * 100 / 255)}%")
            return

        nueva = (not encendida) if que == "alternar" else (que == "encender")
        self.objetivo[slug] = (nueva, brillo, time.monotonic())
        estado = "ON" if nueva else "OFF"
        payload = json.dumps({"state": estado}) if luz.json else estado

        def confirma(p, nueva=nueva):
            prueba = Luz()
            leer_luz(prueba, p)
            return prueba.encendida == nueva

        r = await self.pedir(f"labo/actuador/{slug}/set", payload,
                             f"labo/actuador/{slug}/state", confirma)
        await self.aviso(f"{nombre} {estado}" if r else f"{nombre} ?")

    async def apagar_luces(self):
        """Las luces de [luces] a la vez, directo a los puentes: anda con HA caído."""
        n = 0
        for slug in self.cfg["luces"] or list(self.luces):
            luz = self.luces.get(slug)
            if luz and luz.online and self.pedido(slug)[0]:
                self.objetivo[slug] = (False, self.pedido(slug)[1], time.monotonic())
                await self.publicar(f"labo/actuador/{slug}/set",
                                    json.dumps({"state": "OFF"}) if luz.json else "OFF")
                n += 1
        await self.aviso(f"{n} apagada{'s' if n > 1 else ''}" if n else "Ya apagado")

    async def accion_escena(self, nombre):
        if nombre == "encender_pc":
            r = await self.pedir("labo/escena/set", nombre, "labo/nodo/pc/wol",
                                 lambda p: p in ("enviado", "ya_encendido"))
            await self.aviso(WOL_PC[r] if r else "HA no resp")
            return
        await self.publicar("labo/escena/set", nombre)
        await self.aviso(self.cfg["escenas"].get(nombre, nombre))

    async def accion_pc(self, orden):
        if not self.usuario:
            await self.aviso("Sin clave")     # el ACL no deja a los anónimos
            return
        if self.pc_online is False:
            await self.aviso("PC apagado")
            return
        r = await self.pedir("labo/nodo/pc/cmd", orden, "labo/nodo/pc/ack",
                             lambda p: p.startswith(orden + ":"))
        await self.aviso(ACK_PC.get(r, "PC error") if r else "PC no resp")

    # ---------- enlace Bluetooth ----------

    async def conectar(self):
        sock = socket.socket(socket.AF_BLUETOOTH, socket.SOCK_STREAM, socket.BTPROTO_RFCOMM)
        sock.settimeout(20)
        try:
            await asyncio.to_thread(sock.connect, (MAC, CANAL))
        except BaseException:
            sock.close()
            raise
        sock.setblocking(False)
        return await asyncio.open_connection(sock=sock)

    async def al_linea(self, linea):
        campos = linea.split(",")
        if campos[0] == "K" and len(campos) >= 3:
            await self.al_tecla(int(campos[1]), campos[2] == "1")
        elif campos[0] == "M" and len(campos) >= 2:
            await self.al_mantener(int(campos[1]))
        elif campos[0] == "I":
            log.info("el teclado arrancó: %s", linea)
            await self.enviar_todo()
        elif campos[0] == "?":
            log.info("el teclado pidió el mapa")
            await self.enviar_mapa()
            await self.enviar_latido()

    async def tarea_teclado(self):
        espera = 5
        ultimo_error = None
        while True:
            try:
                reader, writer = await self.conectar()
            except OSError as e:
                # Apagado, fuera de alcance o sin emparejar. Se avisa una vez
                # por motivo, no cada 30 s mientras el teclado este apagado.
                if str(e) != ultimo_error:
                    log.info("sin teclado: %s", e)
                    ultimo_error = str(e)
                await asyncio.sleep(espera)
                espera = min(espera * 2, 30)       # apagado mucho rato: no insistir
                continue

            log.info("teclado enlazado (%s)", MAC)
            espera = 5
            ultimo_error = None
            self.writer = writer
            try:
                if self.mqtt:
                    await self.mqtt.publish(T_STATUS, "online", retain=True)
                await self.enviar_todo()
                while True:
                    crudo = await reader.readline()
                    if not crudo:
                        break
                    linea = crudo.decode("ascii", "replace").strip()
                    if linea:
                        try:
                            await self.al_linea(linea)
                        except ValueError:
                            log.info("línea rara del teclado: %r", linea)
            except (OSError, ValueError) as e:
                log.info("enlace caído: %s", e)
            finally:
                self.writer = None
                for tarea in self.repeticiones.values():
                    tarea.cancel()
                self.armadas.clear()
                writer.close()
                if self.mqtt:
                    await self.mqtt.publish(T_STATUS, "offline", retain=True)
                log.info("teclado desenlazado")
            await asyncio.sleep(2)

    # ---------- latido ----------

    async def recargar_mapa(self):
        try:
            mtime = MAPA.stat().st_mtime
            if mtime == self.mapa_mtime:
                return
            self.mapa_mtime = mtime
            self.cfg = cargar_mapa(MAPA)
        except (OSError, ValueError, tomllib.TOMLDecodeError) as e:
            log.info("teclado.toml con errores, sigo con el mapa anterior: %s", e)
            return
        log.info("mapa recargado (crc %02X)", crc_mapa(self.cfg["teclas"]))
        await self.enviar_mapa()
        if self.mqtt:
            await self.publicar_discovery()

    async def tarea_latido(self):
        while True:
            await asyncio.sleep(LATIDO_S)
            await self.recargar_mapa()
            if not self.writer:
                continue
            if self.contraste() != self.contraste_enviado:
                self.contraste_enviado = self.contraste()
                await self.enviar("B,%d" % self.contraste_enviado)
            await self.enviar_latido()


async def main():
    puente = Puente()
    log.info("puente del MK-16: HC-06 %s canal %d, mapa %s (crc %02X)",
             MAC, CANAL, MAPA, crc_mapa(puente.cfg["teclas"]))
    await asyncio.gather(puente.tarea_mqtt(), puente.tarea_teclado(), puente.tarea_latido())


if __name__ == "__main__":
    asyncio.run(main())
