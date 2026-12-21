# esp01_relay — la lámpara del escritorio (ESP-01S + módulo relé)

> **Fuera de servicio desde el 21-12-2026.** El relé dejó de hacer clic y se
> sacó para revisarlo. La lámpara es ahora una ampolleta Bluetooth siempre
> enchufada ([`tuya_beacon/`](../../servidor/tuya_beacon/README.md)), y nada de
> la casa usa este nodo. Ojo: si se conecta al WiFi, se vuelve a presentar solo
> en Home Assistant como `light.lampara_escritorio`.

Nodo **ESP-01S** sobre un módulo relé (variante controlada por **GPIO0**) que
prende y apaga la **lámpara del escritorio**. En Home Assistant es
**`light.lampara_escritorio`**: se agrega sola por MQTT Discovery, está en el panel
(*Casa → Pieza*) y entra en las escenas *Buenas noches*, *Modo peli* y *Modo
escritorio*.

Hay dos programas en `src/`, cada uno con su entorno de PlatformIO:

| Entorno | Programa | Para qué |
|---|---|---|
| `esp01s` | [`src/main.cpp`](src/main.cpp) | el firmware: WiFi + MQTT + OTA + discovery de HA |
| `prueba` | [`src/prueba.cpp`](src/prueba.cpp) | probar el hardware y la red **antes** de colgarle la lámpara |

> El node_id es genérico (`rele`) a propósito: si mañana el relé maneja otra cosa,
> solo cambia `HA_NAME` en `main.cpp`.

## Comandos

Subir el firmware, en el notebook, desde esta carpeta:

```bash
scp homelab:/home/macmini/homelab/firmware/esp01_relay-secrets.ini secrets.ini   # si no está
pio run -e rele_ota -t upload          # por WiFi, ~11 s (la lámpara se apaga al reiniciar)
pio run -e esp01s -t upload --upload-port /dev/ttyUSB0   # por cable, en modo flasheo (ver abajo)
```

Mirarlo, desde cualquier terminal:

| Para | Comando |
|---|---|
| ¿Está en el broker? | `ssh homelab mosquitto_sub -h 127.0.0.1 -v -W 2 -t labo/nodo/rele/#` |
| ¿Pierde paquetes? | `ssh homelab sudo ping -i 0.2 -c 150 -q 192.168.1.61` |

## El hardware, en 30 segundos

- **ESP-01S**: el mismo ESP8266 del NodeMCU, con pocos pines. **GPIO0** decide el
  arranque: `HIGH` = corre el programa, `LOW` = modo flasheo. En esta placa GPIO0
  **también** mueve el relé.
- **Módulo relé**: el relé cuelga de GPIO0 vía un transistor y es **activo en
  alto** (comprobado con la prueba el 20-10-2026). Como GPIO0 arranca en `HIGH`,
  hace un "click" corto al encender; el firmware lo apaga apenas corre.
- **Adaptador USB "ESP Prog v1.0" (CH340)**: pelado, **sin auto-flasheo**. Su botón
  es solo reset, y las líneas DTR/RTS no tocan el chip.

## Conectar la lámpara (220 V)

> **Todo desenchufado mientras se cablea.** Los bornes del relé quedan con 220 V a
> la vista: el módulo va dentro de una caja cerrada, nunca suelto sobre el
> escritorio.

1. En el cordón de la lámpara, **corta uno solo de los dos cables**. El otro
   sigue entero.
2. Un extremo del corte va al borne **`COM`** y el otro al **`NO`** (normalmente
   abierto). `NC` queda libre. Con `NO`, si el módulo pierde los 5 V o el ESP se
   cuelga, la lámpara queda **apagada**: es el modo seguro.
3. Alimenta el módulo con **5 V** en `VCC`/`GND` (un cargador USB de celular sirve).
4. El interruptor propio de la lámpara queda **encendido** para siempre: desde
   ahora manda el relé.

El relé típico de estas placas (SRD-05VDC) aguanta 10 A a 250 V, así que una
lámpara de escritorio no le hace ni cosquillas. Revisa lo impreso en el tuyo si
algún día le cuelgas algo grande.

## MQTT

Broker: la **Mosquitto del servidor** (Mac mini, `192.168.1.104`), anónima en la
LAN. HA corre en esa misma máquina y el nodo se **autoanuncia** publicando su
discovery en `homeassistant/…`. La IP del broker y la del nodo viven en
[`include/red_casa.h`](include/red_casa.h), compartido por los dos programas.

| Topic | Dir | Payload |
|---|---|---|
| `labo/nodo/rele/set` | ← | `ON` / `OFF` / `toggle` |
| `labo/nodo/rele/state` | → | `ON` / `OFF` (retenido) |
| `labo/nodo/rele/status` | → | `online` / `offline` (LWT, retenido) |
| `labo/nodo/rele/ip` | → | IP del nodo |
| `labo/nodo/rele/cmd` | ← | `reset` / `estado` — **no le llega**: la ACL del broker le niega `labo/nodo/+/cmd` a los anónimos. Para usarlo, definir `MQTT_USER`/`MQTT_PASS` |
| `labo/config/rele/tx_dbm` | ← | potencia del WiFi en dBm (retenido, ver abajo) |
| `labo/sensor/rele/rssi\|uptime\|heap` | → | telemetría de salud |
| `homeassistant/light/labo_rele/config` | → | discovery para HA (retenido) |

## WiFi con el router WiFi 6

El router de la casa (**Mitrastar GPT-2742GX4X5 v6**, WiFi 6) y el ESP8266 no se
llevan bien tal como viene de fábrica. Con −32 dBm de señal, o sea pegado al
router, el nodo perdía **la mitad de los paquetes**, tardaba ~30 s en "ver" la
red al arrancar y el broker lo cortaba por keepalive cada 23 s. Con el router
anterior andaba bien. Lo que lo arregla, todo en `wifiIniciar()`:

| Ajuste | Por qué |
|---|---|
| `WiFi.setPhyMode(WIFI_PHY_MODE_11G)` | en 802.11n con este router pierde ~50 %; en 11g, ~20 %. A un relé la velocidad le sobra |
| `WiFi.setSleepMode(WIFI_NONE_SLEEP)` | sin esto el radio duerme entre beacons y una orden de HA llega con segundos de atraso |
| `WiFi.setOutputPower(11)` | a tope (20,5 dBm) y tan cerca, el router no le entiende bien (paquetes duplicados). Arranca en `TX_DBM_DEFAULT` y se ajusta en vivo con el retenido `labo/config/rele/tx_dbm` |
| IP fija `192.168.1.61` | como el HomeDeck: si el DHCP del router se cuelga tras un corte de luz, la lámpara no queda muerta |

Barrido de potencia en la placa del relé, ya con 11g y sin ahorro (150 pings cada
uno, 20-10-2026):

| dBm | 8 | **11** | 14 | 17 | 20,5 (fábrica) |
|---|---|---|---|---|---|
| Pérdida | 0 % | **0 %** | 0,7 % | 12 % | 63 % |
| RTT promedio | 2,4 ms | 3,0 ms | 4,2 ms | 11 ms | 31 ms |

Quedó en **11 dBm** (retenido en el broker): con eso, una orden de HA se confirma
en 11–32 ms. Ojo: el binario instalado ese día trae `TX_DBM_DEFAULT = 14` y arranca
así hasta que le llega el retenido; el fuente ya dice 11 para el próximo flasheo.

**El 23-11-2026 subió a 13 dBm**, por un enlace directo con el HomeDeck
(ESP-NOW) que después se quitó del firmware porque no era confiable. Quedó en
13 porque al router le da lo mismo: 0 % de pérdida en 250 pings.

> **¿Y el 11n?** El 28-10-2026, en 802.11n pero ya con 11 dBm, 320 pings dieron
> 0 % de pérdida. Así que lo que rompía el 11n quizá era la potencia de fábrica, y
> no el 11n. Se quedó en 11g igual: anda.

Cambiar la potencia sin flashear (borrar el retenido vuelve al default):

```bash
ssh homelab "mosquitto_pub -r -t labo/config/rele/tx_dbm -m 13"
```

Medir el enlace desde el servidor (lo sano es 0 % de pérdida):

```bash
ssh homelab "sudo ping -i 0.2 -c 150 -q 192.168.1.61"
```

## Probar el hardware (entorno `prueba`)

Antes de colgarle la lámpara. No usa MQTT ni HA:

1. **Mueve el relé con un patrón disparejo** que delata su nivel activo sin
   necesidad de cable: GPIO0 en `HIGH` 1 s y en `LOW` 3 s. El LED azul del ESP se
   prende con el `HIGH`. Si el relé se activa **1 s de cada 4**, es activo en
   alto (`RELE_ON = HIGH`, como viene). Si se activa **3 de cada 4**, hay que
   invertir `RELE_ON`/`RELE_OFF`. Si **nunca hace click**, la placa no maneja el
   relé por GPIO0: algunos módulos "ESP-01 relay" traen un microcontrolador
   aparte que recibe órdenes por serie, y este firmware no sirve para esos.
2. **Prueba el WiFi y el broker** y lo cuenta por serie (115200): IP, RSSI y si
   el `192.168.1.104:1883` contesta. Si no ve la red, te dice por qué (2,4 GHz,
   clave mala…).
3. **Deja el OTA abierto** con el mismo hostname y clave que el firmware.

```bash
pio run -e prueba -t upload
pio device monitor -e prueba
```

## Flashear por cable

1. Trae `secrets.ini` del servidor, donde está la copia buena (600, dentro del
   respaldo semanal):
   ```bash
   scp homelab:~/homelab/firmware/esp01_relay-secrets.ini secrets.ini
   ```
   Hasta el 20-11-2026 vivía solo en el PC con Windows y se perdió al
   reinstalarlo, con la clave OTA adentro: por eso hubo que volver al cable. Si
   alguna vez hay que armarlo de cero, se copia de `secrets.ini.example` y se
   completan `wifi_ssid` / `wifi_password` / `ota_password`. Si el
   `secrets.ini` viejo todavía trae `directo_clave`, ya no se usa. Los ESP8266
   solo ven la red de **2,4 GHz** (la de la casa).

2. **Modo flasheo**, a mano, porque este adaptador no lo hace solo:
   - ESP-01S **en el adaptador** (no en la placa del relé).
   - Puentea **`IO0`** con **`GND`**. En la serigrafía de abajo, `IO0` está
     debajo de `RST` y `GND` en la esquina junto a `TX`. Solo `IO0`↔`GND`:
     **nunca** `3V3` a GND.
   - Con el puente **firme**, enchufa el USB o aprieta el botón (reset).
   - **Deja el puente puesto** durante la subida. Como DTR/RTS no tocan el chip,
     no estorba, y así no depende de sacarlo justo a tiempo.

   ```bash
   pio run -e esp01s -t upload --upload-port /dev/ttyUSB0
   ```

   Al terminar, saca el puente y aprieta reset.

Gotchas reales (20-10-2026):

- **El puerto cambia de número** al re-enchufar el adaptador (`/dev/ttyUSB0`,
  `/dev/ttyUSB1`…). Míralo con `ls /dev/ttyUSB*` o, para confirmar que es el
  CH340, `sudo dmesg | tail` justo después de enchufarlo.
- **`Failed to connect … Timed out waiting for packet header`**: no está en modo
  flasheo, porque el puente no hizo contacto al arrancar. Se confirma escuchando
  el puerto: en modo flasheo el chip **no imprime nada**; si sigue escribiendo,
  arrancó normal.
- **`Invalid head of packet`** a mitad de subida: el chip se reinició (un reset,
  o el puente que se movió). Con el puente puesto basta con volver a subir.
- Chequeo fino con el monitor a **74880**, la velocidad del ROM: `boot mode:(1,x)`
  es modo flasheo y `(3,x)` es arranque normal.

## OTA (por WiFi)

```bash
pio run -e rele_ota -t upload
```

**Anda.** El 28-10-2026 se subió así una docena de veces seguidas, ~11 s cada
una, sin una falla. El 20-10-2026, todavía con 802.11n, potencia de fábrica y
ahorro de energía, fallaba siempre ("No Answer", o "Error Uploading" a mitad):
era el enlace que perdía paquetes.

Cada subida reinicia el nodo, y el reinicio **prende la lámpara** (arranca en
ON, ver `POWER_ON_STATE`), con un parpadeo corto por el "click" de GPIO0.

## Ajustes

- **Nivel activo del relé:** `RELE_ON = HIGH` (comprobado). Si se cambia de placa,
  la prueba dice cuál corresponde.
- **Estado al arrancar** (`POWER_ON_STATE` en [`src/main.cpp`](src/main.cpp)):
  `0` = siempre OFF · `1` = siempre ON · `2` = restaurar el último estado (lo
  guarda en flash). Desde dic-2026 va en `1`: la lámpara lleva la ampolleta
  Bluetooth, que se prende y apaga sola, y el relé debe darle corriente apenas
  arranca. Con `0` la lámpara quedaba sin luz tras cada corte o reinicio.
- **Resync con HA:** si Home Assistant se reinicia, el nodo re-anuncia su discovery
  y estado solo (escucha `homeassistant/status`), así la luz no queda "no
  disponible".
