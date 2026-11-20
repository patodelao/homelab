# Arquitectura del home-lab

Un **servidor** (Mac mini con Debian) corre **Home Assistant** y un **broker
MQTT**, y los dispositivos de la casa se manejan **localmente, sin nube**. Este
documento junta lo que cruza todas las carpetas: qué hay, cómo se hablan, qué
está cerrado y por qué. El detalle de cada pieza está en su propio README.

## Los dispositivos

| Dispositivo | Dónde | Cómo se conecta | En HA | Carpeta |
|---|---|---|---|---|
| Ampolleta A60 Westinghouse | living | WiFi, Tuya local (v3.5) | `light.ampolleta` | [`servidor/tuya/`](../servidor/tuya) |
| Interruptor de la luz de arriba | pieza | WiFi, Tuya local (v3.3) | `light.luz_pieza` | [`servidor/tuya/`](../servidor/tuya) |
| Tira LED ELK-BLEDOM | escritorio | Bluetooth desde el servidor | `light.tira_led` | [`servidor/led/`](../servidor/led) |
| Lámpara de escritorio (relé ESP-01S) | escritorio | WiFi, MQTT, y ESP-NOW directo con el HomeDeck | `light.lampara_escritorio` | [`firmware/esp01_relay/`](../firmware/esp01_relay) |
| **HomeDeck** (control de escritorio) | escritorio | WiFi, MQTT | nodo `homedeck` | [`firmware/homedeck/`](../firmware/homedeck) |
| **MK-16** (teclado de 16 teclas) | escritorio | USB o Bluetooth clásico, al servidor | dispositivo `MK-16` | [`servidor/teclado/`](../servidor/teclado) |
| PC de escritorio | escritorio | MQTT, desde `pc_agente.py` | `binary_sensor.pc_escritorio` | [`pc/`](../pc) |

La casa se manda de tres formas: desde el **panel de HA** en el celular, desde
el **HomeDeck** ([`firmware/homedeck/`](../firmware/homedeck/README.md)) o con
las teclas del **MK-16** ([`servidor/teclado/`](../servidor/teclado/README.md)).

## Lo que hace la casa sola

| | |
|---|---|
| Living | La ampolleta se enciende **20 min después del atardecer** (nunca antes de las 19:00) y se apaga a las **23:00**, al mínimo y cálida, **solo si hay alguien en casa** |
| Pieza | La luz de techo se enciende **1 h después del atardecer** y se apaga a las **02:00**; si se vuelve a encender de madrugada, se apaga sola 2 h después |
| Pieza | Al encender el monitor **de día**, la tira saluda con un barrido de brillo y se apaga: de día no se queda prendida |
| Pieza | Al atardecer la tira sube sola **de casi apagada al máximo en dos horas**; si el monitor se enciende tarde, se suma a la altura que corresponde |
| Escritorio | Cuando arranca la cuenta regresiva de apagado del PC, la tira se pone **roja parpadeando** como una baliza; si se cancela, vuelve a como estaba |

"Hay alguien en casa" sale del WiFi al que está conectado el celular, no del
GPS. El detalle de cada automatización, y por qué la presencia se calcula así,
está en [`servidor/homeassistant/README.md`](../servidor/homeassistant/README.md).

## Convenciones MQTT

| Topic | Qué es |
|---|---|
| `labo/actuador/<slug>/set` · `/state` · `/avail` | Control, estado real y disponibilidad de cada luz o actuador |
| `labo/sensor/<nodo>/<magnitud>` | Lecturas numéricas (texto), retenidas |
| `labo/nodo/<id>/status` · `/ip` | `online`/`offline` (con Last Will) e IP de cada nodo |
| `labo/nodo/<id>/cmd` · `/permiso` | Órdenes a una máquina (apagar un PC) y el permiso para entrar a su sesión: **los únicos con llave** |
| `labo/historial/<nodo>/<magnitud>` | Las últimas 24 h de una lectura, en tramos de 10 min (JSON, retenido): las arma el monitor del servidor desde el registro |
| `labo/estado/<algo>` | Estados de la casa que publica uno y escuchan otros: `presencia` (HA), `sol` (HA), `foco` (el modo foco del HomeDeck) |
| `labo/alerta/<origen>` | Alertas en JSON; `push` las reenvía al celular |
| `labo/escena/set` | Nombre de una escena o script de HA que ejecutar |
| `homeassistant/<tipo>/<id>/config` | MQTT Discovery: HA agrega las entidades solo |

Que todos hablen MQTT, y no la API de HA, es a propósito: el HomeDeck y el
teclado manejan las luces **directo con los puentes**, en los mismos topics que
usa HA. Si HA se reinicia o se cae, las luces se siguen manejando. HA es un
cliente más del broker, el que tiene el panel y las automatizaciones.

## Tres flujos

### Encender una luz desde el HomeDeck

```mermaid
sequenceDiagram
  participant HD as HomeDeck
  participant MQ as Mosquitto
  participant BR as Puente Tuya
  participant L as Ampolleta
  HD->>MQ: labo/actuador/ampolleta/set ON
  Note over HD: la baldosa dice "enviando"
  MQ->>BR: ON
  BR->>L: protocolo local Tuya 3.5
  L-->>BR: estado nuevo
  BR->>MQ: labo/actuador/ampolleta/state ON (retenido)
  MQ-->>HD: ON
  Note over HD: confirmada. Si en 3 s no hay eco, "no llegó"
```

La orden no se da por hecha hasta que el estado **real** vuelve del puente. La
lámpara del escritorio tiene además un segundo camino, sin router ni broker:
el HomeDeck le habla al relé por ESP-NOW con tramas firmadas
([`firmware/comun/rele_directo_trama.h`](../firmware/comun/rele_directo_trama.h)).

### Encender el PC y entrar a su sesión

```mermaid
sequenceDiagram
  participant HD as HomeDeck
  participant MQ as Mosquitto
  participant HA as Home Assistant
  participant PC as PC
  participant G as guardia.py
  HD->>MQ: labo/nodo/pc/permiso epoch:hmac (retenido)
  HD->>MQ: labo/escena/set encender_pc
  MQ->>HA: encender_pc
  HA->>PC: paquete mágico (Wake-on-LAN)
  HA->>MQ: labo/nodo/pc/wol enviado
  Note over PC: arranca y entra solo a la sesión
  G->>MQ: lee el permiso
  alt firma válida, menos de 3 min, sin usar
    G->>MQ: lo borra
    Note over G: deja la sesión abierta
  else cualquier otra cosa, o 8 s sin veredicto
    Note over G: bloquea la sesión
  end
  PC->>MQ: labo/nodo/pc/estado online (Last Will: offline)
```

El permiso lo puede firmar quien tiene la clave: el HomeDeck y el puente del
teclado. Encendido de cualquier otra forma (el botón, un corte de luz), el PC
entra, el guardia no encuentra permiso y bloquea. Detalle en
[`pc/README.md`](../pc/README.md#entrar-a-la-sesión-al-encenderlo-desde-el-homedeck).

### El monitor de recursos, a pedido

```mermaid
sequenceDiagram
  participant HD as HomeDeck (Rendimiento)
  participant MQ as Mosquitto
  participant AG as pc_agente.py
  loop cada 5 s mientras la pantalla está abierta
    HD->>MQ: labo/nodo/pc/monitor/ver
    MQ->>AG: ver
  end
  loop cada 1 s, hasta 12 s después del último "ver"
    AG->>MQ: labo/nodo/pc/monitor {cpu, gpu, fps, ...}
    MQ-->>HD: JSON
  end
```

Sin nadie mirando, el agente no mide nada. Detalle en
[`pc/README.md`](../pc/README.md#el-monitor-de-recursos).

## Seguridad

**La frontera es la clave del WiFi.** Dentro de la LAN, el broker acepta a
cualquiera y el panel de HA está a un login de distancia. Eso fue una decisión
—nueve clientes, cuatro de ellos firmware— y no un descuido, pero conviene
tenerla escrita en vez de suponerla.

Lo que sí está cerrado:

| | |
|---|---|
| Apagar un PC | pide credenciales MQTT ([`servidor/mosquitto/`](../servidor/mosquitto/README.md)) |
| Entrar a la sesión del PC | un permiso firmado con HMAC-SHA256, de un solo uso y que vence a los 3 minutos |
| La lámpara por ESP-NOW | tramas firmadas, con sesión, contador y nonce contra la repetición |
| Entrar al servidor | SSH solo con clave, sin root, sin contraseña |
| Entrar a HA | baneo de la IP a los 5 intentos fallidos |
| Llegar de afuera | Tailscale; **cero puertos abiertos en el router** |
| Las claves Tuya | solo en el servidor, `chmod 600`, nunca en el repo |

Lo que queda abierto a propósito: **las luces y las escenas**. El peor caso es
quedarse a oscuras, y el precio de cerrarlo es reflashear cada nodo. Si algún
día la red deja de ser de confianza, el camino está escrito en
[`servidor/mosquitto/README.md`](../servidor/mosquitto/README.md).

## Secretos

**Nunca van al repo** (ver [`.gitignore`](../.gitignore)): los `.env` (claves
Tuya, ntfy), `devices.json` y `tinytuya.json`, los `secrets.ini`/`secrets.h` de
los nodos, y la configuración privada de Home Assistant (`.storage`,
`secrets.yaml`). Viven solo en el servidor y en su respaldo. De cada uno se
versiona un `.example` con valores de ejemplo, que dice qué hay que completar.

## Historia

El home-lab viene de un proyecto anterior: una Raspberry Pi como servidor y una
flota de nodos ESP (un reloj con herramientas, sensores en la pieza, una alarma
del refrigerador y una cámara). En **septiembre de 2026** el servidor se mudó
al Mac mini, la Pi pasó a ser solo una consola RetroPie y los nodos de esa
etapa se retiraron. De ahí salieron:

- el **HomeDeck**, que es el mismo reloj redondo con el firmware reescrito solo
  para manejar la casa;
- la **lámpara del escritorio**, un relé ESP-01S nuevo;
- el **MK-16**, un teclado propio que le habla directo al servidor;
- el **agente del PC**, que empezó avisando si el PC estaba encendido y hoy lo
  enciende, lo apaga, lo bloquea y mide sus recursos.

Lo que se retiró (nodo ESP32-CAM, la Pi como servidor, notas viejas) se borró
el 20-11-2026 y queda en el historial de git: `git log --all -- archivo/`.
