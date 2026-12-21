# Qué nodo conviene sumar (y cuál no)

Análisis del hardware ESP que hay dado vueltas y de dónde le haría bien al
sistema actual, ordenado por **lo que arregla un problema real** y no por lo que
sería entretenido de armar.

## Lo que hay

| Equipo | Radio | Estado |
|---|---|---|
| ESP-01S + módulo relé | WiFi (sin BT) | fuera de servicio, en revisión: manejaba la lámpara del escritorio ([`esp01_relay/`](esp01_relay)) |
| NodeMCU ESP8266 (el viejo nodo *pieza*) | WiFi (sin BT) | va al [riego](riego/README.md) (firmware listo desde el 23-11-2026; falta armarlo) |
| esp32cam | WiFi + **BT/BLE** | ocupado: lo usa otro proyecto (desde 11-2026) |
| ESP32-S3 Waveshare | WiFi + **BT/BLE** | ocupado: es el [HomeDeck](homedeck) |

Detalle que manda en todo lo que sigue: **los ESP8266 no tienen Bluetooth**.
Cualquier idea que diga "BT" solo puede correr en el esp32cam (o en un ESP32
nuevo).

## Los tres problemas reales que hoy tiene el sistema

### 1. La tira LED cuelga del Bluetooth del Mac mini

> **Descartado (22-11-2026):** el esp32cam se fue a otro proyecto. La tira
> sigue con `led_ble.py` en el servidor. Si vuelve a molestar, el arreglo es
> el mismo con un ESP32 nuevo (clásico o S3, ambos traen BLE).

Hoy `led_ble.py` habla BLE desde el servidor. Eso ata el alcance de la tira a
dónde esté el Mac, y ya nos dio un dolor de cabeza: si el puente muere sin
desconectar, BlueZ deja la tira "conectada", la tira **deja de anunciarse** y el
puente nuevo no la encuentra nunca (está documentado en
[`../servidor/README.md`](../servidor/README.md)).

**El arreglo:** un **esp32cam al lado de la tira**, hablándole BLE de cerca y
exponiéndola por MQTT con los mismos topics de siempre
(`labo/actuador/led/{set,state,avail}`). El servidor deja de usar Bluetooth por
completo, el alcance pasa a ser de un metro, y HA ni se entera del cambio
porque los topics son idénticos.

Cuesta: nada de plata (el esp32cam ya está) y un firmware que replique el
protocolo ELK-BLEDOM, que ya está resuelto y comentado en `led_ble.py`. Es el
que más valor da por peso.

### 2. La TV no se apaga sola

> **Resuelto por otro lado:** el emisor infrarrojo hoy vive en el teclado
> MK-16 ([`servidor/teclado`](../servidor/teclado/README.md)), que maneja las
> dos teles. El NodeMCU con el LED IR fue el primer prototipo de eso, y no
> hace falta rearmarlo.

La automatización *PC apagado → apagar TV* está escrita y activa, pero **no hace
nada**: el emisor infrarrojo vivía en el nodo `pieza`, que se desarmó. Es una
función que el sistema perdió sin que nadie la retirara a propósito.

**El arreglo:** el **NodeMCU ESP8266** con un LED infrarrojo, escuchando
`labo/nodo/pieza/tv`. La biblioteca (IRremoteESP8266) y los códigos de la TV ya
estaban funcionando en ese nodo; es recuperar, no inventar.

Cuesta: un LED IR y un transistor, si no quedaron del armado anterior.

### 3. La presencia se apoya en el WiFi del celular

`binary_sensor.alguien_en_casa` hoy mira si el celular está en la red de la casa.
Funciona, pero se cae cuando Android le corta el WiFi al dormir, y no distingue
"estoy en casa" de "estoy en la pieza".

**El arreglo posible:** un ESP32 con BLE midiendo la señal de una baliza (un
llavero BLE o el reloj). Da presencia **por habitación**, que es lo que haría
que la luz de la pieza se encienda sola al entrar.

Cuesta: una baliza BLE (~US$5). **Ojo con la trampa**: Android randomiza la MAC
del celular, así que rastrear el teléfono directamente no funciona de forma
estable — hay que usar una baliza que anuncie una MAC fija o un UUID iBeacon.
Por eso este es el tercero de la lista y no el primero.

## Lo que NO conviene

- **Un ESP8266 como repetidor WiFi** para la ampolleta del living, que es la que
  tiene señal floja. Un ESP8266 repitiendo WiFi es lento, inestable y agrega un
  punto de falla más en el medio del camino. Si la ampolleta no llega, la
  solución es acercar el punto de acceso o cambiar la ampolleta de tomacorriente.
- **Otro ESP8266 en la red tal cual viene.** El router (Mitrastar WiFi 6) y el
  ESP8266 en 802.11n no se entienden: el relé perdía la mitad de los paquetes
  con señal excelente. Cualquier ESP8266 nuevo tiene que arrancar en 802.11g y
  con la potencia bajada, como [`esp01_relay/`](esp01_relay/README.md#wifi-con-el-router-wifi-6).
- **Volver a colgar sensores del velador.** Se fueron a otro proyecto; el
  sistema no los echa de menos y volver a instalarlos solo suma cosas que
  mantener.

## Recomendación

De los tres problemas, el (2) ya lo resolvió el teclado y el (1) quedó sin
hardware desde que el esp32cam se fue a otro proyecto. Queda la presencia por
BLE, recién cuando haya una baliza. El NodeMCU se va al riego.

Los tres firmwares del repo viejo ya quedaron apuntando al broker correcto
(`192.168.1.104`), así que cualquiera de esos nodos que se enchufe hoy conecta
sin tocar nada más.
