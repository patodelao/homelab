# tuya/ — luces e interruptores Smart Life en el home-lab, sin la nube

Puentes que hablan con los dispositivos Tuya **directo por la LAN** (puerto 6668,
protocolo local) y los exponen como **luces en Home Assistant** por MQTT
Discovery. Corren en el [servidor](../servidor/README.md). Después del alta,
**la app Smart Life no se vuelve a usar** y los dispositivos no necesitan internet.

> 📄 **Para sumar un dispositivo nuevo**, el paso a paso está en
> [`AGREGAR-AMPOLLETA.txt`](AGREGAR-AMPOLLETA.txt) (sirve para luces e interruptores).

## Dispositivos

| Dispositivo | Servicio | Entidad en HA | IP | Protocolo |
|---|---|---|---|---|
| Ampolleta A60 Westinghouse (living) | `homelab-tuya` | `light.ampolleta` | `.115` | v3.5 |
| WiFi Single-Gang Switch (pieza) | `homelab-tuya-switch@luz_pieza` | `light.luz_pieza` | `.102` | v3.3 |

## Archivos

| Archivo | Qué es |
|---|---|
| `tuya_bulb.py` | Puente para **luces de color** (ampolletas, tiras): on/off, brillo, color y temperatura. Escribe los DPS 20-24 directo. |
| `tuya_switch.py` | Puente para **interruptores y enchufes**: un solo DP on/off. Consulta el estado cada 3 s, así HA se entera si alguien usa el interruptor de pared. |
| `nuevo_tuya.py` | Ayudante del alta: lee `devices.json`, detecta si es luz o interruptor, arma el `.env` (clave entre comillas, chmod 600) y dice qué servicio activar. |
| `tuya.env.example` | Plantilla de la configuración (el `.env` real nunca va al repo). |

Servicios en el servidor (unidades en [`../servidor/systemd/`](../servidor/systemd)):

- `homelab-tuya` → la ampolleta del living (`~/homelab/tuya.env`).
- `homelab-tuya@<slug>` → cada luz adicional (`~/homelab/tuya-<slug>.env`).
- `homelab-tuya-switch@<slug>` → cada interruptor (`~/homelab/tuya-<slug>.env`).

## Topics

Cada dispositivo usa su *slug* (`ampolleta`, `luz_pieza`, …):

| Topic | Dir | Payload |
|---|---|---|
| `labo/actuador/<slug>/set` | ← | luces: JSON de HA · interruptores: `ON` / `OFF` |
| `labo/actuador/<slug>/state` | → | estado real (retenido) |
| `labo/actuador/<slug>/avail` | → | `online` / `offline` (retenido, con Last Will) |
| `homeassistant/light/labo_<slug>/config` | → | discovery para HA (retenido) |

## Lo que aprendimos (gotchas)

- **La versión del protocolo cambia por dispositivo**: la ampolleta es **3.5** y el
  interruptor **3.3**. No asumir: `tinytuya scan` la informa.
- **La `local_key` va entre comillas simples** en el `.env`: suele traer `#`, `)`,
  `}`, `]`, que systemd interpreta mal sin comillas. `nuevo_tuya.py` ya lo hace.
- **En luces, escribir los DPS directo** y no usar `set_colour`/`set_brightness` de
  tinytuya: dependen de adivinar el tipo de ampolleta y mandan escalas
  equivocadas. Mapa de las luces modernas: `20` on/off, `21` modo
  (`white`/`colour`), `22` brillo 10-1000, `23` temperatura 0-1000, `24` color
  `HHHHSSSSVVVV` en hex. En modo color, el brillo va en la V del propio color.
- **En el wizard, "Device ID" es el ID de un dispositivo**, no el nombre del
  proyecto. Con un ID inválido responde `Code 1106: permission deny`, que
  engañosamente sugiere que venció la suscripción.
- **La `local_key` cambia si se vuelve a emparejar** el dispositivo con la app.
- **La cuenta de iot.tuya.com puede vencer sin romper nada**: las claves ya
  obtenidas siguen funcionando para siempre en la LAN. Solo hace falta renovarla
  para dar de alta dispositivos nuevos.
- Conviene **desactivar las actualizaciones automáticas de firmware** en la app:
  un update puede cambiar la clave o el protocolo.
