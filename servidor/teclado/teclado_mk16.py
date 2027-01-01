#!/usr/bin/env python3
"""
teclado_mk16.py — puente Bluetooth <-> MQTT del teclado MK-16.

El MK-16 (Arduino Uno + HC-06, firmware en el repo teclado-mk16) vive en la
misma pieza que el servidor, así que le habla DIRECTO al Mac mini: por el
cable USB si está enchufado (115200, sin líneas perdidas), y si no, por
Bluetooth clásico: RFCOMM, el "puerto serie" del HC-06. Sin PC de por medio y
sin WiFi. Con el cable, el teclado calla su Bluetooth.

  Teclado -> servidor  K,<id>,<1|0>,<etiqueta>   tecla presionada / soltada
                       M,<id>                    tecla mantenida
                       F,<id>                    ESC + tecla mantenidas (F,00: ESC sola)
                       X,<S|N|Y>,<dir>,<cmd>[,<bits>]  código infrarrojo recibido
                                                 (Y = Sony, con sus 12/15/20 bits)
                       I,<nombre>,<versión>,<crc>  al arrancar
                       S,<pulsaciones>,<errores> estadísticas, cada minuto
                       ?                         pide el mapa de nuevo
  Servidor -> teclado  (cada línea termina en *<XOR en hex>)
                       H,<HH:MM>,<crc>,<activas>,<duerme>
                                                 latido cada 5 s; duerme = 1 con la
                                                 tele apagada o de noche (la mascota)
                       L,<id>,<banderas>,<etiq>  una tecla del mapa
                       T,<texto> / A,<texto>     aviso breve / alerta
                       B,<contraste>             brillo de la pantalla
                       N,<nombre>                modo de teclas, en la barra
                       C,<segundos>,<texto>      cuenta regresiva
                       P,                        "estás ahí?": contesta con S
                       R,<S|N|Y>,<dir>,<cmd>,<rep>[,<bits>]  emitir un código infrarrojo
                       J,<juego>                 abrir un juego (hoy, "snake")
                       V,L                       se prendió una luz (la mascota se agita)

Qué hace con eso:
  - Traduce cada tecla a una acción según teclado.toml: luces directo a sus
    puentes (como el HomeDeck: andan aunque HA esté caído), escenas por
    labo/escena/set y órdenes al PC por labo/nodo/pc/cmd, multimedia incluida.
  - Modos: el mapa cambia entero (Casa, Media...) con un toque a ESC. El modo
    vive acá, no en el teclado, y HA lo ve y lo cambia como un selector.
  - Combinaciones: ESC + otra tecla, mantenidas medio segundo, y ESC sola
    (la 0). Qué hace cada una lo dice [combos] en teclado.toml, en todos los
    modos; un modo puede sumar o pisar las suyas ([modos.Media.combos]).
  - Juegos: el teclado trae un snake. Lo abre una combinación ("juego
    snake"); se juega y se sale en el teclado, sin pasar por acá.
  - La mascota de la pantalla reacciona a la casa: se agita cuando se prende
    una luz y duerme con la tele apagada o de noche. Las alertas la asustan
    solas, en el propio teclado.
  - Le devuelve al teclado el resultado REAL de cada acción ("Pieza ON" recién
    cuando el puente de la luz confirma), qué teclas tienen su luz encendida,
    la hora, las alertas del bus y la cuenta del apagado del PC, la pida quien
    la pida. Mientras esa cuenta corre, la tecla de apagar pasa a cancelar.
  - Publica cada tecla como disparador de Home Assistant (MQTT Discovery), y
    las pulsaciones y errores del teclado como sensores.
  - Infrarrojo: el teclado emite los códigos de [ir] (los dos monitores: una
    Samsung y una Sony) y avisa los que recibe, con su nombre si lo tienen.
    HA también puede emitir por labo/nodo/mk16/ir/enviar.
  - Las teles ([teles] en teclado.toml) con estado: no avisan si están
    prendidas. El puente recuerda el último hecho: lo que pidió, lo que oyó
    del control remoto y, si tiene, los cambios de una tira LED que cuelga de
    su USB. HA ve cada una como un switch y cuatro botones (power, volumen y
    fuente): el teclado es el puente infrarrojo de HA.
  - Las pantallas se apagan solas 2 s después que el PC: eran lo único que
    quedaba prendido, hasta que su propio ahorro las apagaba a los 15 minutos.
    Y se prenden cuando el PC aparece, lo haya prendido quien lo haya
    prendido (el HomeDeck, el teclado, HA o su propio botón), si el
    switch HDMI está en ellas: el agente del PC dice qué pantallas ve.
  - Prender el PC desde el teclado deja, como el HomeDeck, el permiso firmado
    que pc/guardia.py pide para dejar la sesión abierta: entra al escritorio
    sin el PIN.
  - Recarga teclado.toml solo al guardarlo: cambiar una tecla no pide
    reiniciar nada ni reflashear el teclado.

Corre con el venv:  /home/macmini/venv/bin/python teclado_mk16.py
                    (servicio homelab-teclado)
"""
import asyncio
import glob
import hashlib
import hmac
import json
import logging
import os
import socket
import time
import tomllib
import unicodedata
from dataclasses import dataclass, replace
from pathlib import Path

import aiomqtt

try:
    import serial_asyncio      # pyserial-asyncio: el cable USB al Mac mini
except ImportError:            # sin la librería, solo Bluetooth
    serial_asyncio = None

logging.basicConfig(level=logging.INFO, format="%(asctime)s %(message)s")
log = logging.getLogger("teclado")

MAC     = os.environ.get("MK16_MAC", "98:D3:32:70:C8:BE")   # el HC-06
CANAL   = int(os.environ.get("MK16_CANAL", "1"))           # canal RFCOMM del SPP
BROKER  = os.environ.get("BROKER", "127.0.0.1")
MAPA    = Path(os.environ.get("MK16_MAPA", Path(__file__).resolve().with_name("teclado.toml")))
USB     = os.environ.get("MK16_USB", "")   # vacío: el CH340 de /dev/serial/by-id, si está
PERMISO = Path(os.environ.get("MK16_PERMISO", Path(__file__).resolve().with_name("permiso-pc.key")))
VERSION = "2027-01-01"

NODO        = "mk16"
T_STATUS    = f"labo/nodo/{NODO}/status"     # online = teclado enlazado
T_TECLA     = f"labo/nodo/{NODO}/tecla"      # "05_toque", "14_mantener"
T_MOSTRAR   = f"labo/nodo/{NODO}/mostrar"    # texto que HA quiere en la pantalla
T_VERSION   = f"labo/nodo/{NODO}/version"
T_MODO      = f"labo/nodo/{NODO}/modo"       # modo actual, retenido: sobrevive reinicios
T_MODO_SET  = f"labo/nodo/{NODO}/modo/set"   # lo cambia HA
T_SENSOR    = f"labo/sensor/{NODO}"          # /pulsaciones, /errores
T_SOL       = "labo/estado/sol"              # "arriba" / "abajo", lo publica HA
T_IR_ENVIAR = f"labo/nodo/{NODO}/ir/enviar"  # nombre de [ir] o "samsung 0707 02"
T_IR_RECIB  = f"labo/nodo/{NODO}/ir/recibido"  # JSON con lo que llegó al receptor
T_TELE      = f"labo/nodo/{NODO}/tele"       # /<tele>: ON / OFF / desconocido, retenido
T_PERMISO   = "labo/nodo/pc/permiso"         # el permiso firmado que lee pc/guardia.py
T_PANTALLAS = "labo/nodo/pc/pantallas"       # EDID de los monitores que ve el PC: "GSM5C1A,SAM0AD2"
T_IMAGEN    = "labo/nodo/pc/imagen"          # ON si Windows manda imagen, OFF si la apagó por inactividad
T_BLOQUEADO = "labo/nodo/pc/bloqueado"       # ON si la sesión del PC está bloqueada
T_DESBLOQUEAR = "labo/nodo/pc/desbloquear"   # pedido firmado para desbloquearla
                                             # /<tele>/set: ORDENES_TELE, lo manda HA

LATIDO_S    = 5      # el teclado se da por solo a los 15 s sin nada
PING_S      = 75     # sin oír al teclado, se le pregunta si está ahí
MUDO_S      = 150    # sin oírlo, se corta y se reconecta (manda S cada 60 s)
CUENTA_S    = 30     # cada cuánto se le recuerda la cuenta regresiva
ESPERA_S    = 3.0    # cuánto se espera la confirmación de una acción
REPETIR_S   = 0.3    # ritmo de "repetir" mientras se mantiene una tecla
REPETIR_MAX = 40     # tope por si se pierde la línea de "soltada"
PAUSA_S     = 0.03   # entre líneas al teclado: no desbordar su buffer de 64 B
TRAMA_IR_S  = 0.11   # lo que dura una trama Samsung/NEC con su pausa: el
                     # puente no le habla al teclado mientras emite
TELE_S      = 30     # al prender con la tira caída, cuánto se espera que vuelva
APAGAR_TELE_S = 60   # al apagar con la tira arriba, cuánto se espera que se caiga
INTENTOS_TELE = 3    # con código discreto, cuántas veces se emite si la tira no cambia
CUIDAR_S    = 2      # cada cuánto se mira si falta prender una tele con el PC en uso
REINTENTO_TELE_S = 300   # tras una tanda sin que vuelva la tira, cuánto se espera para otra
BAUDIOS_USB = 115200
RESET_USB_S = 2.5    # abrir el puerto reinicia el Uno: bootloader y presentación
GRACIA_PC_S = 20     # la del "apagar" a secas en pc_agente.py
AGENTE_MINIMO = "2026-10-09"   # el agente del PC que entiende todas las teclas de Media

N_TECLAS    = 16
BRILLO_MIN  = 1      # %: lo más bajo con la luz prendida. Bajar desde ahí la apaga
TECLA_ESC   = 0      # es del teclado: muestra el mapa y los datos del equipo
LARGO_ETIQ  = 3      # lo que cabe en la caja grande y en el mapa
LARGO_TEXTO = 10     # lo que cabe en la línea inferior
LARGO_MODO  = 8      # lo que cabe en la barra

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

VERBOS = {"luz", "luces", "escena", "pc", "modo", "ir", "tele", "juego", "mqtt", "nada"}
JUEGOS = {"snake"}                             # los que trae el firmware
# Los que trae el firmware: nombre en teclado.toml -> (letra en las líneas X y
# R, bits). Los bits solo cuentan en Sony, que tiene tramas de 12, 15 y 20.
PROTOCOLOS_IR = {"samsung": ("S", 0), "nec": ("N", 0),
                 "sony": ("Y", 12), "sony15": ("Y", 15), "sony20": ("Y", 20)}
QUE_TELE = ("encender", "apagar", "alternar", "subir", "bajar", "fuente")
ORDENES_TELE = {"ON": "encender", "OFF": "apagar", "ALTERNAR": "alternar",
                "SUBIR": "subir", "BAJAR": "bajar", "FUENTE": "fuente"}
AVISO_TELE = {"subir": "V+", "bajar": "V-", "fuente": "FTE"}
BOTONES_TELE = (("alternar", "power", "mdi:power"),
                ("subir", "subir volumen", "mdi:volume-plus"),
                ("bajar", "bajar volumen", "mdi:volume-minus"),
                ("fuente", "fuente", "mdi:video-input-hdmi"))


@dataclass(frozen=True)
class Tecla:
    id: int
    etiqueta: str
    toque: tuple | None = None      # la acción partida en palabras
    mantener: tuple | None = None
    repetir: bool = False
    apagando: "Tecla | None" = None  # en qué se convierte durante el apagado del PC

    @property
    def banderas(self):
        return (MANTENER if self.mantener else 0) | (REPETIR if self.repetir else 0)


def leer_accion(texto, donde):
    """'luz led alternar' -> ('luz', 'led', 'alternar'). Una lista de acciones
    (["escena encender_pc", "tele encender"]) se hace todas a la vez:
    ('varias', acción, acción...)."""
    if not texto:
        return None
    if isinstance(texto, list):
        return ("varias",) + tuple(leer_accion(t, donde) for t in texto if t)
    partes = tuple(str(texto).split())
    if partes[0] not in VERBOS:
        raise ValueError(f"{donde}: acción desconocida '{texto}'")
    if partes[0] == "luz" and (len(partes) < 3 or partes[2] not in
                               ("alternar", "encender", "apagar", "brillo")):
        raise ValueError(f"{donde}: se espera 'luz <slug> alternar|encender|apagar|brillo <±n>'")
    if partes[0] == "luz" and partes[2] == "brillo":
        if len(partes) != 4:
            raise ValueError(f"{donde}: falta el paso del brillo, p. ej. 'brillo +10' o 'brillo =50'")
        if partes[3].startswith("="):
            if not 1 <= int(partes[3][1:]) <= 100:
                raise ValueError(f"{donde}: 'brillo =N' va de =1 a =100 (en %)")
        else:
            int(partes[3])
    elif partes[0] == "luz" and len(partes) > 3:
        if (partes[2] == "apagar" or len(partes) != 4 or not partes[3].startswith("=")
                or not 1 <= int(partes[3][1:]) <= 100):
            raise ValueError(f"{donde}: después de alternar o encender solo va =N, "
                             "de =1 a =100 (en %)")
    if partes[0] == "tele" and (len(partes) != 3 or partes[2] not in QUE_TELE):
        raise ValueError(f"{donde}: se espera 'tele <nombre> {'|'.join(QUE_TELE)}'")
    if partes[0] in ("escena", "pc", "modo", "ir", "juego") and len(partes) != 2:
        raise ValueError(f"{donde}: se espera '{partes[0]} <nombre>'")
    if partes[0] == "juego" and partes[1] not in JUEGOS:
        raise ValueError(f"{donde}: el teclado no trae el juego '{partes[1]}' "
                         f"(trae: {', '.join(sorted(JUEGOS))})")
    if partes[0] == "luces" and (len(partes) < 2 or partes[1] not in
                                 ("alternar", "encender", "apagar")):
        raise ValueError(f"{donde}: se espera 'luces apagar|encender|alternar [slug...]'")
    if partes[0] == "mqtt" and len(partes) < 3:
        raise ValueError(f"{donde}: se espera 'mqtt <topic> <payload>'")
    return partes


def leer_tecla(n, d, donde, anidada=False):
    t = Tecla(n, a_pantalla(d.get("etiqueta", ""), LARGO_ETIQ),
              leer_accion(d.get("toque"), donde),
              leer_accion(d.get("mantener"), donde),
              bool(d.get("repetir", False)))
    if t.repetir and t.mantener:
        raise ValueError(f"{donde}: 'repetir' y 'mantener' no van juntos")
    if t.repetir and not t.toque:
        raise ValueError(f"{donde}: 'repetir' repite el toque, y no hay toque")
    if "apagando" in d:
        if anidada:
            raise ValueError(f"{donde}: 'apagando' no va dentro de 'apagando'")
        t = replace(t, apagando=leer_tecla(n, d["apagando"], f"{donde}.apagando", True))
    return t


def leer_teclas(tabla, donde):
    teclas = {}
    for clave, d in tabla.items():
        lugar = f"{donde}tecla {clave}"
        try:
            n = int(clave)
        except ValueError:
            raise ValueError(f"{lugar}: el número de tecla va de 1 a 15") from None
        if not 1 <= n < N_TECLAS:
            raise ValueError(f"{lugar}: el número de tecla va de 1 a 15 (la 0 es la ESC)")
        teclas[n] = leer_tecla(n, d, lugar)
    return teclas


def leer_combos(tabla, donde):
    combos = {}
    for clave, texto in tabla.items():
        try:
            n = int(clave)
        except ValueError:
            n = 0
        if not 0 <= n < N_TECLAS:
            raise ValueError(f"{donde}combo {clave}: va de 0 (ESC sola) a 15")
        combos[n] = leer_accion(texto, f"{donde}{'ESC sola' if n == 0 else f'combo ESC + {n}'}")
    return combos


def escalon(pct, paso):
    """El % que sigue a `pct` en la escala fija de `paso` (con 10: 0, 1, 10,
    20 ... 100), igual de ida que de vuelta. 0 es apagada. Desde un % que no es
    de la escala (5, 37) se va al escalón más cercano en esa dirección."""
    n = abs(paso)
    if paso > 0:
        return BRILLO_MIN if pct <= 0 else min(100, (pct // n + 1) * n)
    if pct <= BRILLO_MIN:
        return 0
    return max(BRILLO_MIN, (pct - 1) // n * n)


def leer_luces(datos):
    """[luces]: slug -> nombre, o slug -> { nombre, topic } para una luz que no
    cuelga de labo/actuador/ (un nodo propio: labo/nodo/<id>, con /set, /state y
    /status). Con todas = false la luz no entra en "luces apagar" ni
    en "luces alternar" sin lista.
    Devuelve los nombres, la base de topic de cada una y las de "todas"."""
    nombres, topics, sueltas = {}, {}, set()
    for slug, v in datos.items():
        if isinstance(v, str):
            nombres[slug] = v
            continue
        if not isinstance(v, dict) or not isinstance(v.get("topic"), str) \
                or not v["topic"].strip("/") or "+" in v["topic"] or "#" in v["topic"]:
            raise ValueError(f"luces {slug}: va \"Nombre\" o {{ nombre = \"...\", "
                             "topic = \"labo/nodo/<id>\" }")
        nombres[slug] = str(v.get("nombre", slug))
        topics[slug] = v["topic"].strip("/")
        if v.get("todas", True) is False:
            sueltas.add(slug)
    return {"luces": nombres, "topics_luz": topics,
            "luces_todas": [s for s in nombres if s not in sueltas]}


def cargar_mapa(ruta):
    """Lee teclado.toml. Lanza ValueError con un mensaje legible si algo no cuadra."""
    with open(ruta, "rb") as f:
        datos = tomllib.load(f)

    base = a_pantalla(datos.get("modo_base", "Casa"), LARGO_MODO) or "Casa"
    modos = {base: {}}
    heredan = {base: True}
    combos_modo = {}
    for nombre, d in datos.get("modos", {}).items():
        corto = a_pantalla(nombre, LARGO_MODO)
        if not corto or corto in modos:
            raise ValueError(f"modo '{nombre}': nombre vacío o repetido (hasta 8 letras)")
        modos[corto] = leer_teclas(d.get("teclas", {}), f"modo {corto}, ")
        heredan[corto] = bool(d.get("heredar", True))
        combos_modo[corto] = leer_combos(d.get("combos", {}), f"modo {corto}, ")

    combos = leer_combos(datos.get("combos", {}), "")

    ir = {nombre: leer_codigo_ir(texto, f"ir {nombre}")
          for nombre, texto in datos.get("ir", {}).items()}

    if "tele" in datos:
        raise ValueError("[tele] ahora es [teles.<nombre>], una por tele (ver teclado.toml)")
    teles = {slug: leer_tele(slug, d, ir) for slug, d in datos.get("teles", {}).items()}

    cfg = {
        "ir": ir,
        "teles": teles,
        "teclas": leer_teclas(datos.get("teclas", {}), ""),
        "combos": combos,                 # ESC + tecla, en todos los modos...
        "combos_modo": combos_modo,       # ... salvo las que un modo suma o pisa
        "modos": modos,                   # el primero es el base, sin cambios
        "heredan": heredan,               # False: las teclas que el modo no nombra, libres
        **leer_luces(datos.get("luces", {})),
        "escenas": datos.get("escenas", {}),
        "pantalla": datos.get("pantalla", {}),
    }
    acciones = [(f"tecla {t.id}", a) for teclas in [cfg["teclas"], *modos.values()]
                for t in teclas.values() for a in (t.toque, t.mantener)]
    acciones += [(f"combo ESC + {n}", a) for c in [combos, *combos_modo.values()]
                 for n, a in c.items()]
    acciones += [(donde, sub) for donde, a in acciones if a and a[0] == "varias" for sub in a[1:]]
    for donde, accion in acciones:
        if accion and accion[0] == "luces":
            for slug in accion[2:]:
                if slug not in cfg["luces"]:
                    raise ValueError(f"{donde}: no hay una luz '{slug}' en [luces]")
        if accion and accion[0] == "ir" and accion[1] not in ir:
            raise ValueError(f"{donde}: no hay un código '{accion[1]}' en [ir]")
        if accion and accion[0] == "tele":
            if accion[1] not in teles:
                raise ValueError(f"{donde}: no hay una tele '{accion[1]}' en [teles]")
            if accion[2] in ("encender", "apagar") and "encender" not in teles[accion[1]]:
                raise ValueError(f"{donde}: la tele '{accion[1]}' no sabe si está prendida "
                                 "(sin testigo ni códigos discretos): usar 'alternar'")
            if accion[2] not in teles[accion[1]]:
                raise ValueError(f"{donde}: la tele '{accion[1]}' no tiene código para '{accion[2]}'")
        if accion and accion[0] == "modo" and accion[1] not in ("siguiente", "alternar", "volver") \
                and accion[1] not in modos:
            raise ValueError(f"{donde}: no hay un modo '{accion[1]}'")
    return cfg


def leer_tele(slug, d, ir):
    """[teles.<slug>]: los nombres de [ir] de cada orden. Prender y apagar, si
    no se dicen, son el botón que alterna."""
    donde = f"tele {slug}"
    if not slug.replace("_", "").isalnum() or not slug.isascii() or slug != slug.lower():
        raise ValueError(f"{donde}: el nombre va en minúsculas, sin espacios ni tildes")
    if "alternar" not in d:
        raise ValueError(f"{donde}: falta 'alternar', el código del botón power")
    nombre = str(d.get("nombre", slug))
    tele = {"nombre": nombre,
            "corto": a_pantalla(d.get("corto", nombre), 5),
            "alternar": d["alternar"],
            "encender": d.get("encender", d["alternar"]),
            "apagar": d.get("apagar", d["alternar"]),
            "testigo": d.get("testigo"),
            "apagar_tras_pc": float(d.get("apagar_tras_pc", 0)),
            "prender_con_pc": bool(d.get("prender_con_pc", False)),
            "edid": str(d.get("edid", "")).strip().upper() or None}
    tele.update({que: d[que] for que in ("subir", "bajar", "fuente") if que in d})
    for que in QUE_TELE:
        if que in tele and tele[que] not in ir:
            raise ValueError(f"{donde}, {que}: no hay un código '{tele[que]}' en [ir]")
    # Sin testigo y sin códigos discretos no hay cómo saber si está prendida, y
    # prender o apagar con el botón que alterna serían a ciegas: a una tele
    # prendida, "prender" la apaga. Esa tele queda sin estado: power, volumen y
    # fuente, y nada automático.
    if not tele["testigo"] and tele["encender"] == tele["apagar"] == tele["alternar"]:
        if tele["apagar_tras_pc"] > 0 or tele["prender_con_pc"]:
            raise ValueError(f"{donde}: apagar_tras_pc y prender_con_pc necesitan saber si "
                             "está prendida (un testigo, o códigos discretos de prender y apagar)")
        del tele["encender"], tele["apagar"]
    return tele


def leer_codigo_ir(texto, donde):
    """"samsung 0707 02 [repeticiones]" -> ("S", 0x0707, 0x02, 0, 0).
    "sony 0001 15 2" -> ("Y", 0x0001, 0x15, 2, 12)."""
    partes = str(texto).split()
    try:
        letra, bits = PROTOCOLOS_IR[partes[0].lower()]
        direccion, comando = int(partes[1], 16), int(partes[2], 16)
        repeticiones = int(partes[3]) if len(partes) > 3 else 0
    except (KeyError, IndexError, ValueError):
        raise ValueError(f"{donde}: se espera '<{'|'.join(PROTOCOLOS_IR)}> <dirección hex> "
                         f"<comando hex> [repeticiones]', no '{texto}'") from None
    if not (0 <= direccion <= 0xFFFF and 0 <= comando <= 0xFFFF and 0 <= repeticiones <= 5):
        raise ValueError(f"{donde}: dirección o comando fuera de rango, o más de 5 repeticiones")
    return letra, direccion, comando, repeticiones, bits


def firmar(clave, accion, ts):
    """"<epoch>:<hmac-sha256 hex de 'pc:<accion>:<epoch>'>", con la clave tal
    como está en el archivo (sus 64 caracteres hex, no los bytes que
    representan): igual que el HomeDeck (ha_service.c), pc/guardia.py (entrar)
    y pc_agente.py (desbloquear). El texto cambia por acción, así un permiso de
    entrada no sirve para desbloquear."""
    firma = hmac.new(clave.encode(), f"pc:{accion}:{ts}".encode(), hashlib.sha256).hexdigest()
    return f"{ts}:{firma}"


def nombre_protocolo(letra, bits):
    for nombre, (l, b) in PROTOCOLOS_IR.items():
        if l == letra and (l != "Y" or b == bits):
            return nombre
    return letra


def puerto_usb():
    """El teclado por cable, si está enchufado al Mac mini. MK16_USB fija la
    ruta; si no, el primer CH340 (el chip USB de este Uno) de /dev/serial/by-id."""
    if serial_asyncio is None:
        return None
    if USB:
        return USB if os.path.exists(USB) else None
    return next(iter(sorted(glob.glob("/dev/serial/by-id/usb-1a86_*"))), None)


def direccion_canonica(letra, direccion):
    """Una dirección Samsung con sus dos bytes iguales (07 07) se puede escribir
    0007 o 0707 y es la misma señal: IRremote la muestra corta al recibir y la
    duplica al emitir. Para comparar códigos, siempre la larga."""
    if letra == "S" and direccion < 0x100:
        return (direccion << 8) | direccion
    return direccion


def crc_mapa(teclas):
    """El crc que el teclado compara en cada latido (teclas 1 a 15)."""
    datos = bytearray()
    for n in range(1, N_TECLAS):
        t = teclas.get(n)
        datos.append(t.banderas if t else 0)
        datos += (t.etiqueta if t else "").encode("ascii").ljust(LARGO_ETIQ, b"\0")
    return crc8(datos)


def describir(accion):
    """Para el log: ('luz', 'led', 'alternar') -> 'luz led alternar'."""
    if accion[0] == "varias":
        return " + ".join(describir(a) for a in accion[1:])
    return " ".join(accion)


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


ACK_PC = {"apagar:ok": "PC apaga", "cancelar:ok": "Cancelado", "bloquear:ok": "PC bloq.",
          "volumen+:ok": "Vol +", "volumen-:ok": "Vol -", "silencio:ok": "Silencio",
          "play:ok": "Play/Pausa", "siguiente:ok": "Siguiente", "anterior:ok": "Anterior",
          "arriba:ok": "Arriba", "abajo:ok": "Abajo", "izquierda:ok": "Izquierda",
          "derecha:ok": "Derecha", "pantalla:ok": "Pantalla", "subtitulos:ok": "Subtitulos"}
WOL_PC = {"enviado": "PC: WoL", "ya_encendido": "PC ya on",
          "encendido": "PC listo", "sin_aviso": "PC sin av."}


# ------------------------------------------------------------------ puente

class Puente:
    def __init__(self):
        self.cfg = cargar_mapa(MAPA)
        self.mapa_mtime = MAPA.stat().st_mtime
        self.modo = self.nombres_modos()[0]
        self.modo_restaurado = False   # el modo retenido se lee una sola vez
        self.ultimo_extra = None       # el último modo que no es el base (ni de pasada)
        self.modo_previo = None        # adónde vuelve "modo volver"
        self.via = None                # "USB" o "Bluetooth" mientras está enlazado
        self.t_oido = None             # monotonic de la última línea del teclado
        self.t_enlace = 0.0            # monotonic de la conexión RFCOMM actual
        self.mudo = False              # ya se avisó en el log que no contesta
        self.fin_apagado = None        # monotonic en que termina la cuenta del PC
        self.gracia_pedida = None      # (segundos, instante) del último "apagar"
        self.teclas = self.mapa_efectivo()
        self.luces = {}           # slug -> Luz
        self.pc_online = None
        self.pc_bloqueado = None  # True/False/None: la sesión del PC
        self.pc_imagen = None     # True/False/None: si Windows le manda imagen a las pantallas
        self.pantallas_pc = None  # set de EDID que ve el PC, None si no se sabe
        self.t_pantallas = 0.0    # monotonic del último aviso de pantallas
        self.sol = None           # "arriba" / "abajo"; None si HA no lo publicó
        self.objetivo = {}        # slug -> (encendida, brillo, instante): lo último pedido
        self.suscritas = set()    # bases de topic de luces ya suscritas (ver topic_luz)
        self.mqtt = None
        self.writer = None        # el teclado, si está enlazado
        self.lock_envio = asyncio.Lock()
        self.activas_enviadas = None
        self.duerme_enviado = None
        self.contraste_enviado = None
        self.armadas = set()      # teclas con "mantener" esperando a ver qué pasa
        self.en_curso = {}        # id -> la Tecla que era al presionarla
        self.repeticiones = {}    # id -> tarea que repite el toque
        self.esperas = []         # (topic, condición, futuro)
        self.estado_teles = {}    # tele -> True / False / None: el último hecho que se sabe
        self.teles_publicadas = {}
        self.teles_pendientes = set()   # teles por prender aunque la tira parezca arriba
        self.teles_prendiendo = set()   # con un prender_tele en curso
        self.proximo_intento = {}       # tele -> monotonic desde el que se puede reintentar
        self.tareas = set()       # acciones en curso (asyncio solo guarda referencias débiles)
        self.usuario = os.environ.get("MQTT_USER")
        self.clave = os.environ.get("MQTT_PASS")

    # ---------- mapa efectivo: base + modo + apagado ----------

    def nombres_modos(self):
        return list(self.cfg["modos"])

    def apagando(self):
        return self.fin_apagado is not None

    def mapa_efectivo(self):
        teclas = dict(self.cfg["teclas"]) if self.cfg["heredan"].get(self.modo, True) else {}
        teclas.update(self.cfg["modos"].get(self.modo, {}))
        if self.apagando():
            teclas = {n: t.apagando or t for n, t in teclas.items()}
        return teclas

    async def actualizar_mapa(self):
        """Recalcula el mapa y le manda al teclado solo las teclas que cambiaron."""
        viejas, self.teclas = self.teclas, self.mapa_efectivo()
        cambiadas = [n for n in range(1, N_TECLAS)
                     if self.linea_tecla(n, self.teclas) != self.linea_tecla(n, viejas)]
        if cambiadas:
            await self.enviar(*(self.linea_tecla(n, self.teclas) for n in cambiadas))
            await self.enviar_latido()

    @staticmethod
    def linea_tecla(n, teclas):
        t = teclas.get(n)
        return "L,%d,%d,%s" % (n, t.banderas if t else 0, t.etiqueta if t else "")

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

    async def emitir_ir(self, letra, direccion, comando, repeticiones, bits=0):
        """El teclado genera la portadora de 38 kHz por software, y cada byte que
        le llega por el HC-06 la corta ~1 ms. Así que el puente manda la orden
        y se queda callado lo que dura la emisión: nadie más le escribe al
        teclado mientras tanto, porque todo pasa por lock_envio."""
        w = self.writer
        if not w:
            return False
        async with self.lock_envio:
            try:
                linea = "R,%s,%04X,%02X,%d" % (letra, direccion, comando, repeticiones)
                if letra == "Y":
                    linea += ",%d" % bits
                w.write(enmarcar(linea))
                await w.drain()
                await asyncio.sleep(0.05 + TRAMA_IR_S * (repeticiones + 1))
            except OSError as e:
                log.info("no se pudo escribir al teclado: %s", e)
                w.close()
                return False
        return True

    def nombre_ir(self, letra, direccion, comando, bits=0):
        buscado = (letra, direccion_canonica(letra, direccion), comando, bits if letra == "Y" else 0)
        for nombre, (l, d, c, _, b) in self.cfg["ir"].items():
            if (l, direccion_canonica(l, d), c, b) == buscado:
                return nombre
        return None

    async def aviso(self, texto):
        await self.enviar("T," + a_pantalla(texto, LARGO_TEXTO))

    def casa_duerme(self):
        """Para la mascota: las teles que se saben, todas apagadas (sin saber
        ninguna, no), o la hora de dormir de [pantalla] noche."""
        estados = [self.estado_teles.get(s) for s in self.cfg["teles"]]
        apagadas = any(e is False for e in estados) and not any(e is True for e in estados)
        return apagadas or en_franja(self.cfg["pantalla"].get("noche", ""))

    def cuerpo_latido(self):
        return "H,%s,%02X,%04X,%d" % (time.strftime("%H:%M"), crc_mapa(self.teclas),
                                      self.activas(), self.casa_duerme())

    async def enviar_latido(self):
        self.activas_enviadas = self.activas()
        self.duerme_enviado = self.casa_duerme()
        await self.enviar(self.cuerpo_latido())

    async def enviar_mapa(self):
        await self.enviar(*(self.linea_tecla(n, self.teclas) for n in range(1, N_TECLAS)))

    def cuerpo_cuenta(self):
        if not self.apagando():
            return "C,0,"
        return "C,%d,PC" % max(0, round(self.fin_apagado - time.monotonic()))

    def contraste(self):
        """De día, normal; con el sol abajo, menos; a la hora de dormir, casi nada."""
        p = self.cfg["pantalla"]
        if en_franja(p.get("noche", "")):
            return int(p.get("contraste_noche", 8))
        if self.sol == "abajo":
            return int(p.get("contraste_tarde", 60))
        return int(p.get("contraste", 207))

    async def enviar_todo(self):
        self.contraste_enviado = self.contraste()
        await self.enviar("B,%d" % self.contraste_enviado,
                          "N," + a_pantalla(self.modo, LARGO_MODO))
        await self.enviar_mapa()
        await self.enviar_latido()
        if self.apagando():
            await self.enviar(self.cuerpo_cuenta())

    # ---------- estado ----------

    def activa(self, accion):
        """¿Lo que controla esta acción está encendido? Para el mapa en pantalla."""
        if not accion:
            return False
        if accion[0] == "varias":
            return any(self.activa(a) for a in accion[1:])
        if accion[0] == "luz":
            # Solo la tecla que la prende y apaga: si se marcaran también las
            # de brillo (LM+, MAX...), la lámpara prendida pintaría una columna.
            if accion[2] == "brillo":
                return False
            luz = self.luces.get(accion[1])
            return bool(luz and luz.online and luz.encendida)
        if accion[0] == "luces" and accion[1] == "alternar":
            # TOD: marcada si hay alguna prendida (lo que apagaría al tocarla).
            slugs = accion[2:] or self.cfg["luces_todas"]
            return any(self.activa(("luz", s, "alternar")) for s in slugs)
        # Solo la tecla que lo enciende: si se marcaran también bloquear,
        # cancelar y apagar, el PC encendido pintaría media fila del mapa.
        if accion[:2] == ("escena", "encender_pc"):
            return bool(self.pc_online)
        if accion[0] == "tele":
            # Solo las de prender y apagar: el volumen no se "enciende".
            return accion[2] in ("encender", "apagar", "alternar") and \
                bool(self.estado_teles.get(accion[1]))
        return False

    async def publicar_tele(self):
        if not self.mqtt:
            return
        for slug, tele in self.cfg["teles"].items():
            if "encender" not in tele:
                continue                  # sin estado: no hay nada que publicar
            estado = self.estado_teles.get(slug)
            if self.teles_publicadas.get(slug, "nunca") != estado:
                self.teles_publicadas[slug] = estado
                await self.mqtt.publish(f"{T_TELE}/{slug}",
                                        {True: "ON", False: "OFF"}.get(estado, "desconocido"),
                                        retain=True)

    def activas(self):
        m = 0
        for t in self.teclas.values():
            if self.activa(t.toque or t.mantener):
                m |= 1 << t.id
        return m

    async def quizas_latido(self):
        """Si cambió qué está encendido (o si la casa duerme), el teclado se
        entera ya y no al próximo latido."""
        if self.writer and (self.activas() != self.activas_enviadas or
                            self.casa_duerme() != self.duerme_enviado):
            await self.enviar_latido()

    # ---------- modos ----------

    async def cambiar_modo(self, nombre, avisar=True):
        if nombre not in self.cfg["modos"]:
            return
        if nombre != self.modo:
            self.modo_previo = self.modo
        self.modo = nombre
        if nombre != self.nombres_modos()[0] and not self.de_pasada(nombre):
            self.ultimo_extra = nombre
        log.info("modo %s", nombre)
        if self.mqtt:
            await self.mqtt.publish(T_MODO, nombre, retain=True)
        await self.enviar("N," + a_pantalla(nombre, LARGO_MODO))
        await self.actualizar_mapa()
        if avisar:
            await self.aviso(f"Modo {nombre}")

    def de_pasada(self, modo):
        """Un modo cuya ESC sola es "modo volver" (Control) se visita y se deja:
        no cuenta como el último usado, así ESC sigue yendo de Casa a Media."""
        return self.cfg["combos_modo"].get(modo, {}).get(0) == ("modo", "volver")

    async def accion_modo(self, cual):
        modos = self.nombres_modos()
        if cual == "volver":
            cual = self.modo_previo if self.modo_previo in self.cfg["modos"] else modos[0]
        elif cual == "siguiente":
            cual = modos[(modos.index(self.modo) + 1) % len(modos)]
        elif cual == "alternar":
            # Desde cualquier modo, al base; desde el base, al último otro que
            # se usó (o al primero). Con dos modos es lo mismo que "siguiente",
            # pero sigue siendo un ida y vuelta aunque se sumen más.
            extra = self.ultimo_extra if self.ultimo_extra in self.cfg["modos"] else None
            cual = modos[0] if self.modo != modos[0] else (extra or modos[min(1, len(modos) - 1)])
        await self.cambiar_modo(cual)

    # ---------- la cuenta del apagado del PC ----------

    async def empezar_apagado(self):
        """El PC confirmó un apagado, lo haya pedido quien lo haya pedido."""
        segundos = GRACIA_PC_S
        if self.gracia_pedida and time.monotonic() - self.gracia_pedida[1] < 10:
            segundos = self.gracia_pedida[0]
        self.fin_apagado = time.monotonic() + segundos
        log.info("el PC se apaga en %d s", segundos)
        await self.enviar(self.cuerpo_cuenta())
        await self.actualizar_mapa()

    async def terminar_apagado(self, motivo):
        if not self.apagando():
            return
        self.fin_apagado = None
        log.info("cuenta del PC terminada: %s", motivo)
        await self.enviar("C,0,")
        await self.actualizar_mapa()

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
        base = {"device": DEVICE}

        async def config(tipo, objeto, datos):
            await m.publish(f"homeassistant/{tipo}/{NODO}/{objeto}/config",
                            json.dumps({**datos, **base}), retain=True)

        await config("binary_sensor", "enlace", {
            "name": "Enlace", "unique_id": f"{NODO}_enlace", "state_topic": T_STATUS,
            "payload_on": "online", "payload_off": "offline", "device_class": "connectivity"})
        # Cada tele: un switch con su estado (si lo tiene) y un botón por orden.
        # Disponibles solo con el teclado enlazado: sin él no hay quien emita.
        await m.publish(f"homeassistant/switch/{NODO}/tele/config", "", retain=True)  # la de antes
        for slug, tele in self.cfg["teles"].items():
            mando = {"command_topic": f"{T_TELE}/{slug}/set", "availability_topic": T_STATUS}
            if "encender" in tele:
                await config("switch", f"tele_{slug}", {
                    "name": tele["nombre"], "unique_id": f"{NODO}_tele_{slug}",
                    "icon": "mdi:television", "state_topic": f"{T_TELE}/{slug}", **mando})
            else:
                await m.publish(f"homeassistant/switch/{NODO}/tele_{slug}/config", "", retain=True)
                await m.publish(f"{T_TELE}/{slug}", "", retain=True)
            for que, nombre, icono in BOTONES_TELE:
                if que in tele:
                    await config("button", f"tele_{slug}_{que}", {
                        "name": f"{tele['nombre']} {nombre}", "unique_id": f"{NODO}_tele_{slug}_{que}",
                        "icon": icono, "payload_press": que.upper(), **mando})
                else:
                    await m.publish(f"homeassistant/button/{NODO}/tele_{slug}_{que}/config", "",
                                    retain=True)
        await config("select", "modo", {
            "name": "Modo", "unique_id": f"{NODO}_modo", "icon": "mdi:keyboard-variant",
            "state_topic": T_MODO, "command_topic": T_MODO_SET,
            "options": self.nombres_modos()})
        await config("sensor", "pulsaciones", {
            "name": "Pulsaciones", "unique_id": f"{NODO}_pulsaciones", "icon": "mdi:gesture-tap",
            "state_topic": f"{T_SENSOR}/pulsaciones", "state_class": "total_increasing"})
        await config("sensor", "errores", {
            "name": "Líneas descartadas", "unique_id": f"{NODO}_errores", "icon": "mdi:alert-outline",
            "state_topic": f"{T_SENSOR}/errores", "entity_category": "diagnostic",
            "state_class": "total_increasing"})

        # Disparadores por tecla física: "mantenida" si la tecla mantiene en
        # algún modo. Llegan igual en todos los modos; si una automatización
        # quiere uno en particular, mira select.mk_16_modo.
        todos = [self.cfg["teclas"], *self.cfg["modos"].values()]
        for n in range(1, N_TECLAS):
            definida = any(n in t for t in todos)
            mantiene = any(n in t and (t[n].mantener or (t[n].apagando and t[n].apagando.mantener))
                           for t in todos)
            for gesto, tipo, vale in (("toque", "button_short_press", definida),
                                      ("mantener", "button_long_press", mantiene)):
                topic = f"homeassistant/device_automation/{NODO}/t{n:02d}_{gesto}/config"
                datos = {"automation_type": "trigger", "topic": T_TECLA,
                         "payload": f"{n:02d}_{gesto}", "type": tipo,
                         "subtype": f"tecla_{n:02d}", **base} if vale else None
                # payload vacío y retenido = HA borra el disparador
                await m.publish(topic, json.dumps(datos) if datos else "", retain=True)

    async def al_mensaje(self, msg):
        topic = msg.topic.value
        payload = msg.payload.decode("utf-8", "replace") if msg.payload else ""

        for t, condicion, fut in list(self.esperas):
            if t == topic and not fut.done() and condicion(payload):
                fut.set_result(payload)

        partes = topic.split("/")
        de_luz = self.luz_de_topic(topic)
        if de_luz:
            slug, que = de_luz
            luz = self.luces.setdefault(slug, Luz())
            if que == "state":
                antes = luz.encendida
                leer_luz(luz, payload)
                if luz.encendida and not antes and not msg.retain and \
                        (not self.cfg["luces"] or slug in self.cfg["luces"]):
                    await self.enviar("V,L")
            else:
                antes, luz.online = luz.online, payload == "online"
                self.al_testigo(slug, antes, luz.online, msg.retain)
        elif topic == "labo/nodo/pc/estado":
            antes, self.pc_online = self.pc_online, payload == "online"
            if not self.pc_online:
                await self.terminar_apagado("el PC se apagó")
                if antes and not msg.retain:
                    self.lanzar(self.apagar_teles_tras_pc())
            elif antes is False and not msg.retain:
                # Apareció el agente: el PC se prendió (o volvió tras un corte
                # de red, y entonces la tele también se había apagado).
                self.lanzar(self.prender_teles_con_pc())
        elif topic == T_IMAGEN:
            antes, self.pc_imagen = self.pc_imagen, {"ON": True, "OFF": False}.get(payload)
            # Solo el cambio visto de apagada a prendida. Al reiniciar el puente
            # antes es None, y el retenido no cuenta como que volvió.
            if antes is False and self.pc_imagen:
                log.info("volvió la imagen del PC")
                self.teles_pendientes.update(
                    s for s, t in self.cfg["teles"].items() if t["prender_con_pc"])
        elif topic == T_BLOQUEADO:
            self.pc_bloqueado = {"ON": True, "OFF": False}.get(payload)
        elif topic == T_PANTALLAS:
            nuevas = {e for e in payload.split(",") if e}
            if nuevas != self.pantallas_pc and self.pantallas_pc is not None:
                log.info("pantallas del PC: %s", ", ".join(sorted(nuevas)) or "ninguna")
            self.pantallas_pc, self.t_pantallas = nuevas, time.monotonic()
        elif topic == "labo/nodo/pc/version":
            # El 09-10-2026 el agente que arrancó con Windows resultó ser uno
            # viejo, y las teclas de Media no hacían nada. Que quede en el log.
            if payload and payload < AGENTE_MINIMO:
                log.info("el agente del PC es el %s: las teclas de Media necesitan el %s o "
                         "posterior (pc/pc_agente.py)", payload, AGENTE_MINIMO)
        elif topic == "labo/nodo/pc/cmd":
            # Solo se ve con credenciales (el ACL lo niega a los anónimos). Sirve
            # para saber de cuánto es la cuenta: el ack no trae el número.
            orden, _, arg = payload.partition(":")
            if orden == "apagar":
                self.gracia_pedida = (int(arg) if arg.isdigit() else GRACIA_PC_S, time.monotonic())
        elif topic == "labo/nodo/pc/ack":
            if payload == "apagar:ok":
                await self.empezar_apagado()
            elif payload == "cancelar:ok":
                await self.terminar_apagado("cancelado")
        elif topic == "labo/nodo/pc/wol" and payload in ("encendido", "sin_aviso"):
            await self.aviso(WOL_PC[payload])      # llega minutos después del pedido
        elif topic == T_MODO and not self.modo_restaurado:
            self.modo_restaurado = True            # el retenido: el modo de antes de reiniciar
            if payload in self.cfg["modos"] and payload != self.modo:
                await self.cambiar_modo(payload, avisar=False)
        elif topic == T_MODO_SET:
            await self.cambiar_modo(payload)
        elif topic == T_SOL:
            self.sol = payload
        elif topic.startswith(T_TELE + "/") and len(partes) == 6 and partes[5] == "set":
            slug, que = partes[4], ORDENES_TELE.get(payload.strip().upper())
            if slug in self.cfg["teles"] and que in self.cfg["teles"][slug]:
                self.lanzar(self.ejecutar(("tele", slug, que)))
        elif topic == T_IR_ENVIAR and payload:
            try:
                await self.accion_ir(payload.strip())
            except ValueError as e:
                log.info("IR pedido por MQTT: %s", e)
        elif topic == T_MOSTRAR and payload:
            await self.aviso(payload)
        elif topic.startswith("labo/alerta/") and not msg.retain:
            await self.al_alerta(payload)
        await self.publicar_tele()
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
                    await m.publish(T_TELE, "", retain=True)   # el estado de antes de las dos teles
                    self.teles_publicadas = {}
                    self.suscritas = set()
                    await self.publicar_discovery()
                    for t in ("labo/actuador/+/state", "labo/actuador/+/avail",
                              "labo/nodo/pc/estado", "labo/nodo/pc/cmd", "labo/nodo/pc/ack",
                              "labo/nodo/pc/version", T_PANTALLAS, T_IMAGEN, T_BLOQUEADO,
                              "labo/nodo/pc/wol", "labo/alerta/#", T_MOSTRAR, T_SOL,
                              T_IR_ENVIAR, f"{T_TELE}/+/set",
                              T_MODO, T_MODO_SET):
                        await m.subscribe(t)
                    await self.suscribir_luces()
                    # Sin modo retenido (primera vez) no llega nada: se publica el actual.
                    asyncio.get_running_loop().call_later(2, self.modo_por_defecto)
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

    def modo_por_defecto(self):
        if not self.modo_restaurado and self.mqtt:
            self.modo_restaurado = True
            asyncio.ensure_future(self.mqtt.publish(T_MODO, self.modo, retain=True))

    # ---------- teclas ----------

    # Una pulsación es de la tecla que era AL PRESIONARLA. Si el mapa cambia
    # mientras sigue apretada (la propia MOD, o un apagado que convierte APG en
    # CAN), el "mantener" y el "soltar" no pueden caer en la tecla nueva: si
    # no, mantener MOD un segundo empezaría a repetir lo que haya en ese lugar
    # en el otro modo.

    async def al_tecla(self, n, presionada):
        if not 0 < n < N_TECLAS:
            raise ValueError(f"tecla {n}")
        if presionada:
            t = self.en_curso[n] = self.teclas.get(n)
            if t and t.mantener:
                self.armadas.add(n)       # el toque se decide al soltar
            else:
                await self.disparar(n, "toque", t)
        else:
            t = self.en_curso.pop(n, None)
            tarea = self.repeticiones.pop(n, None)
            if tarea:
                tarea.cancel()
            if n in self.armadas:         # soltada antes de llegar a "mantener"
                self.armadas.discard(n)
                await self.disparar(n, "toque", t)

    async def al_mantener(self, n):
        t = self.en_curso.get(n)
        if not t:
            return
        if t.mantener and n in self.armadas:
            self.armadas.discard(n)
            await self.disparar(n, "mantener", t)
        elif t.repetir and n not in self.repeticiones:
            self.repeticiones[n] = asyncio.create_task(self.repetir(t))

    async def al_infrarrojo(self, letra, direccion, comando, bits=0):
        """Un código que llegó al receptor del teclado. Así se aprende uno nuevo:
        apuntar el control y apretar; la pantalla muestra el código para
        copiarlo a [ir] con un nombre."""
        nombre = self.nombre_ir(letra, direccion, comando, bits)
        protocolo = nombre_protocolo(letra, bits)
        codigo = "%s %04X %02X" % (protocolo, direccion, comando)
        log.info("IR recibido: %s%s", codigo, f" ({nombre})" if nombre else "")
        if nombre:
            await self.oir_control(nombre)
        if self.mqtt:
            await self.mqtt.publish(T_IR_RECIB, json.dumps({
                "protocolo": protocolo, "direccion": "%04X" % direccion,
                "comando": "%02X" % comando, "nombre": nombre}))
        await self.aviso(nombre or "%s %04X %02X" % (letra, direccion, comando))

    def combos_efectivos(self):
        combos = dict(self.cfg["combos"])
        combos.update(self.cfg["combos_modo"].get(self.modo, {}))
        return combos

    async def al_combinacion(self, n):
        """ESC + tecla n, mantenidas medio segundo. El teclado no mandó la tecla
        n como tecla normal: solo esto."""
        if self.mqtt:
            await self.mqtt.publish(T_TECLA, f"{n:02d}_combo")
        accion = self.combos_efectivos().get(n)
        log.info("%s: %s", "ESC sola" if n == 0 else f"combinación ESC + {n}",
                 describir(accion) if accion else "sin asignar")
        if accion:
            self.lanzar(self.ejecutar(accion))
        else:
            await self.aviso("Sin combo")

    def lanzar(self, corrutina):
        """Una acción en una tarea aparte, para que esperar su confirmación no
        frene las teclas. asyncio solo guarda referencias débiles a las tareas."""
        tarea = asyncio.create_task(corrutina)
        self.tareas.add(tarea)
        tarea.add_done_callback(self.tareas.discard)

    async def repetir(self, t):
        try:
            for _ in range(REPETIR_MAX):
                await asyncio.sleep(REPETIR_S)
                await self.ejecutar(t.toque)
        finally:
            self.repeticiones.pop(t.id, None)

    async def disparar(self, n, gesto, t):
        if self.mqtt:
            await self.mqtt.publish(T_TECLA, f"{n:02d}_{gesto}")
        accion = (t.toque if gesto == "toque" else t.mantener) if t else None
        if accion:
            # en una tarea aparte: esperar la confirmación no frena las teclas
            tarea = asyncio.create_task(self.ejecutar(accion))
            self.tareas.add(tarea)
            tarea.add_done_callback(self.tareas.discard)
        elif t and gesto == "toque" and t.mantener:
            await self.aviso("Mantenla")  # un toque a una tecla que pide mantener

    async def ejecutar(self, accion):
        if accion[0] == "varias":      # cada una maneja sus propios errores
            await asyncio.gather(*(self.ejecutar(a) for a in accion[1:]))
            return
        try:
            verbo = accion[0]
            if verbo == "luz":
                await self.accion_luz(accion[1], accion[2], accion[3:])
            elif verbo == "luces":
                await self.accion_luces(accion[1], accion[2:])
            elif verbo == "escena":
                await self.accion_escena(accion[1])
            elif verbo == "pc":
                await self.accion_pc(accion[1])
            elif verbo == "modo":
                await self.accion_modo(accion[1])
            elif verbo == "tele":
                await self.accion_tele(accion[1], accion[2])
            elif verbo == "ir":
                await self.accion_ir(accion[1])
            elif verbo == "juego":
                # Se juega en el teclado: las flechas no pasan por el puente
                # hasta que se sale con ESC.
                log.info("juego: %s", accion[1])
                await self.enviar("J," + accion[1])
            elif verbo == "mqtt":
                await self.publicar(accion[1], " ".join(accion[2:]))
        except ConnectionError:
            await self.aviso("Sin MQTT")
        except Exception:
            log.exception("acción %s", describir(accion))
            await self.aviso("Error")

    # ---------- acciones ----------

    def nombre_luz(self, slug):
        return self.cfg["luces"].get(slug, slug)

    def topic_luz(self, slug):
        """Base de los topics de la luz: labo/actuador/<slug>, salvo las de
        [luces] que dicen otro (un nodo propio: labo/nodo/<id>)."""
        return self.cfg["topics_luz"].get(slug, f"labo/actuador/{slug}")

    def luz_de_topic(self, topic):
        """(slug, "state" | "avail") si el topic es de una luz; si no, None."""
        for slug, base in self.cfg["topics_luz"].items():
            if topic == f"{base}/state":
                return slug, "state"
            if topic == f"{base}/status":      # el LWT de los nodos: online/offline
                return slug, "avail"
        partes = topic.split("/")
        if topic.startswith("labo/actuador/") and len(partes) == 4 \
                and partes[3] in ("state", "avail"):
            return partes[2], partes[3]
        return None

    async def suscribir_luces(self):
        """Las luces con topic propio no entran en labo/actuador/+: cada una se
        suscribe aparte (al conectar y cuando el mapa suma una)."""
        for base in self.cfg["topics_luz"].values():
            if base not in self.suscritas:
                await self.mqtt.subscribe(f"{base}/state")
                await self.mqtt.subscribe(f"{base}/status")
                self.suscritas.add(base)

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
            pct = max(BRILLO_MIN, round(brillo * 100 / 255)) if encendida else 0
            if arg[0].startswith("="):            # "=50": a ese %, prendida o no
                nuevo = int(arg[0][1:])
            else:
                nuevo = escalon(pct, int(arg[0]))
            if nuevo == 0:                        # bajar del mínimo es apagarla
                if encendida:
                    self.objetivo[slug] = (False, brillo, time.monotonic())
                    await self.publicar(f"{self.topic_luz(slug)}/set", json.dumps({"state": "OFF"}))
                await self.aviso(f"{nombre} OFF")
                return
            brillo = round(nuevo * 255 / 100)
            self.objetivo[slug] = (True, brillo, time.monotonic())
            await self.publicar(f"{self.topic_luz(slug)}/set",
                                json.dumps({"state": "ON", "brightness": brillo}))
            pct = f" {nuevo}%"   # el % siempre entero: se acorta el nombre
            await self.aviso(nombre[:LARGO_TEXTO - len(pct)] + pct)
            return

        nueva = (not encendida) if que == "alternar" else (que == "encender")
        estado = "ON" if nueva else "OFF"
        orden = {"state": estado}
        if nueva and arg and luz.json:            # "alternar =100": prende a ese %
            brillo = orden["brightness"] = round(int(arg[0][1:]) * 255 / 100)
        self.objetivo[slug] = (nueva, brillo, time.monotonic())
        payload = json.dumps(orden) if luz.json else estado

        def confirma(p, nueva=nueva):
            prueba = Luz()
            leer_luz(prueba, p)
            return prueba.encendida == nueva

        r = await self.pedir(f"{self.topic_luz(slug)}/set", payload,
                             f"{self.topic_luz(slug)}/state", confirma)
        await self.aviso(f"{nombre} {estado}" if r else f"{nombre} ?")

    async def accion_luces(self, que, slugs):
        """Varias luces a la vez, directo a los puentes: anda con HA caído.
        Sin slugs, todas las de [luces]. "alternar" apaga todas si hay alguna
        prendida, y si no, prende todas.

        Apagar manda OFF a TODAS las que tienen red, también a las que se
        creen apagadas: la ampolleta BT no contesta, y si alguien la prendió
        desde Smart Life el puente sigue creyéndola apagada. El aviso cuenta
        solo las que se sabían prendidas."""
        slugs = list(slugs) or list(self.cfg["luces_todas"]) or list(self.luces)
        vivas = [s for s in slugs if self.luces.get(s) and self.luces[s].online]
        prendidas = [s for s in vivas if self.pedido(s)[0]]
        if que == "alternar":
            que = "apagar" if prendidas else "encender"
        nueva = que == "encender"
        estado = "ON" if nueva else "OFF"
        n = 0
        for slug in vivas:
            luz = self.luces[slug]
            if nueva and self.pedido(slug)[0]:
                continue                       # ya prendida: no le cambia el brillo
            n += nueva or slug in prendidas
            self.objetivo[slug] = (nueva, self.pedido(slug)[1], time.monotonic())
            await self.publicar(f"{self.topic_luz(slug)}/set",
                                json.dumps({"state": estado}) if luz.json else estado)
        if not vivas:
            await self.aviso("Sin luces")
        elif nueva:
            await self.aviso(f"{n} prendida{'s' if n != 1 else ''}" if n else "Ya prendido")
        else:
            await self.aviso(f"{n} apagada{'s' if n != 1 else ''}" if n else "Ya apagado")

    async def permiso_pc(self):
        """Deja retenido el permiso para entrar a la sesión: al arrancar, el
        guardia del PC lo busca, y sin él bloquea la pantalla y pide el PIN. Lo
        firma con la misma clave que el HomeDeck (permiso-pc.key, al lado de
        este archivo, chmod 600), así que solo lo dan el HomeDeck y la tecla
        PC: el panel de HA o el botón del PC siguen pidiendo el PIN.
        Vale 3 minutos y una sola vez, y se publica ANTES del paquete mágico."""
        try:
            clave = PERMISO.read_text(encoding="utf-8").strip()
        except OSError as e:
            log.info("sin %s (%s): el PC va a pedir el PIN", PERMISO.name, e.strerror)
            return
        if len(clave) < 32:
            log.info("%s está vacío o corto: el PC va a pedir el PIN", PERMISO.name)
            return
        await self.publicar(T_PERMISO, firmar(clave, "entrar", int(time.time())), retain=True)
        log.info("permiso para entrar al PC publicado")

    async def accion_escena(self, nombre):
        if nombre == "encender_pc":
            if self.pc_online is not True:       # ya prendido: no hay sesión que abrir
                await self.permiso_pc()
            r = await self.pedir("labo/escena/set", nombre, "labo/nodo/pc/wol",
                                 lambda p: p in ("enviado", "ya_encendido"))
            await self.aviso(WOL_PC[r] if r else "HA no resp")
            return
        await self.publicar("labo/escena/set", nombre)
        await self.aviso(self.cfg["escenas"].get(nombre, nombre))

    async def accion_ir(self, que):
        """Un nombre de [ir], o un código suelto ("samsung 0707 02")."""
        if que in self.cfg["ir"]:
            nombre, codigo = que, self.cfg["ir"][que]
        else:
            nombre, codigo = None, leer_codigo_ir(que, "ir")
        if not await self.emitir_ir(*codigo):
            log.info("IR %s: el teclado no está enlazado", que)
            return
        log.info("IR emitido: %s", nombre or que)
        await self.aviso(nombre or "IR enviado")

    # ---------- las teles ----------

    def al_testigo(self, luz, antes, ahora, retenido):
        """Cambió el "disponible" de una luz. Si es el testigo de una tele (la
        tira que cuelga de su USB), que aparezca prueba que la tele se prendió,
        y que se caiga, que se apagó (minutos tarde, pero es un hecho).

        Lo que vale es el CAMBIO, no el nivel: la tira vuelve segundos después
        de prender la tele, pero tras apagarla con el botón del control sigue
        con corriente de 7 a 16 minutos (medido el 09-10-2026), y creerle a su
        nivel hacía que un "apagar" la prendiera. Con el código discreto de
        apagar, en cambio, se cae en ~30 s (14-10-2026): accion_tele lo usa
        para confirmar. El retenido del arranque solo sirve si no se sabe nada."""
        for slug, tele in self.cfg["teles"].items():
            if tele["testigo"] != luz:
                continue
            if antes == ahora and not (retenido and self.estado_teles.get(slug) is None):
                continue
            if self.estado_teles.get(slug) != ahora:
                log.info("%s: la tira %s -> %s", tele["nombre"], "volvió" if ahora else "se cayó",
                         "prendida" if ahora else "apagada")
            self.estado_teles[slug] = ahora

    async def oir_control(self, nombre):
        """El receptor del teclado oyó el control de una tele: cambió sin pasar
        por el puente. Sin esto, apagarla con el control dejaba al puente
        creyéndola prendida, y el próximo "apagar" la prendía."""
        for slug, tele in self.cfg["teles"].items():
            if "encender" not in tele:
                continue                  # sin estado: no hay nada que seguir
            estado = self.estado_teles.get(slug)
            if nombre == tele["alternar"]:
                if estado is None:
                    continue
                estado = not estado
            elif nombre == tele["encender"] != tele["apagar"]:
                estado = True
            elif nombre == tele["apagar"] != tele["encender"]:
                estado = False
            else:
                continue
            self.estado_teles[slug] = estado
            log.info("%s: el control la dejó %s", tele["nombre"], "prendida" if estado else "apagada")
        await self.publicar_tele()
        await self.quizas_latido()

    async def apagar_teles_tras_pc(self):
        """El PC se apagó (por MQTT o desde el propio Windows: los dos terminan
        en el Last Will del agente). Sus pantallas son lo único que queda
        prendido. Cada una espera lo suyo y mira de nuevo: un agente que se
        reinicia o un corte de red de un segundo no apagan nada."""
        await asyncio.gather(*(self.apagar_tele_tras_pc(s) for s in self.cfg["teles"]))

    async def prender_teles_con_pc(self):
        """El PC se prendió. Las teles con prender_con_pc se prenden, venga el
        encendido de donde venga: el HomeDeck y el panel piden el paquete mágico a
        HA y no pasan por el teclado. Llega cuando aparece el agente, o sea con
        el escritorio ya cargando: la pantalla no hace falta antes.

        Solo si el switch HDMI está en esa tele: el agente del PC publica qué
        pantallas ve (su EDID) justo antes de anunciarse, y una tele con `edid`
        que no aparece ahí no va a recibir imagen. El 14-10-2026 el switch
        estaba en la Sony, que se prende sola al recibir señal, y además se
        prendía la Samsung para nada. Un agente viejo no publica pantallas:
        entonces se prende como antes."""
        inicio = time.monotonic()
        while self.t_pantallas < inicio - 10 and time.monotonic() - inicio < 3:
            await asyncio.sleep(0.2)          # llegan antes del "online"; por si acaso
        vistas = self.pantallas_pc if self.t_pantallas >= inicio - 10 else None
        for slug, tele in self.cfg["teles"].items():
            if not tele["prender_con_pc"]:
                continue
            if vistas is not None and tele["edid"] and tele["edid"] not in vistas:
                log.info("%s: el PC se prendió, pero el switch HDMI está en otra pantalla "
                         "(el PC ve %s): no la prendo", tele["nombre"],
                         ", ".join(sorted(vistas)) or "ninguna")
                continue
            log.info("%s: el PC se prendió, la prendo", tele["nombre"])
            await self.prender_tele(slug)

    async def prender_tele(self, slug):
        """Prende una tele por el PC. Sin teclado queda pendiente: del 22-12-2026
        al 01-01-2027 el MK-16 estuvo sin enlace, y cada "la prendo" se perdía
        sin que nadie lo volviera a intentar."""
        if slug in self.teles_prendiendo:
            return
        self.teles_prendiendo.add(slug)
        try:
            self.teles_pendientes.discard(slug)
            if not self.writer or await self.accion_tele(slug, "encender") is False:
                log.info("%s: sin enlace con el teclado, queda pendiente prenderla",
                         self.cfg["teles"][slug]["nombre"])
                self.teles_pendientes.add(slug)
        finally:
            self.teles_prendiendo.discard(slug)
            self.proximo_intento[slug] = time.monotonic() + REINTENTO_TELE_S

    def toca_prender(self, slug, ahora):
        """True si hay que prender esta tele ya: el PC está en uso (manda
        imagen), el switch HDMI está en ella, y o bien quedó pendiente (volvió
        la imagen, o no había teclado) o bien su tira está caída.

        Lo pendiente no mira la tira: tras apagarse la tele, sigue con
        corriente hasta 16 min y parecería prendida. Nadie apaga esta tele a
        mano con el PC en uso, así que una tira caída siempre es un error."""
        tele = self.cfg["teles"][slug]
        if not tele["prender_con_pc"]:
            return False
        if not self.pc_online or self.pc_imagen is False:
            self.teles_pendientes.discard(slug)
            self.proximo_intento.pop(slug, None)
            return False
        if not self.writer or self.apagando() or slug in self.teles_prendiendo:
            return False
        if self.pantallas_pc is not None and tele["edid"] and tele["edid"] not in self.pantallas_pc:
            return False
        if slug in self.teles_pendientes:
            return True
        testigo = self.luces.get(tele["testigo"]) if tele["testigo"] else None
        if testigo is None or testigo.online is not False:
            self.proximo_intento.pop(slug, None)
            return False
        # Un agente viejo no dice si hay imagen: no se insiste a ciegas.
        return self.pc_imagen is True and ahora >= self.proximo_intento.get(slug, 0)

    async def tarea_cuidar_teles(self):
        """Mientras el PC esté en uso, sus teles están prendidas."""
        while True:
            await asyncio.sleep(CUIDAR_S)
            try:
                for slug in list(self.cfg["teles"]):
                    if self.toca_prender(slug, time.monotonic()):
                        log.info("%s: el PC está en uso, la prendo", self.cfg["teles"][slug]["nombre"])
                        self.lanzar(self.prender_tele(slug))
            except Exception:
                log.exception("cuidar las teles")

    async def apagar_tele_tras_pc(self, slug):
        tele = self.cfg["teles"][slug]
        if tele["apagar_tras_pc"] <= 0:
            return
        await asyncio.sleep(tele["apagar_tras_pc"])
        if self.pc_online is not False:
            return
        if self.estado_teles.get(slug) is None and tele["apagar"] == tele["alternar"]:
            # Su apagar es el botón que alterna: sin saber cómo está, la prendería.
            log.info("%s: no sé si está prendida y su apagar alterna: no la toco", tele["nombre"])
            return
        log.info("%s: el PC se apagó hace %g s, la apago", tele["nombre"], tele["apagar_tras_pc"])
        await self.accion_tele(slug, "apagar")

    async def boton_tele(self, slug):
        """Como el botón POWER del control: manda el código que alterna, sin
        preguntar el estado (el que lo aprieta está mirando la tele). El
        estado se da vuelta igual, para que el apagado automático acierte."""
        tele = self.cfg["teles"][slug]
        if not await self.emitir_ir(*self.cfg["ir"][tele["alternar"]]):
            await self.aviso("Sin enlace")
            return
        estado = self.estado_teles.get(slug)
        if estado is not None:
            estado = self.estado_teles[slug] = not estado
        log.info("%s: botón (queda %s)", tele["nombre"],
                 {True: "prendida", False: "apagada"}.get(estado, "sin saber"))
        await self.publicar_tele()
        await self.quizas_latido()
        await self.aviso(tele["corto"] + {True: " ON", False: " OFF"}.get(estado, " pwr"))

    async def accion_tele(self, slug, que):
        """Una orden a una tele. Prender y apagar miran el estado si el código
        es el que alterna: mandarlo con la tele ya prendida la apagaría. Con
        un código discreto se emite siempre (apagar una tele apagada no hace
        nada), así que con esos el estado deja de importar."""
        tele = self.cfg["teles"][slug]
        if que == "alternar":
            await self.boton_tele(slug)
            return
        if que in AVISO_TELE:
            if await self.emitir_ir(*self.cfg["ir"][tele[que]]):
                await self.aviso(f"{tele['corto']} {AVISO_TELE[que]}")
            else:
                await self.aviso("Sin enlace")
            return

        quiere = que == "encender"
        if self.estado_teles.get(slug) is quiere and tele[que] == tele["alternar"]:
            await self.aviso(tele["corto"] + (" ya ON" if quiere else " ya OFF"))
            return
        testigo = self.luces.get(tele["testigo"]) if tele["testigo"] else None
        # Con testigo, el resultado se mira en la tira: prender la hace
        # aparecer en segundos, y el código discreto de apagar la hace caer en
        # ~30 s (30, 30 y 32 s el 13 y el 14-10-2026). Si la tira ya está como
        # se pide, no hay cambio que mirar: se emite igual (con un discreto no
        # hace nada) y listo.
        confirmar = testigo is not None and testigo.online != quiere
        # Se reintenta solo con un código discreto: repetir el que alterna
        # desharía el primero si llegó y la tira todavía no se enteró.
        intentos = INTENTOS_TELE if confirmar and tele[que] != tele["alternar"] else 1
        espera = TELE_S if quiere else APAGAR_TELE_S
        for intento in range(1, intentos + 1):
            if not await self.emitir_ir(*self.cfg["ir"][tele[que]]):
                await self.aviso("Sin enlace")
                return False          # no salió: prender_tele la deja pendiente
            self.estado_teles[slug] = quiere
            await self.publicar_tele()
            await self.quizas_latido()
            log.info("%s: %s%s", tele["nombre"], que, f" (intento {intento})" if intento > 1 else "")
            if not confirmar:
                await self.aviso(tele["corto"] + (" ON" if quiere else " OFF"))
                return
            if intento == 1:
                await self.aviso("Prendiendo" if quiere else "Apagando")
            r = await self.esperar_testigo(slug, testigo, quiere, espera)
            if r is None:
                log.info("%s: otra orden la cambió mientras miraba la tira: no insisto",
                         tele["nombre"])
                return
            if r:
                log.info("%s: confirmado por la tira", tele["nombre"])
                await self.aviso(tele["corto"] + (" ON" if quiere else " OFF"))
                return
        log.info("%s: la tira no %s en %d s, %d %s: el infrarrojo no llegó (¿el LED apunta "
                 "a la tele?)", tele["nombre"], "volvió" if quiere else "se cayó", espera,
                 intentos, "vez" if intentos == 1 else "veces")
        self.estado_teles[slug] = not quiere
        await self.aviso(tele["corto"] + " ?")
        await self.publicar_tele()
        await self.quizas_latido()

    async def esperar_testigo(self, slug, testigo, quiere, segundos):
        """True si la tira quedó como la tele que se pidió (disponible =
        prendida), False si no en esos segundos, y None si mientras tanto la
        tele cambió por otro lado (el control remoto, otra orden, el PC que
        vuelve a prender): ahí no hay que insistir."""
        fin = time.monotonic() + segundos
        while time.monotonic() < fin:
            await asyncio.sleep(1)
            if self.estado_teles.get(slug) is not quiere:
                return None
            if testigo.online == quiere:
                return True
        return False

    async def desbloquear_pc(self):
        """Deja el pedido firmado que pc_agente.py valida para reconectar la
        sesión a la consola, sin el PIN. Misma clave y mismo esquema que el
        permiso de entrada, con otro texto. No retenido: es una orden de una
        vez (y el agente igual no acepta un pedido repetido)."""
        try:
            clave = PERMISO.read_text(encoding="utf-8").strip()
        except OSError as e:
            log.info("sin %s (%s): no puedo desbloquear", PERMISO.name, e.strerror)
            await self.aviso("Sin clave")
            return
        if len(clave) < 32:
            await self.aviso("Sin clave")
            return
        await self.publicar(T_DESBLOQUEAR, firmar(clave, "desbloquear", int(time.time())))
        log.info("desbloqueo del PC pedido")
        await self.aviso("PC abrir")

    async def accion_pc(self, orden):
        # BLQ es una sola tecla para las dos cosas: si la sesión está
        # bloqueada, desbloquea; si no (o no se sabe), bloquea.
        if orden == "candado":
            orden = "desbloquear" if self.pc_bloqueado else "bloquear"
        if orden == "desbloquear":
            await self.desbloquear_pc()
            return
        if not self.usuario:
            await self.aviso("Sin clave")     # el ACL no deja a los anónimos
            return
        if self.pc_online is False:
            await self.aviso("PC apagado")
            return
        # Un agente que no conoce la orden contesta "desconocido:<orden>": eso
        # es un agente viejo, no un PC que no responde.
        r = await self.pedir("labo/nodo/pc/cmd", orden, "labo/nodo/pc/ack",
                             lambda p: p.startswith(orden + ":") or p == "desconocido:" + orden)
        if r is None:
            await self.aviso("PC no resp")
        elif r.startswith("desconocido:"):
            await self.aviso("Ag. viejo")
        else:
            await self.aviso(ACK_PC.get(r, "PC error"))

    # ---------- enlace Bluetooth ----------

    async def conectar(self):
        """Por el cable USB si está; si no, por Bluetooth. Devuelve (reader,
        writer, vía). Por USB no se pierden líneas y el infrarrojo no se
        corta: el puerto serie del Uno es de hardware, el del HC-06 no."""
        ruta = puerto_usb()
        if ruta:
            try:
                reader, writer = await serial_asyncio.open_serial_connection(
                    url=ruta, baudrate=BAUDIOS_USB)
            except OSError as e:
                log.info("USB %s: %s; pruebo por Bluetooth", ruta, e)
            else:
                # Abrir el puerto reinicia el teclado: lo que se le mande antes
                # de que arranque se pierde. Lo que él diga al arrancar queda
                # esperando en el reader.
                await asyncio.sleep(RESET_USB_S)
                return reader, writer, "USB"
        sock = socket.socket(socket.AF_BLUETOOTH, socket.SOCK_STREAM, socket.BTPROTO_RFCOMM)
        sock.settimeout(20)
        try:
            await asyncio.to_thread(sock.connect, (MAC, CANAL))
        except BaseException:
            sock.close()
            raise
        sock.setblocking(False)
        reader, writer = await asyncio.open_connection(sock=sock)
        return reader, writer, "Bluetooth"

    async def al_linea(self, linea):
        campos = linea.split(",")
        if campos[0] == "K" and len(campos) >= 3:
            await self.al_tecla(int(campos[1]), campos[2] == "1")
        elif campos[0] == "M" and len(campos) >= 2:
            await self.al_mantener(int(campos[1]))
        elif campos[0] == "F" and len(campos) >= 2:
            await self.al_combinacion(int(campos[1]))
        elif campos[0] == "X" and len(campos) >= 4:
            await self.al_infrarrojo(campos[1], int(campos[2], 16), int(campos[3], 16),
                                     int(campos[4]) if len(campos) > 4 else 0)
        elif campos[0] == "S" and len(campos) >= 3:
            if self.mqtt:
                await self.mqtt.publish(f"{T_SENSOR}/pulsaciones", str(int(campos[1])), retain=True)
                await self.mqtt.publish(f"{T_SENSOR}/errores", str(int(campos[2])), retain=True)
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
                reader, writer, via = await self.conectar()
            except OSError as e:
                # Apagado, fuera de alcance o sin emparejar. Se avisa una vez
                # por motivo, no cada 30 s mientras el teclado este apagado.
                if str(e) != ultimo_error:
                    log.info("sin teclado: %s", e)
                    ultimo_error = str(e)
                await asyncio.sleep(espera)
                espera = min(espera * 2, 30)       # apagado mucho rato: no insistir
                continue

            log.info("teclado enlazado por %s (%s)", via, puerto_usb() if via == "USB" else MAC)
            espera = 5
            ultimo_error = None
            self.writer, self.via = writer, via
            self.t_enlace, self.t_oido = time.monotonic(), None
            try:
                # "online" recién cuando el teclado contesta, no al conectar:
                # el 06-10-2026 el RFCOMM conectaba bien y del teclado no
                # llegaba nada (se soltó el cable que va al RXD del HC-06).
                await self.enviar_todo()
                await self.enviar("P,")
                while True:
                    crudo = await reader.readline()
                    if not crudo:
                        break
                    linea = crudo.decode("ascii", "replace").strip()
                    if linea and self.t_oido is None:
                        if self.mqtt:
                            await self.mqtt.publish(T_STATUS, "online", retain=True)
                        log.info("el teclado contesta" + (" de nuevo" if self.mudo else ""))
                        self.mudo = False
                    if linea:
                        self.t_oido = time.monotonic()
                        try:
                            await self.al_linea(linea)
                        except ValueError:
                            log.info("línea rara del teclado: %r", linea)
            except (OSError, ValueError) as e:
                log.info("enlace caído: %s", e)
            finally:
                self.writer = self.via = None
                for tarea in self.repeticiones.values():
                    tarea.cancel()
                self.armadas.clear()
                self.en_curso.clear()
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
        if self.modo not in self.cfg["modos"]:
            await self.cambiar_modo(self.nombres_modos()[0], avisar=False)
        await self.actualizar_mapa()
        log.info("mapa recargado (crc %02X)", crc_mapa(self.teclas))
        if self.mqtt:
            await self.publicar_discovery()
            await self.suscribir_luces()

    async def tarea_latido(self):
        vuelta = 0
        while True:
            await asyncio.sleep(LATIDO_S)
            vuelta += 1
            await self.recargar_mapa()
            await self.publicar_tele()       # por si venció lo pedido sin noticias de la tira
            # La cuenta se venció y el PC sigue vivo: Windows no se apagó
            # (algún programa lo frenó). La tecla vuelve a ser la de apagar.
            if self.apagando() and time.monotonic() > self.fin_apagado + 60:
                await self.terminar_apagado("venció sin que el PC se apagara")
            if not self.writer:
                continue
            if self.via == "Bluetooth" and puerto_usb():
                log.info("apareció el cable USB: me paso a él")
                self.writer.close()
                continue
            # Conectado no es lo mismo que hablando: si del teclado no llega
            # nada (manda S cada minuto), primero se le pregunta y después se
            # corta para reconectar. El log lo dice una vez por racha.
            callado = time.monotonic() - (self.t_oido or self.t_enlace)
            if callado > MUDO_S:
                if not self.mudo:
                    log.info("el teclado no contesta hace %d s por %s: reconecto%s", callado,
                             self.via, " (si sigue, revisar el cable de D7 al RXD del HC-06)"
                             if self.via == "Bluetooth" else "")
                    self.mudo = True
                self.writer.close()
                continue
            if callado > PING_S:
                await self.enviar("P,")
            if self.contraste() != self.contraste_enviado:
                self.contraste_enviado = self.contraste()
                await self.enviar("B,%d" % self.contraste_enviado)
            await self.enviar_latido()
            # La cuenta se recuerda cada tanto: si una línea se perdió, se corrige.
            if self.apagando() and vuelta % (CUENTA_S // LATIDO_S) == 0:
                await self.enviar(self.cuerpo_cuenta())


async def main():
    puente = Puente()
    log.info("puente del MK-16: USB %s, HC-06 %s canal %d, mapa %s (modos %s, crc %02X)",
             USB or ("CH340 en /dev/serial/by-id" if serial_asyncio else "sin pyserial-asyncio"),
             MAC, CANAL, MAPA, ", ".join(puente.nombres_modos()), crc_mapa(puente.teclas))
    await asyncio.gather(puente.tarea_mqtt(), puente.tarea_teclado(), puente.tarea_latido(),
                         puente.tarea_cuidar_teles())


if __name__ == "__main__":
    asyncio.run(main())
