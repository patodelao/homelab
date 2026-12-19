#!/usr/bin/env python3
"""
alcance_ble.py — ¿el servidor alcanza a la ampolleta Tuya solo-Bluetooth?

Antes de escribir el puente conviene saber si el BT 4.0 del Mac llega a la
ampolleta desde donde va a quedar. Este script NO cambia nada en la ampolleta:

  1) escucha los anuncios BLE durante un rato y marca los que son Tuya
     (fabricante 0x07D0 o servicio 0xA201/0xFD50), con su RSSI min/prom/max;
  2) con --mac, ademas intenta CONECTARSE varias veces y mide cuanto tarda.
     Conectar es la prueba de verdad: un anuncio debil se puede ver y aun asi
     no sostener una conexion.

Uso (en el servidor; la ampolleta prendida y el BT del celu APAGADO, porque
una ampolleta conectada a la app deja de anunciarse):

    ~/venv/bin/python alcance_ble.py                 # 30 s de escucha
    ~/venv/bin/python alcance_ble.py -t 60 --todos   # tambien los no-Tuya
    ~/venv/bin/python alcance_ble.py --mac AA:BB:CC:DD:EE:FF --conectar 5

Puede correr con homelab-led andando: escanear y la tira conectada conviven.
"""
import argparse
import asyncio
import statistics
import time

from bleak import BleakClient, BleakScanner

TUYA_FABRICANTE = 0x07D0
TUYA_SERVICIOS = ("0000a201", "0000fd50")
# Bluetooth mesh (SIG): muchas ampolletas "solo-BT" de Smart Life son mesh y no
# usan el protocolo Tuya BLE punto a punto. 1827 = sin provisionar, 1828 = proxy.
MESH_SERVICIOS = {"00001827": "mesh-sin-provisionar", "00001828": "mesh-proxy"}
# Caracteristicas del protocolo Tuya BLE (las usa el puente que viene despues).
CHAR_NOTIFY = "00002b10-0000-1000-8000-00805f9b34fb"
CHAR_WRITE = "00002b11-0000-1000-8000-00805f9b34fb"


def es_tuya(adv):
    if TUYA_FABRICANTE in adv.manufacturer_data:
        return True
    uuids = list(adv.service_uuids) + list(adv.service_data)
    return any(u.lower().startswith(TUYA_SERVICIOS) for u in uuids)


def tipo_mesh(adv):
    uuids = list(adv.service_uuids) + list(adv.service_data)
    for u in uuids:
        t = MESH_SERVICIOS.get(u.lower()[:8])
        if t:
            return t
    return None


def veredicto(rssi):
    """Regla gruesa para BLE 4.0 con antena interna."""
    if rssi >= -70:
        return "bien: conexion estable"
    if rssi >= -80:
        return "justo: deberia andar, puede tardar en conectar"
    if rssi >= -90:
        return "limite: conexiones que se caen"
    return "no alcanza"


async def escuchar(segundos, mac, todos):
    vistos = {}  # address -> {"nombre", "tuya", "rssi": []}

    def cb(dev, adv):
        if mac and dev.address.upper() != mac:
            return
        tuya = es_tuya(adv) or bool(tipo_mesh(adv))
        if not (tuya or todos or mac):
            return
        d = vistos.setdefault(dev.address, {"nombre": None, "tuya": tuya, "rssi": [],
                                            "fab": set(), "uuids": set(), "mesh": None})
        d["nombre"] = adv.local_name or d["nombre"]
        d["tuya"] = d["tuya"] or tuya
        d["mesh"] = d["mesh"] or tipo_mesh(adv)
        d["fab"].update(f"0x{k:04X}" for k in adv.manufacturer_data)
        d["uuids"].update(u[4:8] if u.endswith("-0000-1000-8000-00805f9b34fb") else u
                          for u in list(adv.service_uuids) + list(adv.service_data))
        d["rssi"].append(adv.rssi)

    print(f"escuchando {segundos} s...")
    async with BleakScanner(detection_callback=cb):
        await asyncio.sleep(segundos)

    if not vistos:
        print("\nNingun dispositivo Tuya a la vista. ¿Ampolleta prendida? "
              "¿Celu con BT apagado? Proba con --todos para ver que si se ve.")
        return

    print(f"\n{'MAC':17}  {'nombre':18} tuya  anuncios  rssi min/prom/max  veredicto")
    filas = sorted(vistos.items(), key=lambda kv: -statistics.median(kv[1]["rssi"]))
    for addr, d in filas:
        r = d["rssi"]
        med = round(statistics.median(r))
        print(f"{addr:17}  {(d['nombre'] or '-')[:18]:18} {'si' if d['tuya'] else 'no':4}  "
              f"{len(r):8}  {min(r):4} / {med:4} / {max(r):4}   {veredicto(med)}")
        extra = []
        if d["mesh"]:
            extra.append(f"MESH ({d['mesh']})")
        if d["fab"]:
            extra.append("fabricante " + ",".join(sorted(d["fab"])))
        if d["uuids"]:
            extra.append("servicios " + ",".join(sorted(d["uuids"])))
        if extra:
            print(f"{'':19}{' · '.join(extra)}")
    print(f"\n(un anuncio cada ~{segundos / max(len(filas[0][1]['rssi']), 1):.1f} s "
          f"del mas fuerte; menos anuncios de lo normal tambien es senal de borde)")


async def conectar(mac, veces):
    print(f"\nconectando a {mac}, {veces} veces...")
    ok, tiempos = 0, []
    for i in range(1, veces + 1):
        t0 = time.monotonic()
        try:
            dev = await BleakScanner.find_device_by_address(mac, timeout=15)
            if not dev:
                print(f"  {i}: no aparece en el scan")
                continue
            async with BleakClient(dev, timeout=20) as c:
                dt = time.monotonic() - t0
                chars = {ch.uuid for s in c.services for ch in s.characteristics}
                proto = "si" if {CHAR_NOTIFY, CHAR_WRITE} <= chars else "NO"
                print(f"  {i}: conectada en {dt:.1f} s (caracteristicas Tuya BLE: {proto})")
                ok += 1
                tiempos.append(dt)
        except Exception as e:
            print(f"  {i}: fallo tras {time.monotonic() - t0:.1f} s: {e}")
        await asyncio.sleep(2)
    print(f"\n{ok}/{veces} conexiones"
          + (f", promedio {statistics.mean(tiempos):.1f} s" if tiempos else ""))


async def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[1])
    ap.add_argument("-t", type=int, default=30, help="segundos de escucha (30)")
    ap.add_argument("--mac", help="seguir solo esta MAC")
    ap.add_argument("--todos", action="store_true", help="mostrar tambien los no-Tuya")
    ap.add_argument("--conectar", type=int, default=0, metavar="N",
                    help="con --mac: intentar conectarse N veces")
    a = ap.parse_args()
    mac = a.mac.upper() if a.mac else None
    await escuchar(a.t, mac, a.todos)
    if mac and a.conectar:
        await conectar(mac, a.conectar)


if __name__ == "__main__":
    asyncio.run(main())
