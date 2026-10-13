#!/usr/bin/env python3
"""
pc_agente.py — este PC anuncia si esta encendido y obedece ordenes, por MQTT.

Viene de pc_presence.py, que solo anunciaba presencia. Ahora ademas escucha
comandos, para poder apagar el PC desde el HomeDeck o desde Home Assistant sin
levantarse del sillon.

PRESENCIA (lo de antes)
  - al conectar publica  labo/nodo/pc/estado = "online"  (retenido)
  - deja un Will = "offline" (retenido): el broker lo publica SOLO cuando este
    PC se apaga o pierde la red (~20 s en un corte duro, al toque si es limpio)

  Por que no por ping: tras "Apagar", Windows deja la placa respondiendo pings
  un buen rato (Inicio rapido + Wake-on-LAN), asi que HA tardaba >10 minutos en
  enterarse. El Last Will avisa en segundos y no depende de la IP del PC.

COMANDOS (lo nuevo)
  Se publican en  labo/nodo/pc/cmd  y se confirman en  labo/nodo/pc/ack.

    apagar     -> apaga con GRACIA_S segundos de aviso (Windows muestra su
                  cartel y deja cancelar)
    cancelar   -> aborta un apagado en curso
    bloquear   -> bloquea la sesion (pantalla de login)
    probar     -> NO hace nada: solo contesta por el ack. Sirve para verificar
                  el camino completo sin apagar el PC de verdad.
    volumen+  volumen-  silencio  play  siguiente  anterior
               -> teclas multimedia, como si vinieran de un teclado que las
                  tiene. Las usa el MK-16 en su modo Media.
    arriba  abajo  izquierda  derecha
               -> flechas, a la ventana que tenga el foco (en YouTube o VLC,
                  adelantar, retroceder y volumen del reproductor).
    pantalla  subtitulos
               -> las teclas F y C, que en YouTube (y la F en casi todos los
                  reproductores) ponen pantalla completa y subtitulos.

  El aviso de GRACIA_S no es decoracion: es la diferencia entre un toque
  accidental en una pantalla tactil y perder lo que estabas haciendo.

SEGURIDAD
  El topic de ordenes es el unico del home-lab que pide credenciales: el ACL
  del broker (mosquitto/acl) se las niega a los clientes anonimos. Las luces
  siguen abiertas dentro de la LAN a proposito -el peor caso es quedarse a
  oscuras-, pero apagar una maquina cuesta lo que esa persona estuviera
  haciendo, y eso merece una llave.

  Por eso, sin usuario y clave este agente ARRANCA IGUAL y sigue anunciando
  presencia, pero no recibe ordenes: el broker acepta la suscripcion y despues
  no le entrega nada, asi que el sintoma es silencio, no un error. Las
  credenciales se buscan como explica credenciales(); nunca van en el repo ni
  en la linea de comandos, que se ve entera en el Administrador de tareas.

UNA MAQUINA O VARIAS
  El mismo archivo sirve para cualquier PC de la casa; lo que cambia es su
  identidad, que se pasa por linea de comandos:

    pythonw pc_agente.py                          -> el PC de escritorio
    pythonw pc_agente.py --nodo note --nombre Note -> el notebook

  Sin --nodo se comporta como siempre (nodo "pc", dispositivo "PC escritorio"),
  asi que la instalacion existente no se entera del cambio.

Requisitos:  py -m pip install paho-mqtt
Arranque:    acceso directo en la carpeta de Inicio (ver instalar.ps1)
"""
import argparse
import json
import os
import socket
import subprocess
import sys
import tempfile
import time
import traceback

import paho.mqtt.client as mqtt

BROKER    = "192.168.1.104"    # Mosquitto del servidor (Mac mini)
PORT      = 1883
KEEPALIVE = 15                 # corte duro detectado en ~1.5x = ~22 s
GRACIA_S  = 20                 # aviso antes de apagar, cancelable
LOG_MAX   = 200000             # bytes de agente.log antes de rotarlo

# Version del agente, publicada retenida al conectar. Existe porque averiguar
# que copia corre en una maquina ajena costo dos rondas de diagnostico: el
# sintoma de un agente viejo -contesta "desconocido" a las ordenes nuevas- se
# parece demasiado a un problema de red o de permisos. Ahora se pregunta:
#   mosquitto_sub -h 127.0.0.1 -t "labo/nodo/+/version" -v -W 3
VERSION   = "2026-10-13"       # subirla al cambiar lo que el agente ENTIENDE

_ap = argparse.ArgumentParser(description="Agente del home-lab para este PC")
_ap.add_argument("--nodo", default="pc",
                 help="id corto en los topics: pc, note, ... (por defecto: pc)")
_ap.add_argument("--nombre", default=None,
                 help="nombre que se ve en Home Assistant")
ARGS = _ap.parse_args()

NODO   = ARGS.nodo
NOMBRE = ARGS.nombre or ("PC escritorio" if NODO == "pc" else NODO)

# El unique_id define QUE entidad es en HA. El nodo "pc" conserva el id
# historico (pc_escritorio) para no romper la automatizacion del apagado de la
# TV, que ya apunta a binary_sensor.pc_escritorio.
UID = "pc_escritorio" if NODO == "pc" else "pc_" + NODO

T_STATE = "labo/nodo/%s/estado" % NODO
T_CMD   = "labo/nodo/%s/cmd" % NODO
T_ACK   = "labo/nodo/%s/ack" % NODO
T_VER   = "labo/nodo/%s/version" % NODO

DEVICE = {"identifiers": [UID], "name": NOMBRE}

# Que hace cada comando. Agregar uno es agregar una fila: el resto (discovery,
# ack, validacion) sale solo.
# El apagado acepta una gracia a medida: "apagar:600" son diez minutos.
# La cuenta la lleva WINDOWS, no este agente: sobrevive a que el reloj se
# reinicie o se quede sin red, y "cancelar" la aborta en cualquier momento.
# Los limites existen para que un numero corrupto en el bus no se traduzca
# en un apagado instantaneo ni en uno dentro de tres meses.
GRACIA_MIN = 5
GRACIA_MAX = 3600

COMANDOS = {
    "apagar":   ["shutdown", "/s", "/t", str(GRACIA_S), "/c",
                 "Apagado pedido desde el home-lab"],
    "cancelar": ["shutdown", "/a"],
    "bloquear": ["rundll32.exe", "user32.dll,LockWorkStation"],
    "probar":   None,          # sin efecto, a proposito
}

# Teclas que el agente aprieta como si vinieran de un teclado que las tiene:
# las multimedia, las flechas y un par de letras de los reproductores. Andan porque el agente corre en la sesion del usuario (arranca al
# iniciar sesion), que es donde las escucha el reproductor que este sonando.
# Van por el mismo topic con llave que apagar: subirle el volumen a alguien a
# las 3 de la mañana tampoco es una travesura.
TECLAS = {
    "volumen+":  0xAF,   # VK_VOLUME_UP
    "volumen-":  0xAE,   # VK_VOLUME_DOWN
    "silencio":  0xAD,   # VK_VOLUME_MUTE
    "play":      0xB3,   # VK_MEDIA_PLAY_PAUSE
    "siguiente": 0xB0,   # VK_MEDIA_NEXT_TRACK
    "anterior":  0xB1,   # VK_MEDIA_PREV_TRACK
    "izquierda": 0x25,   # VK_LEFT
    "arriba":    0x26,   # VK_UP
    "derecha":   0x27,   # VK_RIGHT
    "abajo":     0x28,   # VK_DOWN
    "pantalla":  0x46,   # F: pantalla completa
    "subtitulos": 0x43,  # C: subtitulos en YouTube
}

# Las multimedia y las flechas son teclas "extendidas" (vienen de un bloque
# aparte del teclado) y se mandan con esa marca; las letras no. Una letra
# marcada como extendida a veces llega como otra cosa.
EXTENDIDAS = {0xAF, 0xAE, 0xAD, 0xB3, 0xB0, 0xB1, 0x25, 0x26, 0x27, 0x28}


def apretar(vk):
    """Una pulsacion de una tecla virtual: bajarla y soltarla."""
    import ctypes                           # solo Windows; en otro lado, AttributeError
    user32 = ctypes.windll.user32
    extendida = 0x1 if vk in EXTENDIDAS else 0       # KEYEVENTF_EXTENDEDKEY
    user32.keybd_event(vk, 0, extendida, 0)
    user32.keybd_event(vk, 0, extendida | 0x2, 0)   # ... | KEYEVENTF_KEYUP


# Botones que HA crea solo. El de apagar va con device_class "restart"... no:
# HA no tiene uno para apagar, asi que van sin clase y con icono propio.
BOTONES = [
    ("apagar",   "Apagar",           "mdi:power"),
    ("cancelar", "Cancelar apagado", "mdi:cancel"),
    ("bloquear", "Bloquear",         "mdi:lock"),
]


def publicar_discovery(cli):
    """Le dice a HA que entidades crear (retenido: sobrevive a reinicios)."""
    presencia = {
        "name": None,               # hereda el nombre del device y no duplica el id
        "unique_id": UID,
        "state_topic": T_STATE,
        "payload_on": "online",
        "payload_off": "offline",
        "device_class": "connectivity",
        "device": DEVICE,
    }
    cli.publish("homeassistant/binary_sensor/%s/config" % UID,
                json.dumps(presencia), qos=1, retain=True)

    for cmd, nombre, icono in BOTONES:
        boton = {
            "name": nombre,
            "unique_id": UID + "_" + cmd,
            "command_topic": T_CMD,
            "payload_press": cmd,
            "availability_topic": T_STATE,
            "payload_available": "online",
            "payload_not_available": "offline",
            "icon": icono,
            "device": DEVICE,
        }
        cli.publish("homeassistant/button/%s_%s/config" % (UID, cmd),
                    json.dumps(boton), qos=1, retain=True)


def log(*partes):
    """Deja rastro en agente.log, al lado del script.

    El agente arranca con pythonw.exe para no mostrar una consola negra en
    cada inicio de sesion, y eso tiene un precio: TODO lo que imprime se
    pierde. Cuando algo sale raro -una orden que no llega, un apagado que no
    se cancela- no queda ni una linea que mirar, y hay que reproducirlo a
    ciegas. Este archivo es esa linea.

    Se trunca solo al pasar LOG_MAX: un log que crece sin fin en el disco de
    alguien es una forma lenta de romperle la maquina.
    """
    linea = time.strftime("%Y-%m-%d %H:%M:%S") + " " + " ".join(str(p) for p in partes)
    print(linea, flush=True)
    try:
        ruta = os.path.join(os.path.dirname(os.path.abspath(__file__)), "agente.log")
        if os.path.exists(ruta) and os.path.getsize(ruta) > LOG_MAX:
            os.replace(ruta, ruta + ".1")
        with open(ruta, "a", encoding="utf-8") as f:
            f.write(linea + "\n")
    except OSError as e:
        # Sin disco o sin permisos el agente sigue andando igual, pero deja
        # rastro en otro lado: el 09-10-2026 un agente arrancado con Windows
        # no escribio nada aca y costo mucho saber que estaba pasando.
        try:
            with open(os.path.join(tempfile.gettempdir(), "homelab-agente.log"), "a",
                      encoding="utf-8") as f:
                f.write("%s (agente.log fallo: %s)\n" % (linea, e))
        except OSError:
            pass


def on_connect(client, userdata, flags, reason_code=0, properties=None):
    # firma compatible con paho 1.x (4 args) y 2.x (5 args)
    log("conectado al broker:", reason_code, "| nodo:", NODO)
    publicar_discovery(client)
    client.publish(T_STATE, "online", qos=1, retain=True)
    client.publish(T_VER, VERSION, qos=1, retain=True)
    client.subscribe(T_CMD, qos=1)


def on_message(client, userdata, msg):
    cmd = msg.payload.decode(errors="replace").strip().lower()
    log("orden recibida:", cmd)

    # "apagar:600" = apagar dentro de diez minutos; "apagar" a secas usa
    # GRACIA_S. El ack sigue siendo "apagar:ok" y no "apagar:600:ok": hay
    # automatizaciones de HA enganchadas a ese texto exacto, y el numero no
    # les aporta nada.
    nombre, _, arg = cmd.partition(":")
    if nombre in TECLAS and not arg:
        try:
            apretar(TECLAS[nombre])
            client.publish(T_ACK, nombre + ":ok", qos=1)
        except (OSError, AttributeError) as e:
            log("fallo %s: %s" % (nombre, e))
            client.publish(T_ACK, nombre + ":error", qos=1)
        return

    if nombre == "apagar" and arg:
        try:
            segundos = max(GRACIA_MIN, min(GRACIA_MAX, int(arg)))
        except ValueError:
            log("gracia invalida:", arg)
            client.publish(T_ACK, "desconocido:" + cmd, qos=1)
            return
        accion = ["shutdown", "/s", "/t", str(segundos), "/c",
                  "Apagado pedido desde el home-lab"]
    elif nombre in COMANDOS and not arg:
        accion = COMANDOS[nombre]
    else:
        log("comando desconocido:", cmd)
        client.publish(T_ACK, "desconocido:" + cmd, qos=1)
        return

    cmd = nombre      # el ack lleva el nombre, sin el numero
    if accion is None:                       # "probar"
        client.publish(T_ACK, "probar:ok", qos=1)
        return

    try:
        # creationflags evita que aparezca una ventana negra un instante.
        # check=False y no True: lo que interesa es el CODIGO y el mensaje
        # que devuelve shutdown.exe, no una excepcion sin detalle. Windows
        # explica sus negativas ahi ("no hay ningun apagado en curso",
        # "ya hay un apagado programado") y sin capturarlas se perdian.
        r = subprocess.run(accion, check=False, capture_output=True,
                           text=True, errors="replace",
                           creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
        salida = " ".join((r.stdout or "").split()) + " " + " ".join((r.stderr or "").split())
        log("%s: %s -> codigo %d %s" % (cmd, " ".join(accion), r.returncode, salida.strip()))
        client.publish(T_ACK, "%s:%s" % (cmd, "ok" if r.returncode == 0 else "error"), qos=1)
    except OSError as e:
        log("fallo %s: %s" % (cmd, e))
        client.publish(T_ACK, "%s:error" % cmd, qos=1)


def credenciales():
    """Usuario y clave del broker, o (None, None) para conectar anonimo.

    Se buscan en tres lugares, en este orden:

      1. las variables de entorno HOMELAB_MQTT_USER / HOMELAB_MQTT_PASS
      2. mqtt.env al lado de este script
      3. mqtt.env en la carpeta homelab de %LOCALAPPDATA% (la que usa instalar.ps1)

    El archivo tiene dos lineas:

        usuario=fleet
        clave=la-que-sea

    Vive fuera del repo a proposito: asi la clave queda en una sola maquina y
    no hay forma de versionarla sin querer. Tampoco va por linea de comandos,
    que se ve entera en el Administrador de tareas.
    """
    usuario = os.environ.get("HOMELAB_MQTT_USER")
    if usuario:
        return usuario, os.environ.get("HOMELAB_MQTT_PASS")

    rutas = [os.path.join(os.path.dirname(os.path.abspath(__file__)), "mqtt.env")]
    local = os.environ.get("LOCALAPPDATA")
    if local:
        rutas.append(os.path.join(local, "homelab", "mqtt.env"))

    for ruta in rutas:
        try:
            with open(ruta, encoding="utf-8-sig") as f:
                datos = {}
                for linea in f:
                    if "=" in linea and not linea.lstrip().startswith("#"):
                        k, _, v = linea.partition("=")
                        datos[k.strip().lower()] = v.strip()
            if datos.get("usuario"):
                return datos["usuario"], datos.get("clave")
        except OSError:
            continue
    return None, None


def make_client():
    cid = "%s-%s" % (NODO, socket.gethostname())
    try:  # paho-mqtt 2.x
        return mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=cid)
    except (AttributeError, TypeError):  # paho-mqtt 1.x
        return mqtt.Client(client_id=cid)


def main():
    """Si algo hace caer al agente, el error queda en agente.log: con pythonw no
    hay consola, y una excepcion sin atrapar desaparece sin dejar nada."""
    try:
        correr()
    except Exception:
        log("el agente se cayo:\n" + traceback.format_exc())
        raise


def correr():
    if not sys.platform.startswith("win"):
        print("Este agente usa comandos de Windows (shutdown, rundll32).")
    log("arranca el agente", VERSION, "| nodo:", NODO, "| gracia:", GRACIA_S, "s",
        "| pid:", os.getpid(), "| python:", sys.executable)
    cli = make_client()
    usuario, clave = credenciales()
    if usuario:
        cli.username_pw_set(usuario, clave)
    else:
        print("sin credenciales: se anuncia, pero no va a recibir ordenes",
              flush=True)
    cli.on_connect = on_connect
    cli.on_message = on_message
    # el "aviso de muerte": queda armado en el broker y se dispara al desconectar
    cli.will_set(T_STATE, "offline", qos=1, retain=True)
    # connect_async y no connect: con el servidor apagado (o la red todavia sin
    # levantar al iniciar sesion) connect() lanza TimeoutError y el agente se
    # moria en silencio. Paso el 13-10-2026. Asi, loop_forever reintenta hasta
    # que el broker aparezca.
    cli.connect_async(BROKER, PORT, keepalive=KEEPALIVE)
    cli.loop_forever(retry_first_connection=True)   # reconecta solo


if __name__ == "__main__":
    main()
