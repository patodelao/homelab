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
        print("          el agente publica su estado pero no esta suscrito a %s" % T_CMD)
        cli.loop_stop()
        return 1

    cli.loop_stop()
    print("\nTodo bien: el PC se anuncia y obedece.")
    print("Probalo de verdad desde el HomeDeck: menu -> PC -> Apagar PC.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
