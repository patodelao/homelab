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
| ¿Anda el camino directo? | `curl.exe -s http://192.168.1.60/directo` (en bash, `curl`) |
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
| `labo/sensor/rele/directo` | → | JSON del camino directo: cuántas tramas le llegaron, cuántas con firma mala, cuántas contestó (ver abajo) |
| `homeassistant/light/labo_rele/config` | → | discovery para HA (retenido) |

## El camino directo con el HomeDeck (ESP-NOW, experimental)

> **Experimental, no confiable.** Este camino dio demasiados problemas para
> contar con él: la lámpara se maneja por MQTT. Lo de abajo queda como
> referencia de lo que se intentó.

Además de MQTT, el nodo escucha al **HomeDeck directo**, por ESP-NOW: la misma
radio del WiFi, pero de aparato a aparato, sin router ni broker. Si se cuelga el
router o se apaga el Mac mini, la lámpara se sigue prendiendo desde el reloj.
Bluetooth no era opción: el ESP8266 no tiene.

Las tramas van **firmadas** (HMAC-SHA256) con `directo_clave` de `secrets.ini`,
la misma `RELE_DIRECTO_CLAVE` del `secrets.h` del reloj, y llevan sesión,
contador y nonce para que una orden grabada no se pueda repetir. El formato y
las reglas están en [`../comun/rele_directo_trama.h`](../comun/rele_directo_trama.h),
que comparten los dos firmwares. Sin clave el camino queda cerrado y el nodo
anda como antes.

Lo que no es obvio, medido el 28-10-2026 con el reloj escuchando el aire:

- **En 11g este ESP8266 no oye 802.11b**, que es lo que ESP-NOW usa por
  defecto (1 Mbps). El reloj manda a 6 Mbps, la tasa más lenta de 11g, y con eso
  llega todo.
- **El relé contesta por difusión**, no al reloj. De a uno, el ESP8266 pone la
  MAC de destino en la dirección 3 de la trama (donde ESP-NOW lleva
  `ff:ff:ff:ff:ff:ff`), y el ESP-IDF 5 del reloj la descarta. Las respuestas
  llegaban, dirigidas a él, y ESP-NOW no las entregaba. La firma y el nonce
  dicen igual para quién son.
- Fijar la tasa con `wifi_set_user_fixed_rate` o `wifi_set_user_rate_limit` no
  cambia la de ESP-NOW. Y el rol (`COMBO`/`CONTROLLER`) da lo mismo.

Sin router, el ESP8266 recorre los 13 canales buscándolo, y ESP-NOW solo
funciona si los dos están en el **mismo canal**. Por eso:

- el nodo guarda en flash el canal del router (solo cuando cambia);
- tras 10 s sin red **se queda quieto en ese canal**, y cada 60 s sale 8 s a
  buscar el router;
- el reinicio de rescate (15 min sin red) espera a que la lámpara esté
  **apagada**: reiniciar la apaga, y sin router puede ser justo que la estén
  usando por este camino;
- el intento de conectar al broker espera 1,5 s y no 5: con el Mac mini apagado,
  esos 5 s eran 5 s sin atender al reloj.

Cómo ver si anda:

```bash
ssh homelab "mosquitto_sub -v -t labo/sensor/rele/directo -C 1"
curl -s http://192.168.1.60/directo
```

El primero cuenta lo que le llega al relé; el segundo, lo que ve el reloj (si
el relé está vivo, la señal de la última respuesta, el canal). Con
`http://192.168.1.60/directo?reafirmar=1` el reloj recorre el camino entero sin
cambiar la luz: pregunta cómo está y le manda eso mismo como orden.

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

**El 23-11-2026 subió a 13 dBm**, por el camino directo. La potencia es también
la de las respuestas al HomeDeck, que está lejos del relé, y con 11 dBm le
llegaban a −96 dBm, por debajo del borde. Medido con el relé en su placa,
20 `reafirmar` desde el reloj y pings desde el notebook:

| dBm | Directo: perdidas | Directo: RTT típico | Router: pérdida de ping |
|---|---|---|---|
| 11 | **17 de 26** | ~1,6 s (reintentos) | 0 % (50) |
| **13** | **1 de 41** | 15–260 ms | **0 % (250)** |
| 14 | 0 de 43 | 15–30 ms | 3,5 % (200) |

13 es el punto donde el directo deja de perder sin que el router lo note.

> **¿Y el 11n?** El 28-10-2026, en 802.11n pero ya con 11 dBm, 320 pings dieron
> 0 % de pérdida. Así que lo que rompía el 11n quizá era la potencia de fábrica, y
> no el 11n. Se quedó en 11g igual: anda, y ESP-NOW ya está resuelto para 11g.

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
   completan `wifi_ssid` / `wifi_password` / `ota_password`, y `directo_clave`
   con la misma clave que `RELE_DIRECTO_CLAVE` en el `secrets.h` del HomeDeck
   (ver *El camino directo*). Los ESP8266 solo ven la red de **2,4 GHz**
   (la de la casa).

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

Cada subida reinicia el nodo, y el reinicio **apaga la lámpara** (arranca en
OFF, ver `POWER_ON_STATE`), con un parpadeo corto por el "click" de GPIO0.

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
