#!/usr/bin/env python3
"""
verificar.py — comprueba que este PC quedo bien metido en el home-lab.

Hace tres preguntas, en orden, y dice cual falla:

  1. ¿el broker esta ahi?            (TCP al puerto 1883)
  2. ¿este PC figura encendido?      (lee el retenido labo/nodo/<nodo>/estado)
  3. ¿obedece ordenes?               (manda "probar" y espera el ack)

El comando "probar" NO apaga nada: existe justamente para poder verificar el
camino completo sin quedarse sin maquina en el medio de la prueba.

Uso:  py verificar.py            (nodo "pc", el de escritorio)
      py verificar.py --nodo note
"""
import argparse
import os
import socket
import sys
import threading
import time

import paho.mqtt.client as mqtt

BROKER = "192.168.1.104"
PORT = 1883

ap = argparse.ArgumentParser()
ap.add_argument("--nodo", default="pc")
ap.add_argument("--broker", default=BROKER)
args = ap.parse_args()

T_STATE = "labo/nodo/%s/estado" % args.nodo
T_CMD = "labo/nodo/%s/cmd" % args.nodo
T_ACK = "labo/nodo/%s/ack" % args.nodo

recibido = {"estado": None, "ack": None}
listo = threading.Event()


def on_connect(cli, u, f, rc=0, props=None):
    cli.subscribe([(T_STATE, 1), (T_ACK, 1)])


def on_message(cli, u, msg):
    valor = msg.payload.decode(errors="replace")
    if msg.topic == T_STATE:
        recibido["estado"] = valor
    elif msg.topic == T_ACK:
        recibido["ack"] = valor
        listo.set()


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


def main():
    print("verificando el nodo '%s' contra %s" % (args.nodo, args.broker))

    # 1. ¿esta el broker?
    try:
        with socket.create_connection((args.broker, PORT), timeout=5):
            pass
        print("  [ok] el broker responde en %s:%d" % (args.broker, PORT))
    except OSError as e:
        print("  [FALLA] no se alcanza el broker: %s" % e)
        print("          revisa la red, o que el Mac mini este encendido")
        return 1

    try:
        cli = mqtt.Client(mqtt.CallbackAPIVersion.VERSION2)
    except (AttributeError, TypeError):
        cli = mqtt.Client()
    cli.on_connect = on_connect
    cli.on_message = on_message
    usuario, clave = credenciales()
    if usuario:
        cli.username_pw_set(usuario, clave)
    cli.connect(args.broker, PORT, keepalive=15)
    cli.loop_start()

    # 2. ¿este PC se anuncio? El retenido llega apenas nos suscribimos.
    time.sleep(2)
    if recibido["estado"] == "online":
        print("  [ok] el PC figura encendido (%s)" % T_STATE)
    else:
        print("  [FALLA] %s dice '%s' (se esperaba 'online')"
              % (T_STATE, recibido["estado"]))
        print("          el agente no esta corriendo: revisa que pc_agente.py")
        print("          este vivo (Administrador de tareas -> pythonw.exe)")
        cli.loop_stop()
        return 1

    # 3. ¿obedece? "probar" no hace nada, solo contesta.
    cli.publish(T_CMD, "probar", qos=1)
    if listo.wait(timeout=10) and recibido["ack"] == "probar:ok":
        print("  [ok] responde a las ordenes (%s -> %s)" % (T_CMD, recibido["ack"]))
    else:
        print("  [FALLA] no contesto al comando de prueba")
        if not usuario:
            print("          %s pide credenciales (ver servidor/mosquitto/acl) y no hay" % T_CMD)
            print("          mqtt.env: ni este script pudo publicar, ni el agente")
            print("          pudo suscribirse. Corre instalar.ps1 y cargalas.")
        else:
            print("          el agente publica su estado pero no esta suscrito a %s" % T_CMD)
            print("          Con credenciales en orden, lo mas probable es que haya DOS")
            print("          agentes con el mismo --nodo (p.ej. uno de fondo y otro de")
            print("          prueba en consola). Comparten client_id, se expulsan entre")
            print("          si y la suscripcion no se sostiene, mientras el estado")
            print("          retenido sigue diciendo 'online'.")
            print("          Mira que haya UN solo proceso: pythonw.exe Y python.exe")
        cli.loop_stop()
        return 1

    cli.loop_stop()
    print("\nTodo bien: el PC se anuncia y obedece.")
    print("Probalo de verdad desde el HomeDeck: menu -> PC -> Apagar PC.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
