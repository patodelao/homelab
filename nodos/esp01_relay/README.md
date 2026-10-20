# esp01_relay — la lámpara del escritorio (ESP-01S + módulo relé)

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

Cambiar la potencia sin flashear (borrar el retenido vuelve al default):

```bash
ssh homelab "mosquitto_pub -r -t labo/config/rele/tx_dbm -m 11"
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

1. Crea tu `secrets.ini` (WiFi + clave OTA):
   ```bash
   copy secrets.ini.example secrets.ini
   ```
   y completa `wifi_ssid` / `wifi_password` / `ota_password`. Los ESP8266 solo
   ven la red de **2,4 GHz** (`MOVISTAR-31A`).

2. **Modo flasheo**, a mano, porque este adaptador no lo hace solo:
   - ESP-01S **en el adaptador** (no en la placa del relé).
   - Puentea **`IO0`** con **`GND`**. En la serigrafía de abajo, `IO0` está
     debajo de `RST` y `GND` en la esquina junto a `TX`. Solo `IO0`↔`GND`:
     **nunca** `3V3` a GND.
   - Con el puente **firme**, enchufa el USB o aprieta el botón (reset).
   - **Deja el puente puesto** durante la subida. Como DTR/RTS no tocan el chip,
     no estorba, y así no depende de sacarlo justo a tiempo.

   ```bash
   pio run -e esp01s -t upload --upload-port COM7
   ```

   Al terminar, saca el puente y aprieta reset.

Gotchas reales (20-10-2026):

- **El puerto cambia de número** al re-enchufar el adaptador (salió como COM10
  y como COM7). Míralo en el Administrador de dispositivos: *USB-SERIAL CH340*.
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

**No está comprobado con los arreglos de WiFi.** El 20-10-2026, todavía con
802.11n y el ahorro de energía activado, fallaba siempre: "No Answer" a la
invitación, y cuando se autenticaba, "Error Uploading" a mitad de la subida. La
causa era el enlace que perdía paquetes, no el firewall: desde el servidor, por
cable, fallaba igual. Si algún día hace falta, pruébalo primero; si falla, el cable
es lo seguro.

## Ajustes

- **Nivel activo del relé:** `RELE_ON = HIGH` (comprobado). Si se cambia de placa,
  la prueba dice cuál corresponde.
- **Estado al arrancar** (`POWER_ON_STATE` en [`src/main.cpp`](src/main.cpp)):
  `0` = siempre OFF (seguro, por defecto) · `1` = siempre ON · `2` = restaurar el
  último estado (lo guarda en flash). Se queda en `0`: que la lámpara no se
  prenda sola a las 3 AM cuando vuelve la luz.
- **Resync con HA:** si Home Assistant se reinicia, el nodo re-anuncia su discovery
  y estado solo (escucha `homeassistant/status`), así la luz no queda "no
  disponible".
