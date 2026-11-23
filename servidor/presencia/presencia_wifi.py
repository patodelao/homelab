#!/usr/bin/env python3
"""
presencia_wifi.py — "hay alguien en casa" mirando si el celular esta en el WiFi.

Por que existe: la presencia por GPS (person.patricio) no sirve. La app de HA
en el celular no puede tener la ubicacion en segundo plano, asi que solo
informa con la app abierta: en 9 dias (14 al 23-11-2026) marco 'not_home' UNA
vez. La casa creia que siempre habia alguien.

Como mira: cada PERIODO_S le hace un ping al celular. Cuenta como "visto" si
contesta el ping O si el kernel confirmo su ARP (estado REACHABLE en
`ip neigh`): Android con la pantalla apagada a veces no contesta ICMP pero si
ARP. El celular se busca por su MAC, no por la IP, porque el DHCP del router
puede cambiarsela; si la MAC no esta en la tabla, barre el rango del DHCP
para encontrarla de nuevo.

Cuando decide que saliste: tras AUSENTE_MIN minutos sin verlo. Es largo a
proposito: Android suspende el WiFi un rato con la pantalla apagada, y una
casa que apaga las luces con vos adentro es peor que una que tarda en
apagarlas. Llegar, en cambio, es inmediato: el primer ping que contesta.

La MAC vive en ~/homelab/presencia.env (PRESENCIA_MAC=aa:bb:...), solo en el
servidor: el repo es publico. Es la MAC "aleatoria" que Android usa para la
red de la casa (estable por red mientras no se olvide la red).

Publica, retenido:
    labo/presencia/celular          on / off
    labo/presencia/celular/visto    ultima vez que contesto (ISO)
    labo/presencia/celular/avail    online / offline  [LWT]
y se anuncia a HA como binary_sensor.servidor_celular_en_el_wifi (discovery).
"""
import ipaddress
import json
import os
import re
import subprocess
import sys
import time
from datetime import datetime

import paho.mqtt.client as mqtt

BROKER = "localhost"
PERIODO_S = int(os.environ.get("PERIODO_S", "30"))
AUSENTE_MIN = float(os.environ.get("AUSENTE_MIN", "20"))
# El rango que reparte el DHCP del router (ver firmware/esp01_relay/include/red_casa.h).
RANGO = os.environ.get("RANGO_DHCP", "192.168.1.81-192.168.1.100")

T = "labo/presencia/celular"
T_VISTO = T + "/visto"
T_AVAIL = T + "/avail"


def leer_mac():
    mac = os.environ.get("PRESENCIA_MAC", "")
    ruta = os.path.expanduser("~/homelab/presencia.env")
    if not mac and os.path.exists(ruta):
        with open(ruta) as f:
            for linea in f:
                k, _, v = linea.strip().partition("=")
                if k == "PRESENCIA_MAC":
                    mac = v.strip().strip('"')
    mac = mac.lower()
    if not re.fullmatch(r"([0-9a-f]{2}:){5}[0-9a-f]{2}", mac):
        sys.exit("Falta PRESENCIA_MAC (aa:bb:cc:dd:ee:ff) en %s" % ruta)
    return mac


def vecinos():
    """{mac: (ip, estado)} de la tabla ARP del kernel."""
    out = subprocess.run(["ip", "-4", "neigh", "show"], capture_output=True, text=True).stdout
    tabla = {}
    for linea in out.splitlines():
        p = linea.split()
        if "lladdr" in p:
            tabla[p[p.index("lladdr") + 1].lower()] = (p[0], p[-1])
    return tabla


def ping(ip):
    return subprocess.run(["ping", "-c1", "-W2", ip], stdout=subprocess.DEVNULL,
                          stderr=subprocess.DEVNULL).returncode == 0


def barrer():
    """Un ping a cada IP del DHCP, en paralelo: llena la tabla ARP."""
    a, b = (ipaddress.ip_address(x) for x in RANGO.split("-"))
    procs = [subprocess.Popen(["ping", "-c1", "-W1", str(ipaddress.ip_address(n))],
                              stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
             for n in range(int(a), int(b) + 1)]
    for p in procs:
        p.wait()


def lo_veo(mac, ip_conocida):
    """(visto, ip). ip_conocida es la ultima donde estuvo."""
    ip = vecinos().get(mac, (ip_conocida, None))[0]
    if ip is None:
        barrer()
        ip = vecinos().get(mac, (None, None))[0]
        if ip is None:
            return False, None
    if ping(ip):
        return True, ip
    # No contesto ICMP: darle tiempo al kernel de probar el ARP (DELAY 5 s +
    # PROBE) y mirar si la MAC confirmo, y si sigue siendo esa IP.
    time.sleep(8)
    ip2, estado = vecinos().get(mac, (None, None))
    return estado == "REACHABLE", ip2 or ip


def anunciar(c):
    c.publish("homeassistant/binary_sensor/labo_celular_wifi/config", json.dumps({
        "name": "Celular en el WiFi",
        "unique_id": "labo_celular_wifi",
        "state_topic": T, "payload_on": "on", "payload_off": "off",
        "availability_topic": T_AVAIL,
        "device_class": "presence",
        "json_attributes_topic": T + "/attrs",
        "device": {"identifiers": ["labo_macmini"], "name": "Servidor",
                   "manufacturer": "home-lab"},
    }), qos=1, retain=True)


def main():
    mac = leer_mac()
    c = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id="homelab-presencia")
    c.will_set(T_AVAIL, "offline", qos=1, retain=True)

    def on_connect(cl, userdata, flags, rc, properties=None):
        print("conectado al broker (rc=%s)" % rc)
        cl.publish(T_AVAIL, "online", qos=1, retain=True)
        anunciar(cl)
        if estado is not None:
            cl.publish(T, estado, qos=1, retain=True)

    c.on_connect = on_connect
    estado = None          # "on"/"off"; None hasta la primera vuelta
    ultimo_visto = None    # epoch
    ip = None
    c.connect_async(BROKER)
    c.loop_start()
    print("buscando la MAC del celular; ausente tras %g min sin verlo" % AUSENTE_MIN)

    # Al arrancar se supone que estaba: arrancar en "off" apagaria la casa
    # cada vez que se reinicia el servicio con alguien adentro.
    ultimo_visto = time.time()
    while True:
        inicio = time.time()
        visto, ip_nueva = lo_veo(mac, ip)
        if ip_nueva and ip_nueva != ip:
            print("el celular esta en %s" % ip_nueva)
            ip = ip_nueva
        if visto:
            ultimo_visto = time.time()
            c.publish(T_VISTO, datetime.now().astimezone().isoformat(timespec="seconds"),
                      qos=0, retain=True)
        hace_min = (time.time() - ultimo_visto) / 60
        nuevo = "on" if hace_min < AUSENTE_MIN else "off"
        if nuevo != estado:
            print("presencia: %s (sin verlo hace %.0f min)" % (nuevo, hace_min))
            estado = nuevo
            c.publish(T, estado, qos=1, retain=True)
        c.publish(T + "/attrs", json.dumps({"sin_verlo_min": round(hace_min, 1),
                                            "ip": ip}), qos=0, retain=True)
        time.sleep(max(1, PERIODO_S - (time.time() - inicio)))


if __name__ == "__main__":
    main()
