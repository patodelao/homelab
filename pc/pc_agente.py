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

PANTALLAS
  Publica, retenido, que monitores tiene conectados el PC:
    labo/nodo/pc/pantallas = "GSM5C1A,SAM0AD2"
  por el codigo de su EDID (fabricante y modelo). Una salida del PC va a un
  switch HDMI de boton que elige entre la Samsung (SAM0AD2) y la Sony
  (SNY5803): lo que aparece ahi es la posicion del switch, este la tele
  prendida o no (Windows lee el EDID igual con la tele en reposo). El puente
  del teclado lo usa para prender, al arrancar el PC, solo la tele que de
  verdad va a recibir la imagen. Se mira cada PANTALLAS_S segundos y se
  publica al cambiar, y siempre antes del "online".

  Y si les manda imagen:
    labo/nodo/pc/imagen = "ON" / "OFF"
  OFF es cuando Windows apaga las pantallas por inactividad (bloqueado un rato,
  o el plan de energia). Con una pelicula sigue en ON aunque nadie toque nada.
  El puente del teclado prende la Samsung cuando vuelve. Ver escuchar_imagen.

MONITOR DE RECURSOS
  Lo del Administrador de tareas, mas los FPS, para la pantalla Rendimiento
  del HomeDeck:
    labo/nodo/pc/monitor      <- JSON cada MON_PASO_S, solo mientras alguien mira
    labo/nodo/pc/monitor/ver  -> "alguien esta mirando" (el HomeDeck, cada 5 s)
  Medir la GPU no es gratis y nadie mira el monitor el 99 % del tiempo, asi
  que sin pedidos no se mide nada. Todo sale de Windows sin dependencias ni
  administrador: los contadores de rendimiento (PDH, los mismos del
  Administrador de tareas) para CPU y GPU, el disco, la red y los procesos
  preguntados directo a Windows, DXGI para el nombre y la memoria de la GPU, y
  D3DKMT para su temperatura. Los FPS los cuenta RivaTuner Statistics Server
  (RTSS), si esta abierto: Windows no los expone, y RTSS los deja en memoria
  compartida para quien quiera leerlos. Ver Monitor.

SEGURIDAD
  El topic de ordenes es el unico del home-lab que pide credenciales: el ACL
  del broker (servidor/mosquitto/acl) se las niega a los clientes anonimos. Las luces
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
import ctypes
import hashlib
import hmac
import json
import os
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
import traceback
import uuid
from ctypes import wintypes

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
VERSION   = "2027-01-01"      # subirla al cambiar lo que el agente ENTIENDE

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
T_PANT  = "labo/nodo/%s/pantallas" % NODO
T_IMAGEN = "labo/nodo/%s/imagen" % NODO      # OFF si Windows apago las pantallas (retenido)
T_LOCK  = "labo/nodo/%s/bloqueado" % NODO    # ON si la sesion esta bloqueada (retenido)
T_UNLOCK = "labo/nodo/%s/desbloquear" % NODO  # pedido firmado "<epoch>:<hmac>"
T_MON   = "labo/nodo/%s/monitor" % NODO      # recursos, JSON (ver Monitor)
T_MON_VER = "labo/nodo/%s/monitor/ver" % NODO  # alguien esta mirando

MON_PASO_S    = 1.0            # cada cuanto se mide mientras alguien mira
MON_MIRANDO_S = 12             # sin un "ver" en este tiempo, se deja de medir

# El modo juego (ver vigilar_juego): el juego al frente, o "ninguno" (retenido).
T_JUEGO = "labo/nodo/%s/juego" % NODO
# La cuenta regresiva de un apagado, retenida: "<epoch en que se apaga>:<gracia>"
# mientras corre, y vacio (o sea, borrado del broker) si no hay ninguna. El ack
# solo dice "apagar:ok", sin el numero, y le llega solo a quien estaba
# escuchando en ese momento: con esto el HomeDeck muestra la cuenta real aunque
# el apagado lo haya pedido HA, con una gracia a medida, o aunque el reloj se
# haya reiniciado a la mitad. El reloj se pone en hora por SNTP, igual que este PC.
T_APAGADO = "labo/nodo/%s/apagado" % NODO
_apagado = {"fin": 0, "gracia": 0}
JUEGO_NINGUNO   = "ninguno"     # y no "": un retenido vacio se borra del broker
JUEGO_PASO_S    = 2             # cada cuanto se mira RTSS
JUEGO_EMPIEZA_S = 6             # tanto al frente para contar como juego
JUEGO_TERMINA_S = 20            # tanto sin juego al frente para darlo por terminado
# RTSS engancha tambien lo que dibuja con la GPU, y a esto le cuenta cuadros
# sin que sea un juego. En minusculas, sin el .exe.
NO_SON_JUEGOS = {"chrome", "msedge", "firefox", "opera", "brave", "discord",
                 "spotify", "code", "obs64", "explorer", "steamwebhelper",
                 "epicgameslauncher", "battle.net", "riotclientux"}

VIGILAR_S   = 2                # cada cuanto se miran pantallas y bloqueo
UNLOCK_VIGENCIA_S = 30         # antiguedad maxima del pedido de desbloqueo
UNLOCK_FUTURO_S   = 60         # tolerancia a relojes desfasados

# La misma clave que lee pc/guardia.py para dejar entrar a la sesion. Con ella
# se firma tambien el desbloqueo, con otro texto ("pc:desbloquear:..."), asi un
# permiso de entrada capturado no sirve para desbloquear. Sin la clave, el
# agente anuncia el bloqueo igual pero no desbloquea.
F_CLAVE  = os.path.join(os.path.dirname(os.path.abspath(__file__)), "permiso.key")
F_ULTIMO_UNLOCK = os.path.join(os.path.dirname(os.path.abspath(__file__)), "permiso.unlock.ultimo")

# El desbloqueo de verdad lo hace una tarea de Windows que corre como SYSTEM
# (la crea instalar-inicio.ps1): reconecta la sesion a la consola sin pedir el
# PIN, igual que el autologon del arranque. El agente, que corre como el
# usuario y no puede hacerlo, solo deja un evento que dispara esa tarea.
EVENTO_FUENTE = "HomeLab"
EVENTO_DESBLOQUEO = 1000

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
    cli.publish("homeassistant/binary_sensor/%s_bloqueado/config" % UID,
                json.dumps({"name": "%s bloqueado" % NOMBRE, "unique_id": "%s_bloqueado" % UID,
                            "state_topic": T_LOCK, "payload_on": "ON", "payload_off": "OFF",
                            "icon": "mdi:lock", "device": DEVICE}), qos=1, retain=True)
    cli.publish("homeassistant/binary_sensor/%s/config" % UID,
                json.dumps(presencia), qos=1, retain=True)
    # "Jugando" a secas: HA le antepone el nombre del dispositivo. Y el
    # entity_id fijo, porque HA 2026 lo arma con el area delante: salio
    # binary_sensor.pieza_pc_escritorio_pc_escritorio_jugando (01-11-2026).
    cli.publish("homeassistant/binary_sensor/%s_jugando/config" % UID,
                json.dumps({"name": "Jugando", "unique_id": "%s_jugando" % UID,
                            "default_entity_id": "binary_sensor.%s_jugando" % UID,
                            "state_topic": T_JUEGO,
                            "value_template": "{{ 'OFF' if value in ('', '%s') else 'ON' }}"
                                              % JUEGO_NINGUNO,
                            "availability_topic": T_STATE,
                            "payload_available": "online", "payload_not_available": "offline",
                            "icon": "mdi:gamepad-variant", "device": DEVICE}),
                qos=1, retain=True)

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


class _Pantalla(ctypes.Structure):
    """DISPLAY_DEVICEW de la API de Windows."""
    _fields_ = [("cb", wintypes.DWORD), ("DeviceName", wintypes.WCHAR * 32),
                ("DeviceString", wintypes.WCHAR * 128), ("StateFlags", wintypes.DWORD),
                ("DeviceID", wintypes.WCHAR * 128), ("DeviceKey", wintypes.WCHAR * 128)]


def pantallas():
    """Los monitores conectados, por el codigo de su EDID ("SAM0AD2"), ordenados.
    EnumDisplayDevices y no WMI ni PowerShell: no lanza procesos, asi que se
    puede mirar cada pocos segundos. [] fuera de Windows."""
    try:
        user32 = ctypes.windll.user32
    except AttributeError:
        return []
    codigos = set()
    i = 0
    while True:
        salida = _Pantalla()
        salida.cb = ctypes.sizeof(salida)
        if not user32.EnumDisplayDevicesW(None, i, ctypes.byref(salida), 0):
            break
        i += 1
        j = 0
        while True:
            monitor = _Pantalla()
            monitor.cb = ctypes.sizeof(monitor)
            if not user32.EnumDisplayDevicesW(salida.DeviceName, j, ctypes.byref(monitor), 0):
                break
            j += 1
            # ACTIVE (1) o ATTACHED (2): conectado, aunque Windows no le
            # extienda el escritorio. "MONITOR\SAM0AD2\{...}\0003"
            partes = monitor.DeviceID.split("\\")
            if monitor.StateFlags & 0x3 and len(partes) > 1:
                codigos.add(partes[1])
    return sorted(codigos)


_pantallas = {"publicadas": None}


def publicar_pantallas(client, forzar=False):
    actual = ",".join(pantallas())
    antes = _pantallas["publicadas"]
    if forzar or actual != antes:
        if antes is not None and actual != antes:
            log("pantallas:", actual or "(ninguna)")
        _pantallas["publicadas"] = actual
        client.publish(T_PANT, actual, qos=1, retain=True)


def vigilar(client):
    """Hilo aparte: ni el switch HDMI (un boton) ni el bloqueo avisan por si
    solos, asi que se miran cada VIGILAR_S y se publican al cambiar."""
    while True:
        time.sleep(VIGILAR_S)
        try:
            publicar_pantallas(client)
            publicar_imagen(client)
            publicar_bloqueo(client)
        except Exception as e:            # que un error aca no tumbe al agente
            log("vigilar: error", repr(e))


class _GUID(ctypes.Structure):
    _fields_ = [("a", ctypes.c_uint32), ("b", ctypes.c_uint16),
                ("c", ctypes.c_uint16), ("d", ctypes.c_ubyte * 8)]


class _POWERBROADCAST_SETTING(ctypes.Structure):
    _fields_ = [("PowerSetting", _GUID), ("DataLength", ctypes.c_uint32),
                ("Data", ctypes.c_uint32)]


# GUID_CONSOLE_DISPLAY_STATE: 0 apagadas, 1 prendidas, 2 atenuadas
_GUID_IMAGEN = _GUID(0x6fe69556, 0x704a, 0x47a0,
                     (ctypes.c_ubyte * 8)(0x8f, 0x24, 0xc2, 0x8d, 0x93, 0x6f, 0xda, 0x47))
PBT_POWERSETTINGCHANGE = 0x8013
DEVICE_NOTIFY_CALLBACK = 2

# "actual" es None hasta que Windows avise. "registro" guarda vivos el callback
# y su estructura: si Python los recolecta, Windows llama a memoria liberada.
_imagen = {"actual": None, "publicada": None, "registro": None}


def _al_cambiar_imagen(_contexto, tipo, datos):
    """Corre en un hilo de Windows: solo anota, publica vigilar()."""
    if tipo == PBT_POWERSETTINGCHANGE and datos:
        aviso = ctypes.cast(datos, ctypes.POINTER(_POWERBROADCAST_SETTING)).contents
        _imagen["actual"] = aviso.Data != 0
    return 0


def escuchar_imagen():
    """Le pide a Windows que avise cuando apaga o prende las pantallas. Avisa
    tambien el estado de ese momento, al registrarse. Con callback y no con
    mensajes: el agente no tiene ventana."""
    try:
        registrar = ctypes.windll.powrprof.PowerSettingRegisterNotification
    except AttributeError:
        return
    tipo = ctypes.WINFUNCTYPE(ctypes.c_uint32, ctypes.c_void_p, ctypes.c_uint32, ctypes.c_void_p)

    class Parametros(ctypes.Structure):
        _fields_ = [("Callback", tipo), ("Context", ctypes.c_void_p)]

    parametros = Parametros(tipo(_al_cambiar_imagen), None)
    manija = ctypes.c_void_p()
    registrar.argtypes = [ctypes.POINTER(_GUID), wintypes.DWORD, ctypes.c_void_p,
                          ctypes.POINTER(ctypes.c_void_p)]
    registrar.restype = wintypes.DWORD
    _imagen["registro"] = (parametros, manija)
    error = registrar(ctypes.byref(_GUID_IMAGEN), DEVICE_NOTIFY_CALLBACK,
                      ctypes.byref(parametros), ctypes.byref(manija))
    if error:
        log("imagen: Windows no acepto el aviso, error", error)


def publicar_imagen(client, forzar=False):
    actual = _imagen["actual"]
    if actual is None:
        return
    if forzar or actual != _imagen["publicada"]:
        if actual != _imagen["publicada"]:
            log("imagen", "prendida" if actual else "apagada")
        _imagen["publicada"] = actual
        client.publish(T_IMAGEN, "ON" if actual else "OFF", qos=1, retain=True)


class _WTSINFOEX_L1(ctypes.Structure):
    _fields_ = [("SessionId", wintypes.ULONG), ("SessionState", ctypes.c_int),
                ("SessionFlags", wintypes.LONG), ("WinStationName", wintypes.WCHAR * 33),
                ("UserName", wintypes.WCHAR * 21), ("DomainName", wintypes.WCHAR * 18),
                ("LogonTime", ctypes.c_longlong), ("ConnectTime", ctypes.c_longlong),
                ("DisconnectTime", ctypes.c_longlong), ("LastInputTime", ctypes.c_longlong),
                ("CurrentTime", ctypes.c_longlong), ("IncomingBytes", wintypes.DWORD),
                ("OutgoingBytes", wintypes.DWORD), ("IncomingFrames", wintypes.DWORD),
                ("OutgoingFrames", wintypes.DWORD), ("IncomingCompressedBytes", wintypes.DWORD),
                ("OutgoingCompressedBytes", wintypes.DWORD)]


class _WTSINFOEX(ctypes.Structure):
    class _U(ctypes.Union):
        _fields_ = [("L1", _WTSINFOEX_L1)]
    _fields_ = [("Level", wintypes.DWORD), ("Data", _U)]


def estado_sesion():
    """(bloqueada, sesion): bloqueada True/False/None, y el id de sesion para
    la tarea de desbloqueo. SessionFlags 0 = bloqueada, 1 = desbloqueada."""
    try:
        wts = ctypes.windll.wtsapi32
    except AttributeError:
        return None, None
    buf = ctypes.POINTER(_WTSINFOEX)()
    n = wintypes.DWORD()
    # WTS_CURRENT_SERVER(0), WTS_CURRENT_SESSION(-1), WTSSessionInfoEx(25)
    if not wts.WTSQuerySessionInformationW(0, -1, 25, ctypes.byref(buf), ctypes.byref(n)):
        return None, None
    try:
        ex = buf.contents
        if ex.Level != 1:
            return None, ex.Data.L1.SessionId
        flags = ex.Data.L1.SessionFlags
        bloqueada = True if flags == 0 else (False if flags == 1 else None)
        return bloqueada, ex.Data.L1.SessionId
    finally:
        wts.WTSFreeMemory(buf)


_bloqueo = {"publicado": None}


def publicar_bloqueo(client, forzar=False):
    bloqueada, _ = estado_sesion()
    if bloqueada is None:
        return
    estado = "ON" if bloqueada else "OFF"
    if forzar or estado != _bloqueo["publicado"]:
        if _bloqueo["publicado"] is not None and estado != _bloqueo["publicado"]:
            log("sesion", "bloqueada" if bloqueada else "desbloqueada")
        _bloqueo["publicado"] = estado
        client.publish(T_LOCK, estado, qos=1, retain=True)


# --- Monitor de recursos -----------------------------------------------------

class _PdhValor(ctypes.Structure):
    # PDH_FMT_COUNTERVALUE: el estado y, alineado a 8, la union con el valor
    _fields_ = [("estado", wintypes.DWORD), ("valor", ctypes.c_double)]


class _PdhItem(ctypes.Structure):
    _fields_ = [("nombre", wintypes.LPWSTR), ("v", _PdhValor)]


_PDH_FMT = 0x00000200 | 0x00008000      # PDH_FMT_DOUBLE | PDH_FMT_NOCAP100
_PDH_MORE_DATA = 0x800007D2
_PDH_VALIDO = (0, 1)                    # PDH_CSTATUS_VALID_DATA, _NEW_DATA


class Contadores:
    """Los contadores de rendimiento de Windows (PDH): los mismos que lee el
    Administrador de tareas, con ctypes sobre pdh.dll y sin administrador.
    Los de tasa (% de uso, bytes/s) se calculan entre dos medir(), asi que el
    primero de todos todavia no tiene valor."""

    def __init__(self):
        self.pdh = ctypes.WinDLL("pdh")
        self.q = wintypes.HANDLE()
        if self.pdh.PdhOpenQueryW(None, 0, ctypes.byref(self.q)) != 0:
            raise OSError("PdhOpenQuery fallo")
        self.c = {}

    def agregar(self, nombre, *rutas):
        """La primera ruta que exista. Las que no, se ignoran: un contador que
        falta (una version de Windows sin el) deja ese dato vacio, nada mas."""
        for ruta in rutas:
            h = wintypes.HANDLE()
            if self.pdh.PdhAddEnglishCounterW(self.q, ruta, 0, ctypes.byref(h)) == 0:
                self.c[nombre] = h
                return

    def medir(self):
        self.pdh.PdhCollectQueryData(self.q)

    def uno(self, nombre):
        h = self.c.get(nombre)
        if h is None:
            return None
        v = _PdhValor()
        if self.pdh.PdhGetFormattedCounterValue(h, _PDH_FMT, None, ctypes.byref(v)) != 0:
            return None
        return v.valor if v.estado in _PDH_VALIDO else None

    def varios(self, nombre):
        """{instancia: valor} de un contador con comodin (*)."""
        h = self.c.get(nombre)
        if h is None:
            return {}
        tam, n = wintypes.DWORD(0), wintypes.DWORD(0)
        r = self.pdh.PdhGetFormattedCounterArrayW(h, _PDH_FMT, ctypes.byref(tam),
                                                  ctypes.byref(n), None)
        if r & 0xFFFFFFFF != _PDH_MORE_DATA:
            return {}
        buf = ctypes.create_string_buffer(tam.value)
        if self.pdh.PdhGetFormattedCounterArrayW(h, _PDH_FMT, ctypes.byref(tam),
                                                 ctypes.byref(n), buf) != 0:
            return {}
        items = ctypes.cast(buf, ctypes.POINTER(_PdhItem))
        return {items[i].nombre: items[i].v.valor for i in range(n.value)
                if items[i].v.estado in _PDH_VALIDO}


class _LUID(ctypes.Structure):
    _fields_ = [("Low", wintypes.DWORD), ("High", wintypes.LONG)]


class _DXGI_ADAPTER_DESC1(ctypes.Structure):
    _fields_ = [("Description", wintypes.WCHAR * 128), ("VendorId", wintypes.UINT),
                ("DeviceId", wintypes.UINT), ("SubSysId", wintypes.UINT),
                ("Revision", wintypes.UINT), ("DedicatedVideoMemory", ctypes.c_size_t),
                ("DedicatedSystemMemory", ctypes.c_size_t),
                ("SharedSystemMemory", ctypes.c_size_t), ("AdapterLuid", _LUID),
                ("Flags", wintypes.UINT)]


def _metodo(obj, indice, restype, *argtypes):
    """Un metodo de un objeto COM, por su lugar en la vtable."""
    vtbl = ctypes.cast(obj, ctypes.POINTER(ctypes.POINTER(ctypes.c_void_p))).contents
    return ctypes.WINFUNCTYPE(restype, ctypes.c_void_p, *argtypes)(vtbl[indice])


def tarjeta_de_video():
    """(nombre, luid, memoria propia en bytes) de la GPU con mas memoria
    propia, que en un PC con tarjeta es la de los juegos y no la integrada.
    None si DXGI no contesta."""
    iid = (ctypes.c_ubyte * 16).from_buffer_copy(
        uuid.UUID("770aae78-f26f-4dba-a829-253c83d1b387").bytes_le)  # IDXGIFactory1
    fab = ctypes.c_void_p()
    if ctypes.WinDLL("dxgi").CreateDXGIFactory1(ctypes.byref(iid), ctypes.byref(fab)) != 0:
        return None
    mejor = None
    try:
        # vtable: IUnknown 0-2, IDXGIObject 3-6, IDXGIFactory 7-11, EnumAdapters1 12
        enum1 = _metodo(fab, 12, ctypes.c_long, wintypes.UINT, ctypes.POINTER(ctypes.c_void_p))
        i = 0
        while True:
            ad = ctypes.c_void_p()
            if enum1(fab, i, ctypes.byref(ad)) != 0:      # DXGI_ERROR_NOT_FOUND: no hay mas
                break
            try:
                # IDXGIAdapter: EnumOutputs 7, GetDesc 8, CheckInterfaceSupport 9; GetDesc1 10
                d = _DXGI_ADAPTER_DESC1()
                ok = _metodo(ad, 10, ctypes.c_long, ctypes.POINTER(_DXGI_ADAPTER_DESC1))(
                    ad, ctypes.byref(d)) == 0
                if ok and not d.Flags & 2:                # 2 = adaptador por software
                    if mejor is None or d.DedicatedVideoMemory > mejor[2]:
                        # Sin la marca ni los (R): en el reloj entran
                        # "GeForce RTX 4070" o "Radeon RX 7800 XT", no mas.
                        nombre = d.Description
                        for sobra in ("NVIDIA ", "AMD ", "(R)", "(TM)", "(tm)"):
                            nombre = nombre.replace(sobra, "")
                        mejor = (" ".join(nombre.split()),
                                 (d.AdapterLuid.High & 0xFFFFFFFF, d.AdapterLuid.Low),
                                 d.DedicatedVideoMemory)
            finally:
                _metodo(ad, 2, wintypes.ULONG)(ad)        # Release
            i += 1
    finally:
        _metodo(fab, 2, wintypes.ULONG)(fab)
    return mejor


class _D3DKMT_ABRIR(ctypes.Structure):           # D3DKMT_OPENADAPTERFROMLUID
    _fields_ = [("AdapterLuid", _LUID), ("hAdapter", wintypes.UINT)]


class _D3DKMT_CONSULTA(ctypes.Structure):        # D3DKMT_QUERYADAPTERINFO
    _fields_ = [("hAdapter", wintypes.UINT), ("Type", ctypes.c_int),
                ("pPrivateDriverData", ctypes.c_void_p),
                ("PrivateDriverDataSize", wintypes.UINT)]


class _D3DKMT_PERFDATA(ctypes.Structure):        # D3DKMT_ADAPTER_PERFDATA
    _fields_ = [("PhysicalAdapterIndex", ctypes.c_uint32),
                ("MemoryFrequency", ctypes.c_uint64), ("MaxMemoryFrequency", ctypes.c_uint64),
                ("MaxMemoryFrequencyOC", ctypes.c_uint64), ("MemoryBandwidth", ctypes.c_uint64),
                ("PCIEBandwidth", ctypes.c_uint64), ("FanRPM", ctypes.c_ulong),
                ("Power", ctypes.c_ulong), ("Temperature", ctypes.c_ulong),
                ("PowerStateOverride", ctypes.c_ubyte)]


_KMTQAITYPE_ADAPTERPERFDATA = 62


class _MEMORYSTATUSEX(ctypes.Structure):
    _fields_ = [("dwLength", wintypes.DWORD), ("dwMemoryLoad", wintypes.DWORD),
                ("ullTotalPhys", ctypes.c_uint64), ("ullAvailPhys", ctypes.c_uint64),
                ("ullTotalPageFile", ctypes.c_uint64), ("ullAvailPageFile", ctypes.c_uint64),
                ("ullTotalVirtual", ctypes.c_uint64), ("ullAvailVirtual", ctypes.c_uint64),
                ("ullAvailExtendedVirtual", ctypes.c_uint64)]


# IOCTL_DISK_PERFORMANCE: lo que lleva acumulado un disco. El "tiempo activo"
# del Administrador de tareas sale de dos lecturas: 1 - inactivo / transcurrido
# (IdleTime y QueryTime, los dos en unidades de 100 ns).
class _DISK_PERFORMANCE(ctypes.Structure):
    _fields_ = [("BytesRead", ctypes.c_int64), ("BytesWritten", ctypes.c_int64),
                ("ReadTime", ctypes.c_int64), ("WriteTime", ctypes.c_int64),
                ("IdleTime", ctypes.c_int64), ("ReadCount", wintypes.DWORD),
                ("WriteCount", wintypes.DWORD), ("QueueDepth", wintypes.DWORD),
                ("SplitCount", wintypes.DWORD), ("QueryTime", ctypes.c_int64),
                ("StorageDeviceNumber", wintypes.DWORD),
                ("StorageManagerName", wintypes.WCHAR * 8)]


_IOCTL_DISK_PERFORMANCE = 0x00070020


# MIB_IF_ROW2, una por interfaz de red (GetIfTable2). Solo se usan el tipo y
# los bytes de entrada y salida; el resto esta para que mida 1352 bytes, que
# es lo que avanza la tabla de una fila a la siguiente.
class _MIB_IF_ROW2(ctypes.Structure):
    _fields_ = ([("InterfaceLuid", ctypes.c_uint64), ("InterfaceIndex", wintypes.ULONG),
                 ("InterfaceGuid", ctypes.c_ubyte * 16), ("Alias", wintypes.WCHAR * 257),
                 ("Description", wintypes.WCHAR * 257), ("PhysicalAddressLength", wintypes.ULONG),
                 ("PhysicalAddresses", ctypes.c_ubyte * 64), ("Mtu", wintypes.ULONG),
                 ("Type", wintypes.ULONG), ("_tipos", ctypes.c_int * 5),
                 ("Flags", ctypes.c_ubyte), ("_estados", ctypes.c_int * 3),
                 ("NetworkGuid", ctypes.c_ubyte * 16), ("ConnectionType", ctypes.c_int),
                 ("TransmitLinkSpeed", ctypes.c_uint64), ("ReceiveLinkSpeed", ctypes.c_uint64),
                 ("InOctets", ctypes.c_uint64)]
                + [("_entrada%d" % i, ctypes.c_uint64) for i in range(8)]
                + [("OutOctets", ctypes.c_uint64)]
                + [("_salida%d" % i, ctypes.c_uint64) for i in range(8)])


_IF_TYPE_LOOPBACK = 24


# RTSS deja sus cuentas en esta memoria compartida. Cabecera: firma "RTSS",
# version, tamano y desplazamiento de las entradas de apps, cuantas hay. Cada
# entrada: pid, nombre (260), flags, y el periodo que mide: inicio, fin (ms) y
# cuadros dentro de el. Los FPS son cuadros / periodo.
_RTSS_MAPA = "RTSSSharedMemoryV2"
_RTSS_FIRMA = 0x52545353


def _kernel32():
    """kernel32 con los prototipos de lo que se usa aca: sin restype, ctypes
    corta a 32 bits los punteros que devuelven las funciones de memoria."""
    k32 = ctypes.windll.kernel32
    k32.GetTickCount64.restype = ctypes.c_uint64
    k32.OpenFileMappingW.restype = ctypes.c_void_p
    k32.OpenFileMappingW.argtypes = [wintypes.DWORD, wintypes.BOOL, wintypes.LPCWSTR]
    k32.MapViewOfFile.restype = ctypes.c_void_p
    k32.MapViewOfFile.argtypes = [ctypes.c_void_p, wintypes.DWORD, wintypes.DWORD,
                                  wintypes.DWORD, ctypes.c_size_t]
    k32.UnmapViewOfFile.argtypes = [ctypes.c_void_p]
    k32.CloseHandle.argtypes = [ctypes.c_void_p]
    return k32


def rtss_al_frente(k32):
    """(fps, app) de la ventana que esta al frente, segun RTSS. (None, None)
    si no hay nada al frente que RTSS mida; False si RTSS no esta abierto.
    Lo usan el monitor y vigilar_juego: leer la memoria de RTSS no cuesta nada."""
    h = k32.OpenFileMappingW(4, False, _RTSS_MAPA)      # FILE_MAP_READ
    if not h:
        return False
    try:
        p = k32.MapViewOfFile(h, 4, 0, 0, 0)
        if not p:
            return False
        try:
            firma, _ver, tam, desde, cuantas = struct.unpack_from("<5I", ctypes.string_at(p, 20))
            if firma != _RTSS_FIRMA or tam < 284:
                return False               # "DEAD": RTSS se esta cerrando
            hwnd = ctypes.windll.user32.GetForegroundWindow()
            pid = wintypes.DWORD()
            ctypes.windll.user32.GetWindowThreadProcessId(hwnd, ctypes.byref(pid))
            for i in range(min(cuantas, 256)):
                e = ctypes.string_at(p + desde + i * tam, 284)
                if struct.unpack_from("<I", e, 0)[0] != pid.value or not pid.value:
                    continue
                t0, t1, cuadros = struct.unpack_from("<3I", e, 268)
                if t1 <= t0:
                    return None, None
                nombre = e[4:264].split(b"\0")[0].decode("mbcs", "replace")
                app = os.path.splitext(os.path.basename(nombre))[0]
                return round(1000.0 * cuadros / (t1 - t0)), app
            return None, None
        finally:
            k32.UnmapViewOfFile(p)
    finally:
        k32.CloseHandle(h)


class Monitor:
    """Mide lo del Administrador de tareas, mas los FPS. medir() devuelve un
    dict listo para mandar, sin las claves que no se pudieron medir: la
    pantalla del reloj muestra "--" donde falte algo, en vez de un cero falso."""

    def __init__(self):
        k32 = _kernel32()
        self.k32 = k32

        self.pc = Contadores()
        # % Processor Utility es el numero del Administrador de tareas (cuenta
        # el turbo); % Processor Time es el de antes, por si no existe.
        self.pc.agregar("cpu", r"\Processor Information(_Total)\% Processor Utility",
                        r"\Processor(_Total)\% Processor Time")
        self.pc.agregar("mhz_base", r"\Processor Information(_Total)\Processor Frequency")
        self.pc.agregar("rendimiento", r"\Processor Information(_Total)\% Processor Performance")
        self.pc.agregar("gpu", r"\GPU Engine(*)\Utilization Percentage")
        self.pc.agregar("vram", r"\GPU Adapter Memory(*)\Dedicated Usage")
        self.pc.medir()
        faltan = [n for n in ("cpu", "mhz_base", "rendimiento", "gpu", "vram") if n not in self.pc.c]
        if faltan:
            log("monitor: sin contador para", ", ".join(faltan))

        # El disco, la red y los procesos se leen directo de Windows y no por
        # PDH: sus contadores son de los antiguos (perflib), y en el PC de
        # escritorio no se pudieron agregar (29-10-2026; los apagan algunos
        # "optimizadores" para juegos, o se corrompen). Los de CPU y GPU son
        # de los nuevos y ahi si estaban.
        k32.CreateFileW.restype = ctypes.c_void_p
        k32.CreateFileW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD,
                                    ctypes.c_void_p, wintypes.DWORD, wintypes.DWORD,
                                    ctypes.c_void_p]
        k32.DeviceIoControl.argtypes = [ctypes.c_void_p, wintypes.DWORD, ctypes.c_void_p,
                                        wintypes.DWORD, ctypes.c_void_p, wintypes.DWORD,
                                        ctypes.POINTER(wintypes.DWORD), ctypes.c_void_p]
        self.discos = []
        for i in range(16):
            # Sin permisos (0): alcanza para preguntar, y no pide administrador
            h = k32.CreateFileW(r"\\.\PhysicalDrive%d" % i, 0, 3, None, 3, 0, None)
            if h is None or h == ctypes.c_void_p(-1).value:
                continue
            if self._disco(h):
                self.discos.append(h)
            else:
                k32.CloseHandle(h)
        self.ip = ctypes.WinDLL("iphlpapi")
        self.ip.GetIfTable2.argtypes = [ctypes.POINTER(ctypes.c_void_p)]
        self.ip.FreeMibTable.argtypes = [ctypes.c_void_p]
        self.pids = (wintypes.DWORD * 8192)()
        self.antes = (time.monotonic(), self._leer_discos(), self._leer_red())

        self.gpu = None
        try:
            self.gpu = tarjeta_de_video()
        except OSError as e:
            log("monitor: DXGI no contesto:", e)
        self.luid = ("luid_0x%08x_0x%08x" % self.gpu[1]) if self.gpu else None
        self.kmt = self._abrir_kmt()
        self.smi = shutil.which("nvidia-smi")
        self.smi_temp, self.smi_t = None, 0.0
        log("monitor: gpu", self.gpu[0] if self.gpu else "(ninguna)",
            "| temperatura por", "D3DKMT" if self.kmt else ("nvidia-smi" if self.smi else "nada"),
            "| discos:", len(self.discos))

    # --- GPU ---------------------------------------------------------------

    def _abrir_kmt(self):
        """El adaptador para pedirle la temperatura a su driver, como el
        Administrador de tareas (WDDM 2.4+). None si no la reporta."""
        if not self.gpu:
            return None
        try:
            gdi = ctypes.WinDLL("gdi32")
            a = _D3DKMT_ABRIR()
            a.AdapterLuid.High, a.AdapterLuid.Low = self.gpu[1][0], self.gpu[1][1]
            if gdi.D3DKMTOpenAdapterFromLuid(ctypes.byref(a)) != 0:
                return None
            self.gdi, self.h_kmt = gdi, a.hAdapter
            return a.hAdapter if self._temp_kmt() else None
        except (OSError, AttributeError):
            return None

    def _temp_kmt(self):
        d = _D3DKMT_PERFDATA()
        q = _D3DKMT_CONSULTA(self.h_kmt, _KMTQAITYPE_ADAPTERPERFDATA,
                             ctypes.cast(ctypes.byref(d), ctypes.c_void_p), ctypes.sizeof(d))
        if self.gdi.D3DKMTQueryAdapterInfo(ctypes.byref(q)) != 0 or not d.Temperature:
            return None
        return d.Temperature / 10.0       # viene en decimas de grado

    def _temp_smi(self):
        """Respaldo para una NVIDIA cuyo driver no la da por D3DKMT. Cada 3 s:
        es lanzar un proceso."""
        if time.monotonic() - self.smi_t < 3:
            return self.smi_temp
        self.smi_t = time.monotonic()
        try:
            r = subprocess.run([self.smi, "--query-gpu=temperature.gpu",
                                "--format=csv,noheader,nounits"],
                               capture_output=True, text=True, timeout=3,
                               creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
            self.smi_temp = float(r.stdout.split()[0])
        except (OSError, ValueError, IndexError, subprocess.SubprocessError):
            self.smi_temp = None
        return self.smi_temp

    def _uso_gpu(self):
        """Como el Administrador de tareas: por cada motor de la GPU (3D,
        copia, video...) se suma lo que usa cada proceso, y el uso de la GPU
        es el del motor mas cargado."""
        motores = {}
        for inst, v in self.pc.varios("gpu").items():
            inst = inst.lower()
            if self.luid and self.luid not in inst:
                continue
            motor = inst[inst.find("luid_"):]       # luid_..._phys_0_eng_3_engtype_3d
            motores[motor] = motores.get(motor, 0.0) + v
        return max(motores.values()) if motores else None

    # --- FPS ---------------------------------------------------------------

    def _fps(self):
        return rtss_al_frente(self.k32)

    # --- Disco, red y procesos ---------------------------------------------

    def _disco(self, h):
        """(inactivo, transcurrido) de un disco, o None."""
        p, n = _DISK_PERFORMANCE(), wintypes.DWORD()
        if not self.k32.DeviceIoControl(h, _IOCTL_DISK_PERFORMANCE, None, 0, ctypes.byref(p),
                                        ctypes.sizeof(p), ctypes.byref(n), None):
            return None
        return p.IdleTime, p.QueryTime

    def _leer_discos(self):
        return {h: self._disco(h) for h in self.discos}

    def _leer_red(self):
        """{interfaz: (bytes recibidos, enviados)}, sin la de loopback."""
        p = ctypes.c_void_p()
        if self.ip.GetIfTable2(ctypes.byref(p)) != 0:
            return {}
        try:
            n = ctypes.c_ulong.from_address(p.value).value
            filas = ctypes.cast(p.value + 8, ctypes.POINTER(_MIB_IF_ROW2))   # tras NumEntries, alineado a 8
            return {f.InterfaceLuid: (f.InOctets, f.OutOctets)
                    for f in (filas[i] for i in range(n)) if f.Type != _IF_TYPE_LOOPBACK}
        finally:
            self.ip.FreeMibTable(p)

    def _procesos(self):
        n = wintypes.DWORD()
        if not self.k32.K32EnumProcesses(self.pids, ctypes.sizeof(self.pids), ctypes.byref(n)):
            return None
        return n.value // ctypes.sizeof(wintypes.DWORD)

    # --- Todo junto ----------------------------------------------------------

    def medir(self):
        self.pc.medir()
        d = {}

        def poner(clave, valor, decimales=0):
            if valor is not None:
                d[clave] = round(valor, decimales) if decimales else int(round(valor))

        cpu = self.pc.uno("cpu")
        poner("cpu", None if cpu is None else min(cpu, 100.0))
        base, rend = self.pc.uno("mhz_base"), self.pc.uno("rendimiento")
        if base and rend:
            poner("cpu_mhz", base * rend / 100.0)
        poner("procesos", self._procesos())

        m = _MEMORYSTATUSEX()
        m.dwLength = ctypes.sizeof(m)
        if self.k32.GlobalMemoryStatusEx(ctypes.byref(m)):
            gb = 1024.0 ** 3
            poner("ram", m.dwMemoryLoad)
            poner("ram_usada", (m.ullTotalPhys - m.ullAvailPhys) / gb, 1)
            poner("ram_total", m.ullTotalPhys / gb, 1)

        ahora = (time.monotonic(), self._leer_discos(), self._leer_red())
        t0, discos0, red0 = self.antes
        t1, discos1, red1 = ahora
        self.antes = ahora

        # El disco mas ocupado: "tiempo activo", como el Administrador de tareas.
        activos = [100.0 * (1.0 - (b[0] - a[0]) / (b[1] - a[1]))
                   for a, b in ((discos0.get(h), v) for h, v in discos1.items())
                   if a and b and b[1] > a[1]]
        if activos:
            poner("disco", max(0.0, min(100.0, max(activos))))

        # La placa con mas trafico: sumar todas contaria dos veces lo que pasa
        # por un adaptador virtual (WSL, Hyper-V) camino a la de verdad, o por
        # las capas de filtro que Windows lista como interfaces aparte.
        dt = t1 - t0
        tasas = [((v[0] - red0[k][0]) / dt, (v[1] - red0[k][1]) / dt)
                 for k, v in red1.items() if k in red0] if dt > 0 else []
        tasas = [t for t in tasas if t[0] >= 0 and t[1] >= 0]
        if tasas:
            rx, tx = max(tasas, key=sum)
            poner("red_rx", rx)
            poner("red_tx", tx)

        if self.gpu:
            d["gpu_nombre"] = self.gpu[0]
            poner("vram_total", self.gpu[2] / 1024.0 ** 3, 1)
            usada = [v for k, v in self.pc.varios("vram").items()
                     if not self.luid or self.luid in k.lower()]
            if usada:
                poner("vram", max(usada) / 1024.0 ** 3, 1)
        uso = self._uso_gpu()
        poner("gpu", None if uso is None else min(uso, 100.0))
        if self.kmt:
            poner("gpu_temp", self._temp_kmt())
        elif self.smi:
            poner("gpu_temp", self._temp_smi())

        fps = self._fps()
        d["rtss"] = fps is not False
        if fps and fps[0] is not None:
            d["fps"], d["app"] = fps

        d["encendido_min"] = int(self.k32.GetTickCount64() // 60000)
        return d


_mon = {"hasta": 0.0}
_juego = {"actual": ""}


def vigilar_juego(client):
    """Hilo aparte: publica el juego al frente, para el modo juego (la tira LED
    en HA, Rendimiento solo en el HomeDeck).

    Mira RTSS cada JUEGO_PASO_S aunque nadie mire Rendimiento: leer su memoria
    compartida no cuesta nada, a diferencia del monitor (PDH, la GPU). Un juego
    cuenta recien tras JUEGO_EMPIEZA_S al frente, y se da por terminado tras
    JUEGO_TERMINA_S sin ninguno: un Alt-Tab para mirar algo no corta el modo.
    Como en el monitor, solo se publica el nombre de algo a lo que RTSS le
    cuenta cuadros, y nunca el de lo que no es un juego (NO_SON_JUEGOS).
    """
    k32 = _kernel32()
    candidato, desde, visto = "", 0.0, 0.0
    while True:
        time.sleep(JUEGO_PASO_S)
        try:
            r = rtss_al_frente(k32)
        except Exception as e:
            log("juego: error leyendo RTSS", repr(e))
            r = False
        app = r[1] if r and r[0] is not None else None
        if app and app.lower() in NO_SON_JUEGOS:
            app = None
        ahora = time.monotonic()
        if app:
            visto = ahora
            if app != candidato:
                candidato, desde = app, ahora
            if app != _juego["actual"] and ahora - desde >= JUEGO_EMPIEZA_S:
                _juego["actual"] = app
                client.publish(T_JUEGO, app, qos=1, retain=True)
                log("juego al frente:", app)
        elif _juego["actual"] and ahora - visto >= JUEGO_TERMINA_S:
            log("termino el juego:", _juego["actual"])
            _juego["actual"] = candidato = ""
            client.publish(T_JUEGO, JUEGO_NINGUNO, qos=1, retain=True)


def al_ver_monitor():
    _mon["hasta"] = time.monotonic() + MON_MIRANDO_S


def monitorear(client):
    """Hilo aparte: mide y publica cada MON_PASO_S, solo mientras alguien mira
    (el HomeDeck manda un "ver" cada 5 s con la pantalla abierta)."""
    m = None
    while True:
        if time.monotonic() > _mon["hasta"]:
            time.sleep(0.5)
            continue
        try:
            if m is None:
                m = Monitor()
                time.sleep(0.5)           # los contadores de tasa necesitan dos muestras
            client.publish(T_MON, json.dumps(m.medir(), separators=(",", ":")), qos=0)
        except Exception:
            log("monitor: error\n" + traceback.format_exc())
            time.sleep(5)
        time.sleep(MON_PASO_S)


def leer_clave():
    try:
        with open(F_CLAVE, encoding="utf-8") as f:
            clave = f.read().strip()
    except OSError:
        return None
    return clave if len(clave) >= 32 else None


def firma_valida(payload, clave, accion):
    """None si el pedido firmado sirve; si no, el motivo. Mismo esquema que
    pc/guardia.py, con el texto 'pc:<accion>:<epoch>'."""
    ts_txt, _, firma = payload.partition(":")
    try:
        ts = int(ts_txt)
    except ValueError:
        return "mal formado"
    esperada = hmac.new(clave.encode(), ("pc:%s:%d" % (accion, ts)).encode(),
                        hashlib.sha256).hexdigest()
    if not hmac.compare_digest(esperada, firma.lower()):
        return "firma invalida"
    ahora = time.time()
    if ts < ahora - UNLOCK_VIGENCIA_S:
        return "vencido (%d s)" % (ahora - ts)
    if ts > ahora + UNLOCK_FUTURO_S:
        return "del futuro (%d s)" % (ts - ahora)
    try:
        with open(F_ULTIMO_UNLOCK, encoding="utf-8") as f:
            ultimo = f.read().strip()
        if ultimo.isdigit() and ts <= int(ultimo):
            return "ya usado"
    except OSError:
        pass
    return None


def disparar_desbloqueo(sesion):
    """Deja un evento que dispara la tarea SYSTEM que reconecta la sesion. El
    id de sesion va como dato del evento; la tarea lo lee para saber a cual."""
    try:
        advapi = ctypes.windll.advapi32
    except AttributeError:
        return False
    # Los tres necesitan argtypes/restype: el HANDLE es de 64 bits y, sin
    # declararlo, ctypes lo trunca a 32 y revienta ("int too long to convert").
    # Eso tumbo el agente entero el 14-10-2026 al primer desbloqueo.
    advapi.RegisterEventSourceW.restype = wintypes.HANDLE
    advapi.RegisterEventSourceW.argtypes = [wintypes.LPCWSTR, wintypes.LPCWSTR]
    advapi.ReportEventW.restype = wintypes.BOOL
    advapi.ReportEventW.argtypes = [wintypes.HANDLE, wintypes.WORD, wintypes.WORD, wintypes.DWORD,
                                    wintypes.LPVOID, wintypes.WORD, wintypes.DWORD,
                                    ctypes.POINTER(wintypes.LPCWSTR), wintypes.LPVOID]
    advapi.DeregisterEventSource.restype = wintypes.BOOL
    advapi.DeregisterEventSource.argtypes = [wintypes.HANDLE]
    h = advapi.RegisterEventSourceW(None, EVENTO_FUENTE)
    if not h:
        return False
    try:
        arr = (wintypes.LPCWSTR * 1)(str(sesion))
        # ReportEventW(h, EVENTLOG_INFORMATION_TYPE=4, categoria, id, sid, nStrings, dataSize, strings, data)
        return bool(advapi.ReportEventW(h, 4, 0, EVENTO_DESBLOQUEO, None, 1, 0, arr, None))
    finally:
        advapi.DeregisterEventSource(h)


def al_desbloquear(client, payload):
    clave = leer_clave()
    if not clave:
        log("desbloqueo pedido, pero falta permiso.key: ignoro")
        return
    motivo = firma_valida(payload, clave, "desbloquear")
    if motivo:
        log("desbloqueo rechazado:", motivo)
        return
    bloqueada, sesion = estado_sesion()
    if not bloqueada:
        log("desbloqueo: la sesion ya estaba abierta, no hago nada")
    else:
        if disparar_desbloqueo(sesion):
            log("desbloqueo: pedido valido, disparo la tarea (sesion %s)" % sesion)
        else:
            log("desbloqueo: no pude dejar el evento para la tarea")
    # Anotar el ts aunque ya estuviera abierta: un pedido no se reusa.
    try:
        with open(F_ULTIMO_UNLOCK, "w", encoding="utf-8") as f:
            f.write(payload.partition(":")[0])
    except OSError as e:
        log("desbloqueo: no pude anotar el pedido:", e)
    publicar_bloqueo(client)


def on_connect(client, userdata, flags, reason_code=0, properties=None):
    # firma compatible con paho 1.x (4 args) y 2.x (5 args)
    log("conectado al broker:", reason_code, "| nodo:", NODO)
    publicar_discovery(client)
    # Antes del "online": el puente decide que tele prender apenas lo ve.
    try:
        publicar_pantallas(client, forzar=True)
    except Exception as e:
        log("pantallas: error", repr(e))
    try:
        publicar_imagen(client, forzar=True)
    except Exception as e:
        log("imagen: error", repr(e))
    try:
        publicar_bloqueo(client, forzar=True)
    except Exception as e:
        log("bloqueo: error", repr(e))
    # Tambien al reconectar: lo retenido de una sesion anterior puede ser un
    # juego que ya no esta.
    client.publish(T_JUEGO, _juego["actual"] or JUEGO_NINGUNO, qos=1, retain=True)
    # Lo mismo con la cuenta: al arrancar despues de un apagado queda la vieja
    # retenida (el PC se apago antes de poder borrarla). Si se reconecto en
    # medio de una cuenta, la vuelve a publicar.
    publicar_apagado(client)
    client.publish(T_STATE, "online", qos=1, retain=True)
    client.publish(T_VER, VERSION, qos=1, retain=True)
    client.subscribe(T_CMD, qos=1)
    client.subscribe(T_UNLOCK, qos=1)
    client.subscribe(T_MON_VER, qos=0)


def on_message(client, userdata, msg):
    # Un error aca NO puede tumbar el agente: paho deja que la excepcion suba y
    # mata loop_forever. El 14-10-2026 un bug en el desbloqueo lo hizo, y el PC
    # quedo sin agente (el HomeDeck lo veia apagado y mandaba WoL en loop).
    try:
        _despachar(client, msg)
    except Exception:
        log("on_message se cayo (sigo vivo):\n" + traceback.format_exc())


def _despachar(client, msg):
    if msg.topic == T_MON_VER:            # no es una orden: no va al log
        al_ver_monitor()
        return
    if msg.topic == T_UNLOCK:
        payload = msg.payload.decode(errors="replace").strip()
        if payload:                       # retenido borrado = ""
            al_desbloquear(client, payload)
        return

    cmd = msg.payload.decode(errors="replace").strip().lower()
    log("orden recibida:", cmd)

    # "apagar:600" = apagar dentro de diez minutos; "apagar" a secas usa
    # GRACIA_S. El ack sigue siendo "apagar:ok" y no "apagar:600:ok": hay
    # automatizaciones de HA enganchadas a ese texto exacto, y el numero no
    # les aporta nada.
    nombre, _, arg = cmd.partition(":")
    gracia = GRACIA_S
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
        gracia = segundos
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
        if r.returncode == 0 and cmd == "apagar":
            _apagado.update(fin=int(time.time()) + gracia, gracia=gracia)
            publicar_apagado(client)
        elif r.returncode == 0 and cmd == "cancelar":
            _apagado["fin"] = 0
            publicar_apagado(client)
        # Un cancelar:error no toca la cuenta: si habia una, Windows la sigue
        # corriendo (codigo 1116, ver README), y el reloj la tiene que seguir viendo.
    except OSError as e:
        log("fallo %s: %s" % (cmd, e))
        client.publish(T_ACK, "%s:error" % cmd, qos=1)


def publicar_apagado(client):
    """La cuenta en curso, o borrar la retenida si ya no hay (o ya paso)."""
    if _apagado["fin"] > time.time():
        client.publish(T_APAGADO, "%d:%d" % (_apagado["fin"], _apagado["gracia"]),
                       qos=1, retain=True)
    else:
        _apagado["fin"] = 0
        client.publish(T_APAGADO, "", qos=1, retain=True)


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
    log("pantallas:", ",".join(pantallas()) or "(ninguna)")
    try:
        escuchar_imagen()
    except Exception as e:                # sin esto el agente sirve igual
        log("imagen: error", repr(e))
    threading.Thread(target=vigilar, args=(cli,), daemon=True).start()
    threading.Thread(target=monitorear, args=(cli,), daemon=True).start()
    threading.Thread(target=vigilar_juego, args=(cli,), daemon=True).start()
    cli.loop_forever(retry_first_connection=True)   # reconecta solo


if __name__ == "__main__":
    main()
