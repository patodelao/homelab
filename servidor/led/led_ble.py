#!/usr/bin/env python3
"""
led_ble.py — puente BLE <-> MQTT para la tira ELK-BLEDOM.

Expone la tira como una LUZ en Home Assistant vía MQTT Discovery (schema json):
encender/apagar, color RGB y brillo. HA no necesita ninguna config: al arrancar,
el puente publica el 'config' retenido y HA la agrega sola.

  BLE : MAC BE:58:30:00:5B:BB, se escribe en la característica 0000fff3
        (write-without-response). led-ble NO soporta esta variante, así que
        mandamos los comandos ELK-BLEDOM crudos con bleak (ya probados).
  MQTT: broker local 127.0.0.1 (no depende del .108).

Corre con el venv:  /home/macmini/venv/bin/python led_ble.py   (servicio homelab-led).
"""
import asyncio
import json
import logging

from bleak import BleakClient, BleakScanner
import aiomqtt

logging.basicConfig(level=logging.INFO, format="%(asctime)s %(message)s")
log = logging.getLogger("led")

MAC    = "BE:58:30:00:5B:BB"
CHAR   = "0000fff3-0000-1000-8000-00805f9b34fb"
BROKER = "127.0.0.1"

T_SET   = "labo/actuador/led/set"
T_STATE = "labo/actuador/led/state"
T_AVAIL = "labo/actuador/led/avail"
T_DISC  = "homeassistant/light/labo_led/config"

DISCOVERY = {
    "schema": "json",
    "name": None,                  # hereda el del device (no duplica el entity_id)
    "unique_id": "labo_led",
    "command_topic": T_SET,
    "state_topic": T_STATE,
    "availability_topic": T_AVAIL,
    "supported_color_modes": ["rgb"],   # rgb ya incluye brillo
    "device": {"identifiers": ["labo_led"], "name": "Tira LED",
               "manufacturer": "ELK-BLEDOM"},
}


# --- Comandos ELK-BLEDOM (9 bytes, terminan en 0xef) — variante ya verificada ---
def c_power(on):
    return bytes([0x7e, 0x00, 0x04, 0xf0 if on else 0x00,
                  0x00, 0x01 if on else 0x00, 0xff, 0x00, 0xef])

def c_rgb(r, g, b):
    return bytes([0x7e, 0x00, 0x05, 0x03, r & 0xff, g & 0xff, b & 0xff, 0x00, 0xef])

def c_bright(pct):
    return bytes([0x7e, 0x00, 0x01, max(0, min(100, pct)), 0x00, 0x00, 0x00, 0x00, 0xef])


state = {"state": "OFF", "brightness": 255, "color": {"r": 255, "g": 255, "b": 255}}


def state_json():
    return json.dumps({"state": state["state"], "brightness": state["brightness"],
                       "color_mode": "rgb", "color": state["color"]})


class Strip:
    """Mantiene la conexión BLE y reconecta si se cae al escribir."""
    def __init__(self):
        self.client = None
        self.lock = asyncio.Lock()

    async def _soltar_fantasma(self):
        """Corta una conexion BLE "fantasma" que BlueZ haya dejado abierta.

        Si el proceso anterior murio sin desconectar (reinicio del servicio,
        corte, deploy), BlueZ sigue con la tira conectada. Mientras tiene una
        conexion abierta la tira deja de anunciarse, asi que el scan no la ve
        nunca mas. Sin tira conectada, esto no hace nada.
        """
        proc = await asyncio.create_subprocess_exec(
            "bluetoothctl", "disconnect", MAC,
            stdout=asyncio.subprocess.DEVNULL, stderr=asyncio.subprocess.DEVNULL)
        await proc.wait()
        await asyncio.sleep(2)          # que vuelva a anunciarse

    async def _connect(self):
        dev = await BleakScanner.find_device_by_address(MAC, timeout=10)
        if not dev:
            await self._soltar_fantasma()
            dev = await BleakScanner.find_device_by_address(MAC, timeout=10)
            if dev:
                log.info("habia una conexion fantasma de BlueZ: liberada")
        if not dev:
            raise RuntimeError("tira no encontrada en el scan (¿sin energía?)")
        self.client = BleakClient(dev)
        await self.client.connect()
        log.info("tira BLE conectada")

    async def ensure(self):
        """True si la tira está alcanzable; conecta si hace falta, sin lanzar."""
        async with self.lock:
            if self.client and self.client.is_connected:
                return True
            try:
                await self._connect()
                return True
            except Exception:
                self.client = None
                return False

    async def write(self, data):
        async with self.lock:
            for intento in (1, 2):
                try:
                    if not self.client or not self.client.is_connected:
                        await self._connect()
                    await self.client.write_gatt_char(CHAR, data, response=False)
                    return True
                except Exception as e:
                    log.info(f"write BLE falló (intento {intento}): {e}")
                    self.client = None
                    await asyncio.sleep(1)
            return False


async def apply(strip):
    """Aplica el estado actual a la tira."""
    if state["state"] == "ON":
        await strip.write(c_power(True));  await asyncio.sleep(0.08)
        c = state["color"]
        await strip.write(c_rgb(c["r"], c["g"], c["b"]));  await asyncio.sleep(0.08)
        await strip.write(c_bright(round(state["brightness"] / 255 * 100)))
    else:
        await strip.write(c_power(False))


async def health(strip, mqtt):
    """Publica la disponibilidad según la tira esté energizada/alcanzable — el
    'feedback loop': si la TV corta su puerto USB, la tira pierde energía, el BLE
    se cae y no reconecta -> publicamos 'offline' y en HA la luz pasa a
    'unavailable'. Cuando vuelve la energía -> 'online' de nuevo."""
    last = None
    while True:
        avail = "online" if await strip.ensure() else "offline"
        if avail != last:
            await mqtt.publish(T_AVAIL, avail, retain=True)
            log.info("tira %s", "alcanzable" if avail == "online"
                     else "INALCANZABLE (¿TV/USB apagado?)")
            last = avail
        await asyncio.sleep(8)


async def main():
    strip = Strip()
    while True:
        htask = None
        try:
            will = aiomqtt.Will(T_AVAIL, "offline", retain=True)
            async with aiomqtt.Client(BROKER, will=will) as mqtt:
                await mqtt.publish(T_DISC, json.dumps(DISCOVERY), retain=True)
                await mqtt.publish(T_STATE, state_json(), retain=True)
                await mqtt.subscribe(T_SET)
                log.info("puente listo, escuchando a HA en %s", T_SET)
                htask = asyncio.create_task(health(strip, mqtt))   # feedback de energía
                async for msg in mqtt.messages:
                    try:
                        cmd = json.loads(msg.payload)
                    except Exception:
                        continue
                    if "state" in cmd:
                        state["state"] = "ON" if str(cmd["state"]).upper() == "ON" else "OFF"
                    if "brightness" in cmd:
                        state["brightness"] = max(1, min(255, int(cmd["brightness"])))
                    if isinstance(cmd.get("color"), dict):
                        col = cmd["color"]
                        state["color"] = {"r": int(col.get("r", 255)),
                                          "g": int(col.get("g", 255)),
                                          "b": int(col.get("b", 255))}
                    await apply(strip)
                    await mqtt.publish(T_STATE, state_json(), retain=True)
        except Exception as e:
            log.info(f"loop MQTT caído ({e}), reintento en 5s")
            await asyncio.sleep(5)
        finally:
            if htask:
                htask.cancel()


if __name__ == "__main__":
    asyncio.run(main())
