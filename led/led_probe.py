#!/usr/bin/env python3
"""
led_probe.py — sonda "a la mala" para la tira ELK-BLEDOM.

led-ble no reconoce esta variante, así que hablamos BLE directo con bleak:
  1) lista el GATT (servicios + características con sus propiedades),
  2) manda el comando ELK-BLEDOM "prender + ROJO" a CADA característica
     escribible, con una pausa, para ver cuál controla la tira.

Correr:  ~/venv/bin/python led_probe.py   (tira encendida, BT del celu APAGADO)
Decime en qué UUID la tira se puso ROJA -> esa es la característica de control.
"""
import asyncio
from bleak import BleakScanner, BleakClient

MAC = "BE:58:30:00:5B:BB"

# Comandos ELK-BLEDOM (variante más común, 9 bytes, terminan en 0xef).
CMD_ON  = bytes.fromhex("7e0004f00001ff00ef")   # prender
CMD_RED = bytes.fromhex("7e000503ff000000ef")   # color RGB = rojo
CMD_OFF = bytes.fromhex("7e0004000000ff00ef")   # apagar


async def main():
    dev = await BleakScanner.find_device_by_address(MAC, timeout=20)
    if not dev:
        print("No la encontré. ¿Encendida? ¿Bluetooth del CELU apagado?")
        return

    async with BleakClient(dev) as client:
        print("CONECTADO:", client.is_connected, "\n=== GATT ===")
        writables = []
        for svc in client.services:
            print(f"[Service] {svc.uuid}")
            for ch in svc.characteristics:
                print(f"    {ch.uuid}  ({','.join(ch.properties)})")
                if {"write", "write-without-response"} & set(ch.properties):
                    writables.append(ch)

        print(f"\nEscribibles: {[c.uuid for c in writables]}\n=== PRUEBAS ===")
        for ch in writables:
            try:
                print(f">> {ch.uuid}: ON + ROJO  (mirá la tira 3s)")
                await client.write_gatt_char(ch, CMD_ON, response=False)
                await asyncio.sleep(0.4)
                await client.write_gatt_char(ch, CMD_RED, response=False)
                await asyncio.sleep(3)
            except Exception as e:
                print(f"   falló: {e}")

        for ch in writables:                     # apagar a la que haya respondido
            try:
                await client.write_gatt_char(ch, CMD_OFF, response=False)
            except Exception:
                pass
        print("\nLISTO. Decime en qué '>> UUID' la tira se puso ROJA.")


asyncio.run(main())
