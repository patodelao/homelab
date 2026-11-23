# presencia — el celular en el WiFi de la casa

`presencia_wifi.py` (servicio `homelab-presencia`) decide si hay alguien en
casa mirando si el celular está en la red. Es lo que alimenta
`binary_sensor.alguien_en_casa` en HA desde el 23-11-2026.

**Por qué no el GPS:** la app de HA en el celular no puede tener la ubicación
en segundo plano, así que solo informa con la app abierta. En 9 días marcó
"fuera de casa" una vez. La casa creía que siempre había alguien, y nada de lo
que dependía de eso funcionaba.

## Cómo decide

- Cada 30 s le hace ping al celular. Cuenta como visto si contesta el ping **o**
  si el kernel confirma su ARP: con la pantalla apagada, Android a veces no
  contesta ICMP pero sí ARP.
- Lo busca por **MAC**, no por IP: si el DHCP le cambia la IP, barre el rango
  del DHCP (`.81-.100`) y la encuentra de nuevo.
- **Llegar es inmediato** (el primer ping que contesta). **Irse tarda 20 min**
  sin verlo (`AUSENTE_MIN`), a propósito: Android suspende el WiFi un rato al
  dormir, y apagar las luces con alguien adentro es peor que apagarlas tarde.
- Al arrancar el servicio supone que estás: arrancar en "fuera" apagaría la
  casa en cada reinicio.

## Qué publica (retenido)

| Topic | Qué |
|---|---|
| `labo/presencia/celular` | `on` / `off` |
| `labo/presencia/celular/visto` | última vez que contestó |
| `labo/presencia/celular/attrs` | minutos sin verlo, e IP actual |
| `labo/presencia/celular/avail` | `online` / `offline` (LWT) |

En HA: `binary_sensor.servidor_celular_en_el_wifi`, del dispositivo Servidor.
Si el servicio se cae, la plantilla de `alguien_en_casa` vuelve a la regla
vieja (GPS + SSID), que peca de "hay alguien" y no apaga nada por error.

Lo que hace HA cuando te vas: `casa_vacia_apagar`, en
[`../homeassistant/automations.yaml`](../homeassistant/automations.yaml).
Apaga las luces que quedaron prendidas y avisa al celular. El PC no lo apaga:
avisa si quedó prendido.

## La MAC

En `~/homelab/presencia.env` (`PRESENCIA_MAC=aa:bb:...`, modo 600), solo en el
servidor: el repo es público. Es la MAC **aleatoria** que Android usa para esta
red. Se mantiene mientras no se olvide la red en el celular. Si se cambia de
celular o se olvida la red, el servicio deja de verlo y a los 20 min apaga la
casa. Para sacar la nueva, con el celular conectado:

```bash
ssh homelab 'ip -4 neigh show <ip del celular>'   # la IP sale en el router o en el celular
# editar ~/homelab/presencia.env y: sudo systemctl restart homelab-presencia
```

## Mirarlo

```bash
ssh homelab journalctl -u homelab-presencia -n 20
ssh homelab mosquitto_sub -h 127.0.0.1 -v -t 'labo/presencia/#' -W 3
```

Si da falsos "salió" con el celular en casa, hay que subir `AUSENTE_MIN`
(`Environment=AUSENTE_MIN=30` en la unidad), y revisar que MIUI no tenga
"apagar el WiFi al dormir".
