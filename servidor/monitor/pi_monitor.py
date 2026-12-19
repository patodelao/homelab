#!/usr/bin/env python3
"""
pi_monitor.py — El servidor se auto-monitorea publicando a MQTT como un nodo más.

Sigue las convenciones de la flota (las mismas que usan el minitool y los ESP),
así que el servidor aparece solo en las tools **Nodos** y **Sensores** del minitool,
sin nada de config extra allá:

    labo/nodo/pi/status     online / offline   [retain + LWT]
    labo/nodo/pi/ip         IP en la LAN       [retain]
    labo/sensor/pi/temp     temperatura CPU, °C [retain]
    labo/sensor/pi/uptime   encendido, min      [retain]
    labo/sensor/pi/rssi     señal WiFi, dBm      [retain]
    labo/sensor/pi/cpu      uso de CPU, %        [retain]
    labo/sensor/pi/disco    uso de / , %         [retain]

Solo biblioteca estándar + paho-mqtt (ya instalado en el venv).
Corre como servicio systemd (homelab-monitor).
"""
import os
import json
import time
import socket
import subprocess
import paho.mqtt.client as mqtt

BROKER = "localhost"
NODE = os.environ.get("NODE", "pi")   # "macmini" en el servidor nuevo (ver unit)
PERIODO_S = 30

T_STATUS = "labo/nodo/%s/status" % NODE
T_IP = "labo/nodo/%s/ip" % NODE
T_SENSOR = "labo/sensor/%s/" % NODE
T_ALERTA = "labo/alerta/%s" % NODE

# Alertas de salud: se publican a labo/alerta/pi (que homelab_push reenvía al
# celu vía ntfy) SOLO cuando el nivel cambia, para no spamear en cada vuelta.
_alert_state = {}   # metrica -> nivel actual ("ok"/"aviso"/"alarma")


def _emit_alerta(client, metrica, nivel, msg):
    if _alert_state.get(metrica, "ok") == nivel:
        return                      # sin cambio de nivel, no molestar
    _alert_state[metrica] = nivel
    payload = json.dumps({"origen": "RetroPi", "nivel": nivel, "msg": msg})
    client.publish(T_ALERTA, payload, qos=1, retain=False)
    print("ALERTA -> %s" % payload)


def check_umbral(client, metrica, valor, aviso, alarma, unidad):
    """Alerta si 'valor' cruza los umbrales (mayor = peor)."""
    if valor is None:
        return
    if valor >= alarma:
        _emit_alerta(client, metrica, "alarma", "%s %s%s (crítico)" % (metrica, valor, unidad))
    elif valor >= aviso:
        _emit_alerta(client, metrica, "aviso", "%s %s%s (alto)" % (metrica, valor, unidad))
    else:
        _emit_alerta(client, metrica, "ok", "%s normalizado (%s%s)" % (metrica, valor, unidad))


def check_energia(client):
    """Alerta por undervoltage/throttling AHORA (bits 0 y 2 de get_throttled)."""
    try:
        out = subprocess.check_output(["vcgencmd", "get_throttled"], text=True)
        v = int(out.strip().split("=")[1], 16)
    except (subprocess.SubprocessError, OSError, ValueError, IndexError):
        return
    if v & (0x1 | 0x4):
        _emit_alerta(client, "energia", "alarma",
                     "Undervoltage/throttling (0x%x) — revisá el cargador/cable" % v)
    else:
        _emit_alerta(client, "energia", "ok", "Energía normalizada")


def cpu_temp_c():
    """Temperatura de la CPU en °C. /sys es más barato que vcgencmd."""
    try:
        with open("/sys/class/thermal/thermal_zone0/temp") as f:
            return round(int(f.read().strip()) / 1000.0, 1)
    except (OSError, ValueError):
        return None


def uptime_min():
    try:
        with open("/proc/uptime") as f:
            return int(float(f.read().split()[0]) / 60)
    except (OSError, ValueError):
        return None


def wifi_rssi_dbm():
    """Nivel de señal de wlan0 en dBm, desde /proc/net/wireless."""
    try:
        with open("/proc/net/wireless") as f:
            for line in f:
                if line.strip().startswith("wlan0"):
                    # cols: iface status link level noise ... ; level en la 4ta
                    lvl = line.split()[3]
                    return int(float(lvl.rstrip(".")))
    except (OSError, ValueError, IndexError):
        pass
    return None


def _cpu_totals():
    with open("/proc/stat") as f:
        parts = f.readline().split()[1:]      # user nice system idle iowait ...
    vals = [int(x) for x in parts]
    idle = vals[3] + (vals[4] if len(vals) > 4 else 0)   # idle + iowait
    return sum(vals), idle


def cpu_pct():
    """Uso de CPU en % sobre una ventana corta."""
    try:
        t0, i0 = _cpu_totals()
        time.sleep(0.5)
        t1, i1 = _cpu_totals()
        dt = t1 - t0
        if dt <= 0:
            return None
        return round(100.0 * (1.0 - (i1 - i0) / dt), 1)
    except (OSError, ValueError, IndexError):
        return None


def disco_pct():
    try:
        st = os.statvfs("/")
        usado = (st.f_blocks - st.f_bfree)
        total = st.f_blocks
        return round(100.0 * usado / total) if total else None
    except OSError:
        return None


def lan_ip():
    """IP de salida a la LAN (sin resolver DNS)."""
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect(("192.168.1.1", 80))
        return s.getsockname()[0]
    except OSError:
        return "0.0.0.0"
    finally:
        s.close()


def pub(client, topic, value):
    if value is not None:
        client.publish(topic, str(value), qos=1, retain=True)


# --- Historial de 24 h --------------------------------------------------------
# Para el HomeDeck: en Casa, tocar un aro muestra su curva del ultimo dia. Se
# arma con los CSV del logger (servidor/logger/mqtt_logger.py), que ya guarda
# cada lectura de este monitor, y no con una memoria propia: asi sobrevive a
# los reinicios y sale completa desde el primer momento.
#
#   labo/historial/<nodo>/<temp|cpu|disco>  [retain, cada 10 min]
#   {"paso_min": 10, "hasta": <epoch del fin del ultimo tramo>,
#    "min": 36, "max": 52, "v": [41, 41, null, 42, ...]}     <- 144 tramos
#
# No va bajo labo/sensor/#: el logger lo guardaria como si fuera una lectura.
# 144 tramos de 10 min caben en ~700 bytes, por debajo del KB que el cliente
# MQTT del HomeDeck arma de una vez. Cada tramo es el promedio de sus lecturas;
# min y max salen de las lecturas, para que un pico no se pierda en el promedio.
LOG_DIR = os.path.expanduser(os.environ.get("LOG_DIR", "~/homelab/logs"))
T_HIST = "labo/historial/%s/" % NODE
HIST_PASO_S = 600
HIST_TRAMOS = 144
HIST_CADA = HIST_PASO_S // PERIODO_S     # vueltas del bucle entre publicaciones
HIST_MAGNITUDES = ("temp", "cpu", "disco")


def historial(ahora=None):
    """{magnitud: dict listo para publicar} de las ultimas 24 h."""
    ahora = ahora or time.time()
    fin = (int(ahora) // HIST_PASO_S + 1) * HIST_PASO_S   # cierra el tramo en curso
    ini = fin - HIST_TRAMOS * HIST_PASO_S
    sumas = {m: [[0.0, 0] for _ in range(HIST_TRAMOS)] for m in HIST_MAGNITUDES}
    extremos = {m: [] for m in HIST_MAGNITUDES}
    for dias in (1, 0):                    # ayer y hoy: las 24 h cruzan la medianoche
        dia = time.strftime("%Y-%m-%d", time.localtime(ahora - dias * 86400))
        try:
            f = open(os.path.join(LOG_DIR, "sensores-%s.csv" % dia), encoding="utf-8")
        except OSError:
            continue
        with f:
            for linea in f:
                partes = linea.rstrip("\n").split(",")
                if len(partes) != 4 or not partes[1].startswith(T_SENSOR):
                    continue
                m = partes[1][len(T_SENSOR):]
                if m not in sumas:
                    continue
                try:
                    t = time.mktime(time.strptime(partes[0], "%Y-%m-%dT%H:%M:%S"))
                    v = float(partes[3])
                except ValueError:
                    continue                # la cabecera, o un "None"
                if not ini <= t < fin:
                    continue
                tramo = sumas[m][int(t - ini) // HIST_PASO_S]
                tramo[0] += v
                tramo[1] += 1
                extremos[m].append(v)
    return {m: {"paso_min": HIST_PASO_S // 60, "hasta": fin,
                "min": round(min(extremos[m])) if extremos[m] else None,
                "max": round(max(extremos[m])) if extremos[m] else None,
                "v": [round(s / n) if n else None for s, n in sumas[m]]}
            for m in HIST_MAGNITUDES}


def publicar_historial(client):
    try:
        for m, h in historial().items():
            client.publish(T_HIST + m, json.dumps(h, separators=(",", ":")),
                           qos=1, retain=True)
    except Exception as e:                  # el historial no puede tumbar al monitor
        print("historial: %s" % e)


# --- MQTT Discovery: que HA agregue solo los sensores de este equipo ---------
# (nombre, sufijo del topic, unidad, device_class, state_class, icono)
SENSORES = [
    ("Temperatura", "temp",   "°C",  "temperature", "measurement", None),
    ("CPU",         "cpu",    "%",   None,          "measurement", "mdi:cpu-64-bit"),
    ("Disco",       "disco",  "%",   None,          "measurement", "mdi:harddisk"),
    ("Encendido",   "uptime", "min", "duration",    "measurement", "mdi:clock-outline"),
    ("Senal WiFi",  "rssi",   "dBm", "signal_strength", "measurement", None),
]
DEVICE = {"identifiers": ["labo_%s" % NODE], "name": "Servidor" if NODE == "macmini" else NODE,
          "manufacturer": "home-lab"}


def publicar_discovery(client):
    """Se anuncia a HA (retenido). Idempotente: se republica en cada conexion."""
    for nombre, suf, unidad, dclass, sclass, icono in SENSORES:
        cfg = {"name": nombre, "unique_id": "labo_%s_%s" % (NODE, suf),
               "state_topic": T_SENSOR + suf, "unit_of_measurement": unidad,
               "availability_topic": T_STATUS,
               "payload_available": "online", "payload_not_available": "offline",
               "device": DEVICE}
        if dclass:
            cfg["device_class"] = dclass
        if sclass:
            cfg["state_class"] = sclass
        if icono:
            cfg["icon"] = icono
        client.publish("homeassistant/sensor/labo_%s_%s/config" % (NODE, suf),
                       json.dumps(cfg), qos=1, retain=True)
    # Estado del equipo (online/offline por Last Will)
    cfg = {"name": None, "unique_id": "labo_%s_status" % NODE, "state_topic": T_STATUS,
           "payload_on": "online", "payload_off": "offline",
           "device_class": "connectivity", "device": DEVICE}
    client.publish("homeassistant/binary_sensor/labo_%s_status/config" % NODE,
                   json.dumps(cfg), qos=1, retain=True)


def on_connect(client, userdata, flags, rc, properties=None):
    client.publish(T_STATUS, "online", qos=1, retain=True)
    pub(client, T_IP, lan_ip())
    publicar_discovery(client)
    print("conectado; publicando como nodo '%s'" % NODE)


def main():
    try:
        client = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2)
    except AttributeError:
        client = mqtt.Client()      # paho-mqtt < 2.0
    # Last-Will: si el agente/la Pi cae sin avisar, el broker publica "offline".
    client.will_set(T_STATUS, "offline", qos=1, retain=True)
    client.on_connect = on_connect
    while True:
        try:
            client.connect(BROKER, 1883, keepalive=60)
            break
        except OSError as e:
            print("broker no disponible (%s); reintento en 10 s" % e)
            time.sleep(10)
    client.loop_start()
    vueltas = 0
    try:
        while True:
            if vueltas % HIST_CADA == 0:
                publicar_historial(client)
            vueltas += 1
            # El "online" va en CADA vuelta, no solo al conectar: si el last-will
            # marcó offline por un parpadeo de red, esto lo revierte enseguida.
            client.publish(T_STATUS, "online", qos=1, retain=True)
            temp, disco = cpu_temp_c(), disco_pct()
            pub(client, T_SENSOR + "temp", temp)
            pub(client, T_SENSOR + "uptime", uptime_min())
            pub(client, T_SENSOR + "rssi", wifi_rssi_dbm())
            pub(client, T_SENSOR + "cpu", cpu_pct())      # cpu_pct duerme 0.5 s
            pub(client, T_SENSOR + "disco", disco)
            pub(client, T_IP, lan_ip())
            # Alertas de salud al celu (solo al cambiar de nivel)
            check_umbral(client, "Temp CPU", temp, 70, 80, "°C")
            check_umbral(client, "Disco", disco, 85, 95, "%")
            check_energia(client)
            time.sleep(PERIODO_S)
    finally:
        client.loop_stop()


if __name__ == "__main__":
    main()
