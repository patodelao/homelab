# homelab

El home-lab de la casa: un **servidor** (Mac mini con Debian) que corre **Home
Assistant** y un **broker MQTT**, y los dispositivos de la casa controlados
**localmente, sin nube**.

| | |
|---|---|
| Servidor | Mac mini Late 2014 con Debian 13 → [`servidor/`](servidor) |
| Home Assistant | http://192.168.1.104:8123 |
| Broker MQTT | `192.168.1.104:1883` (Mosquitto) |
| Entrar al servidor | `ssh homelab` (solo con clave) |

## Dispositivos

| Dispositivo | Dónde | Cómo se conecta | En HA | Carpeta |
|---|---|---|---|---|
| Ampolleta A60 Westinghouse | living | WiFi, Tuya local (v3.5) | `light.ampolleta` | [`tuya/`](tuya) |
| Interruptor de la luz de arriba | pieza | WiFi, Tuya local (v3.3) | `light.luz_pieza` | [`tuya/`](tuya) |
| Tira LED ELK-BLEDOM | escritorio | Bluetooth desde el servidor | `light.tira_led` | [`led/`](led) |
| Lámpara de escritorio (relé ESP-01S) | escritorio | WiFi, MQTT | `light.lampara_escritorio` | [`nodos/esp01_relay/`](nodos/esp01_relay) |
| **HomeDeck** (control de escritorio) | escritorio | WiFi, MQTT | nodo `homedeck` | [`nodos/homedeck/`](nodos/homedeck) |
| **MK-16** (teclado de 16 teclas) | escritorio | Bluetooth clásico desde el servidor | dispositivo `MK-16` | [`teclado/`](teclado) |

Para **sumar una luz o un interruptor Smart Life**:
[`tuya/AGREGAR-AMPOLLETA.txt`](tuya/AGREGAR-AMPOLLETA.txt) (~5 minutos).

## Lo que hace la casa sola

| | |
|---|---|
| Living | La ampolleta se enciende **20 min después del atardecer** (nunca antes de las 19:00) y se apaga a las **23:00**, al mínimo y cálida, **solo si hay alguien en casa** |
| Pieza | La luz de techo se enciende **1 h después del atardecer** y se apaga a las **02:00**; si la vuelvo a encender de madrugada, se apaga sola 2 h después |
| Pieza | Al encender el monitor **de día**, la tira saluda con un barrido de brillo y se apaga: de día no se queda prendida |
| Pieza | Al atardecer la tira sube sola **de casi apagada al máximo en dos horas**; si el monitor se enciende tarde, se suma a la altura que corresponde |
| Escritorio | Cuando arranca la cuenta regresiva de apagado del PC, la tira se pone **roja parpadeando** como una baliza; si se cancela, vuelve a como estaba |

Y se puede mandar de cuatro formas: por **voz** ([`voz/`](voz/README.md)), desde
el **panel de HA** en el celular, desde el **HomeDeck** sobre el escritorio
([`nodos/homedeck/`](nodos/homedeck/README.md)), o con las teclas del **MK-16**,
que le habla al servidor por Bluetooth ([`teclado/`](teclado/README.md)).

El detalle de cada una, y cómo se calcula "hay alguien en casa", está en
[`homeassistant/README.md`](homeassistant/README.md).

## Red

Router: gateway `192.168.1.1`, máscara `255.255.255.0`, **DHCP de `.81` a
`.100`**, DNS del proveedor (`200.28.4.129` / `.130`).

Todo lo del home-lab vive **por encima de `.100`**, fuera del rango que reparte
el router: así ninguna IP se la puede llevar otro equipo.

### Reservas DHCP

Las IP de estos equipos van **fijas en configuración**: la del broker en el
firmware de los nodos y en `pc/pc_agente.py`, y la de cada dispositivo Tuya en
su `.env`. Si el router les cambia la IP, dejan de funcionar (ya pasó con la Pi
y con la ampolleta). Por eso se **reservan** en el router, en la sección que suele
llamarse *"DHCP estático"*, *"Reserva de IP"* o *"IP fija por MAC"*:

| Equipo | MAC | IP |
|---|---|---|
| Mac mini (servidor) | `78:7b:8a:cf:17:47` | `192.168.1.104` — **fija en el propio Debian**, no depende del router |
| Interruptor pieza | `d0:82:eb:6a:8e:99` | `192.168.1.102` |
| Ampolleta living | `8e:2d:21:e1:44:71` | `192.168.1.106` |
| HomeDeck (reloj) | `e4:b0:63:a7:e7:40` | `192.168.1.60` — **fija en el firmware** (`wifi_manager.c`), no depende del router |
| Relé de la lámpara (ESP-01S) | `50:02:91:de:c8:ec` | `192.168.1.61` — **fija en el firmware** (`include/red_casa.h`), no depende del router |

Al sumar un dispositivo nuevo, agregar su fila acá (el ayudante `nuevo_tuya.py`
informa la IP y la MAC).

**Si el router no acepta reservas fuera del rango DHCP** (`.81`–`.100`), hay dos
salidas: agrandar el rango hasta `.198` como estaba antes, o reservarles una IP
*dentro* del rango. No es grave: desde el 20-09-2026 los puentes Tuya **se
redescubren solos** si el dispositivo aparece en otra IP, así que una reserva que
no se respete ya no deja la luz muerta.

> ⚠️ **La ampolleta cambia de MAC.** El 19-09-2026 pasó de `f8:17:2d:3a:50:ea` /
> `.115` a `8e:2d:21:e1:44:71` / `.106`: al re-emparejarla se reprovisiona y
> vuelve con una MAC aleatoria (empieza con un byte "local", `8e:`) **y una clave
> local nueva**. Si vuelve a pasar: rehacer la reserva con la MAC nueva y correr
> [`tuya/refrescar_clave.py`](tuya/refrescar_clave.py).

Sin reserva, y no la necesitan:

- **PC de escritorio** (`.91`) y **notebook** (`.88`): `pc_agente.py` avisa por
  MQTT y recibe órdenes (apagar, bloquear), así que no depende de su IP. Cada
  máquina lleva su propio `--nodo` para no pisarse.
- **Consola RetroPie** (la Raspberry Pi): se entra por `ssh retropie` (mDNS).

## Estructura

| Carpeta | Qué hay |
|---|---|
| [`servidor/`](servidor) | El Mac mini: servicios systemd, SSH, restauración desde cero y sus particularidades |
| [`mosquitto/`](mosquitto) | Configuración del broker: anónimos en la LAN, con llave sobre las órdenes a los PC |
| [`tuya/`](tuya) | Puentes de luces e interruptores Smart Life + ayudante de alta |
| [`led/`](led) | Puente Bluetooth de la tira LED |
| [`teclado/`](teclado) | Puente Bluetooth del teclado MK-16 y su mapa de teclas |
| [`push/`](push) | Reenvío de alertas al celular (ntfy) |
| [`monitor/`](monitor) | Salud del servidor (temperatura, CPU, disco) por MQTT |
| [`logger/`](logger) | Registro de sensores a CSV |
| [`camara/`](camara) | Captura de fotos del esp32cam y galería web *(de baja: el nodo se retiró)* |
| [`homeassistant/`](homeassistant) | El panel, las automatizaciones y la presencia de Home Assistant |
| [`obsidian/`](obsidian) | CouchDB para sincronizar la bóveda de Obsidian (LiveSync) entre el PC y el celular, por la tailnet |
| [`pc/`](pc) | El agente de los PC: presencia por MQTT y apagado remoto |
| [`nodos/`](nodos) | Firmware de los nodos ESP del home-lab, incluido el **HomeDeck** (el reloj redondo convertido en control de casa) |
| [`retropie/`](retropie) | La Raspberry Pi, ahora solo consola de emulación |

## Convenciones MQTT

| Topic | Qué es |
|---|---|
| `labo/actuador/<slug>/set` · `/state` · `/avail` | Control, estado real y disponibilidad de cada luz o actuador |
| `labo/sensor/<nodo>/<magnitud>` | Lecturas numéricas (texto), retenidas |
| `labo/nodo/<id>/status` · `/ip` | `online`/`offline` (con Last Will) e IP de cada nodo |
| `labo/alerta/<origen>` | Alertas en JSON; `push` las reenvía al celular |
| `homeassistant/<tipo>/<id>/config` | MQTT Discovery: HA agrega las entidades solo |

## Seguridad

**La frontera es la clave del WiFi.** Adentro de la LAN, el broker acepta a
cualquiera y el panel de HA está a un login de distancia. Eso fue una decisión
—nueve clientes, cuatro de ellos firmware— y no un descuido, pero conviene
tenerla escrita en vez de suponerla.

Lo que sí está cerrado:

| | |
|---|---|
| Apagar un PC | pide credenciales MQTT ([`mosquitto/`](mosquitto/README.md)) |
| Entrar al servidor | SSH solo con clave, sin root, sin contraseña |
| Entrar a HA | baneo de la IP a los 5 intentos fallidos |
| Llegar de afuera | Tailscale; **cero puertos abiertos en el router** |
| Las claves Tuya | solo en el Mac, `chmod 600`, nunca en el repo |

Lo que queda abierto a propósito: **las luces y las escenas**. El peor caso es
quedarse a oscuras, y el precio de cerrarlo es reflashear cada nodo. Si algún
día la red deja de ser de confianza, el camino está escrito en
[`mosquitto/README.md`](mosquitto/README.md).

## Secretos

**Nunca van al repo** (ver [`.gitignore`](.gitignore)): los `.env` (claves Tuya,
ntfy), `devices.json` y `tinytuya.json`, los `secrets.ini`/`secrets.h` de los
nodos, y la configuración de Home Assistant (`.storage`, `secrets.yaml`). Viven
solo en el servidor. El respaldo completo de la migración está en el PC, en
`D:\migracion-macmini\`.

## Historia

Viene del repo `esp32_mini_tool`, que cubre la etapa anterior: la Raspberry Pi
como servidor y la flota de nodos ESP (reloj *minitool*, sensores de la pieza,
alarma del refri y cámara). En **septiembre 2026** el servidor se mudó al Mac
mini, la Pi pasó a ser solo una consola RetroPie, y los nodos ESP quedaron fuera
del home-lab.

## Pendientes

- **Cargar las credenciales MQTT en Home Assistant** (Ajustes → Dispositivos →
  MQTT → Configurar). Sin eso, sus tres botones del PC no hacen efecto: el ACL
  del broker no deja mandar órdenes a quien conecta anónimo. El HomeDeck ya las
  tiene, así que desde el reloj sí funciona. Detalle en
  [`mosquitto/README.md`](mosquitto/README.md#estado).
- **Reservas DHCP** en el router (tabla de arriba). Es lo más urgente: la
  ampolleta ya se cambió sola de IP **dos** veces, y el 20-09-2026 apareció en
  `192.168.1.81`, **dentro** del rango que reparte el router.
- **La ampolleta del living se está cayendo de la red.** Desde las 22:42 del
  20-09-2026 el puente la reconecta cada ~40 s y se le vuelve a caer
  (`Err 901`); no responde ni a `ping`. El puente hace lo suyo (la redescubre
  sola), así que el problema es del dispositivo o de la señal: revisar si está
  lejos del router o si conviene re-emparejarla.
- **Respaldos: resuelto el 30-09-2026.** Van a un disco externo de 232 GB
  montado en `/mnt/respaldo`, ya no al mismo disco que protegen. Se guardan los
  últimos 24 (~6 meses de respaldos semanales) y el script **se niega a correr**
  si el disco no está montado, para no escribir en el interno sin que nadie se
  entere. Detalle en [`servidor/`](servidor/README.md).
- **Desactivar el vencimiento de la clave de Tailscale** del servidor, que cae
  el 19-03-2027 y se lleva el acceso remoto sin avisar (ver
  [`servidor/`](servidor/README.md)).
- Volver a conectar el nodo `pieza` (el emisor IR): sin él, la automatización
  *PC apagado → apagar TV* queda escrita pero no hace nada.
- Revisar los permisos de ubicación del Companion App en el celular: el GPS
  reporta `not_home` estando en casa, y por eso la presencia se apoya en el WiFi.
- **Tailscale**: listo, el home-lab se ve desde afuera (ver [`servidor/`](servidor/README.md)).
- **Próximo nodo**: el análisis de qué conviene sumar está en
  [`nodos/PROXIMOS-NODOS.md`](nodos/PROXIMOS-NODOS.md).
