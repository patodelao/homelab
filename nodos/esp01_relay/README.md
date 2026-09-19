# esp01_relay — ESP-01S + módulo relé (luz WiFi del home-lab)

Nodo **ESP-01S** con módulo relé (variante controlada por **GPIO0**) que expone una
**luz on/off** en Home Assistant por MQTT (se agrega sola por Discovery) y queda
en la flota siguiendo las convenciones del minitool. Se actualiza por **OTA**.

> El node_id es genérico (`rele`): si en vez de una lámpara le conectás otra carga,
> el firmware sirve igual; solo cambiarías el tipo/nombre de la entidad en HA.

Modelado en [`../esp8266_sensor`](../esp8266_sensor) (mismo patrón de WiFi/MQTT/OTA
no bloqueante, LWT, telemetría de salud).

## El hardware, en 30 segundos

- **ESP-01S**: mismo ESP8266 que el NodeMCU, pero con pocos pines. Clave: **GPIO0**
  decide el arranque → `HIGH` = corre tu programa, `LOW` = modo flasheo. En esta
  placa GPIO0 **también** mueve el relé (por eso hace un "click" al bootear).
- **Módulo relé (transistor)**: el relé cuelga de **GPIO0** vía un transistor.
- **Adaptador IOTMCU "ESP Prog v1.0" (CH340)**: pelado, **sin auto-flasheo**; su
  botón es solo **reset**. Se flashea poniendo GPIO0 a GND a mano (ver abajo).

## MQTT

Broker: la **Mosquitto del servidor** (Mac mini, `192.168.1.104`), anónima en la LAN.
HA corre en esa misma máquina, así que el nodo **se autoanuncia a HA** publicando su
discovery en `homeassistant/…`. La IP va fija en el firmware: el servidor necesita su
reserva DHCP (ver [`../../servidor/README.md`](../../servidor/README.md)).

| Topic | Dir | Payload |
|---|---|---|
| `labo/nodo/rele/set` | ← | `ON` / `OFF` / `toggle` |
| `labo/nodo/rele/state` | → | `ON` / `OFF` (retenido) |
| `labo/nodo/rele/status` | → | `online` / `offline` (LWT, retenido) |
| `labo/nodo/rele/ip` | → | IP del nodo (para el OTA) |
| `labo/nodo/rele/cmd` | ← | `reset` / `estado` |
| `labo/sensor/rele/rssi\|uptime\|heap` | → | telemetría de salud |
| `homeassistant/light/labo_rele/config` | → | discovery para HA (retenido) |

## Preparar y flashear

1. Creá tu `secrets.ini` (WiFi + clave OTA):
   ```bash
   copy secrets.ini.example secrets.ini
   ```
   y completá `wifi_ssid` / `wifi_password` / `ota_password`.

2. **Primer flasheo, POR CABLE** — este adaptador no tiene auto-flasheo, así que
   hay que meter GPIO0 a GND a mano:
   - **Desenchufá** el USB.
   - Puenteá **`IO0`** con **`GND`** (jumper o pinza). En la serigrafía de abajo:
     `IO0` va debajo de `RST`, `GND` en la esquina junto a `TX`. Solo `IO0`↔`GND`
     — **nunca** `3V3` a GND.
   - Con el puente puesto, **enchufá el USB** → arranca en modo download.
   - **Sacá el puente** y subí:
     ```bash
     pio run -e esp01s -t upload
     ```
   - Al terminar, desenchufá/enchufá el USB (sin puente) → corre.

   > Chequeo con el monitor a **74880**: `boot mode:(1,x)` = download (con puente),
   > `(3,x)` = run normal.

3. Ver el monitor (115200):
   ```bash
   pio device monitor -e esp01s
   ```

4. **Actualizaciones siguientes, POR WiFi (OTA)** — sin volver a tocar el adaptador:
   ```bash
   pio run -e rele_ota -t upload
   ```
   (Si `rele.local` no resuelve en Windows, usá la IP que quedó en `labo/nodo/rele/ip`.)

## Ajustes

- **Nivel activo del relé:** por defecto `RELE_ON = HIGH`. Si al mandar `ON` el relé
  queda al revés, invertí `RELE_ON`/`RELE_OFF` en [`src/main.cpp`](src/main.cpp) y
  reflasheá (ya por OTA, es rápido).
- **Estado al arrancar** (`POWER_ON_STATE` en [`src/main.cpp`](src/main.cpp)):
  `0` = siempre OFF (seguro, por defecto) · `1` = siempre ON · `2` = restaurar el
  último estado (lo guarda en flash) — útil para que la lámpara "recuerde" tras un
  corte de luz. El "click" de boot es inevitable en esta placa (GPIO0 es pin de boot).
- **Resync con HA:** si Home Assistant se reinicia, el nodo re-anuncia su discovery
  y estado solo (escucha `homeassistant/status`), así la luz no queda "no disponible".
- Si el flasheo por cable falla (`espComm`/timeout), revisá el jumper `IO0↔GND` y que
  el módulo esté bien orientado; si persiste, suele ser el regulador 3.3V del adaptador
  (brownout).
