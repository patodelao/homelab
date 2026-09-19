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
| Nodo relé ESP-01S | *(sin instalar)* | WiFi, MQTT | `light.rele` | [`nodos/esp01_relay/`](nodos/esp01_relay) |

Para **sumar una luz o un interruptor Smart Life**:
[`tuya/AGREGAR-AMPOLLETA.txt`](tuya/AGREGAR-AMPOLLETA.txt) (~5 minutos).

## Red

Router: gateway `192.168.1.1`, máscara `255.255.255.0`, **DHCP de `.81` a
`.198`**, DNS del proveedor.

### Reservas DHCP

Las IP de estos equipos van **fijas en configuración**: la del broker en el
firmware de los nodos y en `pc/pc_presence.py`, y la de cada dispositivo Tuya en
su `.env`. Si el router les cambia la IP, dejan de funcionar (ya pasó con la Pi
y con la ampolleta). Por eso se **reservan** en el router, en la sección que suele
llamarse *"DHCP estático"*, *"Reserva de IP"* o *"IP fija por MAC"*:

| Equipo | MAC | IP reservada |
|---|---|---|
| Mac mini (servidor) | `78:7b:8a:cf:17:47` | `192.168.1.104` |
| Interruptor pieza | `d0:82:eb:6a:8e:99` | `192.168.1.102` |
| Ampolleta living | `f8:17:2d:3a:50:ea` | `192.168.1.115` |

Al sumar un dispositivo nuevo, agregar su fila acá (el ayudante `nuevo_tuya.py`
informa la IP y la MAC).

Sin reserva, y no la necesitan:

- **PC de escritorio** (`.90`): `pc_presence.py` avisa por MQTT, no depende de su IP.
- **Consola RetroPie** (la Raspberry Pi): se entra por `ssh retropie` (mDNS).

## Estructura

| Carpeta | Qué hay |
|---|---|
| [`servidor/`](servidor) | El Mac mini: servicios systemd, SSH, restauración desde cero y sus particularidades |
| [`mosquitto/`](mosquitto) | Configuración del broker (usuarios + anónimos en la LAN) |
| [`tuya/`](tuya) | Puentes de luces e interruptores Smart Life + ayudante de alta |
| [`led/`](led) | Puente Bluetooth de la tira LED |
| [`push/`](push) | Reenvío de alertas al celular (ntfy) |
| [`monitor/`](monitor) | Salud del servidor (temperatura, CPU, disco) por MQTT |
| [`logger/`](logger) | Registro de sensores a CSV |
| [`camara/`](camara) | Captura de fotos del esp32cam y galería web |
| [`homeassistant/`](homeassistant) | Herramientas para HA (discovery de sensores) |
| [`pc/`](pc) | Presencia del PC de escritorio (apagar la TV al apagarlo) |
| [`nodos/`](nodos) | Firmware de los nodos ESP del home-lab |
| [`retropie/`](retropie) | La Raspberry Pi, ahora solo consola de emulación |

## Convenciones MQTT

| Topic | Qué es |
|---|---|
| `labo/actuador/<slug>/set` · `/state` · `/avail` | Control, estado real y disponibilidad de cada luz o actuador |
| `labo/sensor/<nodo>/<magnitud>` | Lecturas numéricas (texto), retenidas |
| `labo/nodo/<id>/status` · `/ip` | `online`/`offline` (con Last Will) e IP de cada nodo |
| `labo/alerta/<origen>` | Alertas en JSON; `push` las reenvía al celular |
| `homeassistant/<tipo>/<id>/config` | MQTT Discovery: HA agrega las entidades solo |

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

- **Reservas DHCP** en el router (tabla de arriba).
- **Respaldo automático del servidor**: el script de la Pi también respaldaba
  RetroPie; falta uno propio para el Mac (HA, broker y configuración).
- Automatización *PC apagado → apagar TV*: pasar de `while` a `until`, para que
  mande el IR aunque la tira aparezca no disponible.
