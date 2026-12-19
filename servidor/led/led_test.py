#!/usr/bin/env python3
"""
led_test.py — prueba de control de la tira ELK-BLEDOM desde el servidor (bleak + led-ble).

Solo valida que podemos conectar y encender/apagar/colorear la tira. Si esto anda,
después armamos el puente BLE<->MQTT para que HA la vea como una luz.

Correr con el venv:  ~/venv/bin/python led_test.py
Requisitos: tira ENCENDIDA y app del celu CERRADA (BLE se conecta a un solo aparato).
"""
import asyncio
from bleak import BleakScanner
from led_ble import LEDBLE

MAC = "BE:58:30:00:5B:BB"     # tu ELK-BLEDOM


async def main():
    print(f"Buscando la tira {MAC} (20s)...")
    dev = await BleakScanner.find_device_by_address(MAC, timeout=20)
    if not dev:
        print("NO la encontré. ¿Está encendida? ¿Cerraste la app del celu?")
        return

    print("Encontrada. Conectando...")
    led = LEDBLE(dev)
    await led.update()
    print(f"Conectado OK. on={getattr(led, 'on', '?')}")

    print(">> PRENDIENDO")
    await led.turn_on()
    await asyncio.sleep(2)

    for nombre, rgb in (("ROJO", (255, 0, 0)), ("VERDE", (0, 255, 0)), ("AZUL", (0, 0, 255))):
        try:
            print(f">> {nombre}")
            await led.set_rgb(rgb)
            await asyncio.sleep(2)
        except Exception as e:
            print(f"   set_rgb falló ({e}) -- avisame el error exacto")
            break

    print(">> APAGANDO")
    await led.turn_off()
    await led.stop()
    print("LISTO. Si la tira parpadeó de colores y se apagó, tenemos control.")


asyncio.run(main())
