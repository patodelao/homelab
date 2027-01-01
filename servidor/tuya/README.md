# tuya/ — luces e interruptores Smart Life en el home-lab, sin la nube

Puentes que hablan con los dispositivos Tuya **directo por la LAN** (puerto 6668,
protocolo local) y los exponen como **luces en Home Assistant** por MQTT
Discovery. Corren en el [servidor](../README.md). Después del alta,
**la app Smart Life no se vuelve a usar** y los dispositivos no necesitan internet.

> 📄 **Para sumar un dispositivo nuevo**, el paso a paso está en
> [`AGREGAR-AMPOLLETA.txt`](AGREGAR-AMPOLLETA.txt) (sirve para luces e interruptores).

## Dispositivos

| Dispositivo | Servicio | Entidad en HA | IP | Protocolo |
|---|---|---|---|---|
| Ampolleta A60 Westinghouse (lámpara de escritorio desde el 01-01-2027; antes, el living) | `homelab-tuya` | `light.luz_bluetooth` | la da el DHCP | v3.5 |
| WiFi Single-Gang Switch (pieza) | `homelab-tuya-switch@luz_pieza` | `light.luz_pieza` | `.102` | v3.3 |

## Comandos

Desde cualquier terminal:

| Para | Comando |
|---|---|
| ¿Están en línea? | `ssh homelab homelab/estado.sh` (sección *Luces*) |
| El log de la ampolleta | `ssh homelab journalctl -u homelab-tuya -n 30 -o cat` |
| El log del interruptor | `ssh homelab journalctl -u homelab-tuya-switch@luz_pieza -n 30 -o cat` |
| Reiniciar un puente | `ssh homelab sudo systemctl restart homelab-tuya` |
| `Check device key or version` (Err 914) | `ssh homelab python3 homelab/refrescar_clave.py homelab/tuya.env` y reiniciar su servicio (más abajo, en *Lo que aprendimos*) |
| Prender o apagar a mano | `ssh homelab mosquitto_pub -h 127.0.0.1 -t labo/actuador/luz_pieza/set -m ON` |
| Desplegar un puente editado | `scp servidor/tuya/tuya_bulb.py homelab:/home/macmini/homelab/tuya_bulb.py` y reiniciar su servicio |

## Archivos

| Archivo | Qué es |
|---|---|
| `tuya_bulb.py` | Puente para **luces de color** (ampolletas, tiras): on/off, brillo, color y temperatura. Escribe los DPS 20-24 directo. Prender sin pedir color la deja siempre en el último blanco. Pruebas: `python3 -m unittest test_bulb`. |
| `tuya_switch.py` | Puente para **interruptores y enchufes**: un solo DP on/off. Consulta el estado cada 3 s, así HA se entera si alguien usa el interruptor de pared. |
| `refrescar_clave.py` | Cuando un puente dice `Check device key or version` (Err 914): vuelve a sacar la clave local (y la IP) de `devices.json` y reescribe el `.env`. Nunca imprime la clave, compara huellas. |
| `nuevo_tuya.py` | Ayudante del alta: lee `devices.json`, detecta si es luz o interruptor, arma el `.env` (clave entre comillas, chmod 600) y dice qué servicio activar. |
| `tuya.env.example` | Plantilla de la configuración (el `.env` real nunca va al repo). |

Servicios en el servidor (unidades en [`../servidor/systemd/`](../systemd)):

- `homelab-tuya` → la ampolleta de la lámpara (`~/homelab/tuya.env`, con `TUYA_SLUG=luz_bt`).
- `homelab-tuya@<slug>` → cada luz adicional (`~/homelab/tuya-<slug>.env`).
- `homelab-tuya-switch@<slug>` → cada interruptor (`~/homelab/tuya-<slug>.env`).

## Topics

La ampolleta WiFi **heredó el slug de la Bluetooth** que estaba en la lámpara
(`luz_bt`, `light.luz_bluetooth`): así las escenas, el teclado, el HomeDeck y
los widgets siguieron andando sin tocarlos. Por lo mismo, `homelab-beacon@luz_bt`
no puede correr a la vez: los dos puentes obedecerían las mismas órdenes.

Cada dispositivo usa su *slug* (`ampolleta`, `luz_pieza`, …):

| Topic | Dir | Payload |
|---|---|---|
| `labo/actuador/<slug>/set` | ← | luces: JSON de HA · interruptores: `ON` / `OFF` |
| `labo/actuador/<slug>/state` | → | estado real (retenido) |
| `labo/actuador/<slug>/avail` | → | `online` / `offline` (retenido, con Last Will) |
| `homeassistant/light/labo_<slug>/config` | → | discovery para HA (retenido) |

## Si el dispositivo cambia de IP, el puente se busca solo

Los Tuya cambian de IP más seguido de lo que uno quisiera (el router les da
otra, o se re-emparejan y vuelven con MAC nueva). Desde el 20-09-2026 los dos
puentes se **redescubren solos**: hacen el descubrimiento UDP de Tuya, buscan
su `TUYA_DEV_ID` en la LAN y se mudan a la IP donde esté, sin reiniciar el
servicio. Lo intentan **al primer fallo** y después cada 10 vueltas
(`REBUSCAR_CADA`). El primer fallo importa porque es el caso más común y el más
caro: el puente arranca con la IP del `.env`, el aparato ya se mudó, y esperar
las 10 vueltas son ~6 minutos con la luz muerta. Los fallos solo se reinician
cuando el aparato contesta, así que una racha larga sigue escaneando espaciado
y no zumba. En el log queda:

```
la ampolleta cambio de IP: 192.168.1.106 -> 192.168.1.150 (conviene actualizar el .env)
```

El `.env` **no** se reescribe solo (es un secreto, y prefiero que el cambio sea
una decisión). Conviene actualizarlo igual con `refrescar_clave.py <env> <IP>`
para que el próximo arranque parta bien de una. Si el dispositivo aparece en la
red pero rechaza la clave, el log lo dice con todas las letras y apunta a la
misma herramienta.

### La ampolleta: escucha sus anuncios (desde el 01-11-2026)

En el living, la ampolleta salía de la red seguido: el interruptor de la pared
queda apagado, o le llega poco WiFi. Y después de un corte **tarda en
arrancar**. Esperar a que el escaneo coincida con el momento en que ya está
lista la dejaba minutos sin aparecer en HA, así que `tuya_bulb.py` ya no la
busca: **la escucha**.

- Todo Tuya conectado al WiFi se anuncia por difusión UDP (cifrado, en el
  `6667` los 3.3 y 3.5), con su id y su IP. La ampolleta, **uno cada 5,0 s**,
  medido. Un hilo del puente escucha esos anuncios todo el tiempo.
- Mientras está caída, el primer anuncio despierta al puente con la IP que
  traiga, y desde ahí **insiste cada 2 s** (`REINTENTO_S`) hasta que conteste.
  Apenas contesta publica su estado y su disponibilidad: en HA y en el HomeDeck
  aparece encendida, que es como queda al dar el interruptor.
- Caída y en silencio, prueba igual cada 30 s (`CAIDA_S`) por si se perdió un
  anuncio. Cada prueba es **un solo intento de 2 s** contra el puerto `6668`:
  dejar que tinytuya reintentara bloqueaba el puente ~36 s por vuelta, con las
  órdenes esperando.
- Arranca como caída, así que tampoco pierde tiempo con una IP vieja del
  `.env`: queda en línea **2 s** después de reiniciar el servicio.
- Del registro, solo la caída y la vuelta (antes eran unas 3.800 líneas al día
  con la ampolleta apagada en la pared):

```
la ampolleta no contesta: respuesta rara: {... 'Err': '901' ...}
ampolleta INALCANZABLE
la ampolleta se anuncia en 192.168.1.85: insistiendo hasta que conteste
contesto 0 s despues del primer anuncio
ampolleta alcanzable
```

Los sockets llevan `SO_REUSEPORT`, igual que el escaneo de tinytuya, así que el
puente del interruptor puede seguir escaneando en los mismos puertos (probado
con los dos a la vez). Si no se pudieran abrir, el puente vuelve a escanear
como antes, cada 5 minutos.

El interruptor de la pieza sigue con el escaneo: está siempre con corriente.

## Lo que aprendimos (gotchas)

### El Last Will dejaba la luz muerta tras reiniciar el broker

**21-09-2026.** Tras un `systemctl restart mosquitto`, `luz_pieza` quedó
`unavailable` en HA con el interruptor sano y respondiendo al lado. Al
desconectarse el puente, el broker publicó su **Last Will** —`avail = offline`,
retenido— y cuando el puente volvió no dijo nada: solo publicaba la
disponibilidad **cuando cambiaba**, y para él nada había cambiado. Ese
`offline` se quedaba pegado hasta que el aparato se cayera de verdad.

El arreglo es que `on_connect` olvide lo ya dicho (`publicado["avail"] = None`)
para que la vuelta siguiente lo repita. Vale para cualquier puente con Last
Will: **reconectar no es volver al estado anterior**, porque el broker habló en
tu nombre mientras no estabas.

### El interruptor de la pieza se desmentía solo

**20-10-2026.** Tocar la luz de techo en el panel la encendía de verdad, el
botón se ponía en *On*… y a los segundos volvía a *Off* con la luz prendida.
En el log del puente se veía como `rele -> OFF` repetido varias veces seguidas:
cada orden de HA era contradicha por la lectura siguiente. Había dos fallas
juntas:

- **Dos hilos sobre el mismo aparato.** La orden se escribía en el hilo de red
  de MQTT, en paralelo con el poll. Una lectura que había salido *antes* de la
  orden volvía *después*, con el estado viejo, y lo publicaba encima.
- **El socket persistente atrasaba las lecturas.** Con el socket abierto, el
  interruptor empuja su estado cada vez que cambia (la pared, o al obedecer una
  orden), y tinytuya devuelve **el primer mensaje que haya en el socket**, no la
  respuesta a lo que se preguntó. Cada empujón que nadie leía dejaba el poll
  una vuelta más atrasado: informaba el estado de hace varios segundos.

El arreglo: las órdenes pasan por una cola y las ejecuta el bucle principal
(nunca hay dos conversaciones con el aparato a la vez, y la lectura sale
después de escribir), y el interruptor va **sin socket persistente**, una
conexión por consulta. Con v3.3 eso no cuesta nada: no hay negociación de
clave de sesión. El log ahora dice también `HA pide ON/OFF`, para distinguir
las órdenes de lo que lee el poll.

La ampolleta (`tuya_bulb.py`) tenía la misma estructura y recibió el mismo
arreglo, con dos detalles propios:

- Es **v3.5**, así que cada conexión nueva negocia una clave de sesión. Son dos
  mensajes cortos más cada 8 s en la LAN; se prefirió eso a mantener el socket y
  vaciarlo antes de cada consulta, que depende de jugar con los timeouts de
  tinytuya por dentro. Las órdenes que llegan juntas (una escena, el deslizador
  del brillo) se funden y se escriben **una sola vez**.
- Al probarla apareció otro error, más viejo: la escala del brillo y de la
  temperatura **se adivinaba por el número** (hasta 255 se tomaba como la escala
  vieja, 0-255). Un brillo de 157 sobre 1000 (16 %) se leía como 157 sobre 255
  (62 %), y un blanco cálido de 2200 K volvía a HA como 3300 K. Ahora la escala
  la dice el DP: `22`/`23` van hasta 1000, y `3`/`4` hasta 255.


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
- **La `local_key` cambia si se vuelve a emparejar** el dispositivo con la app
  **o si se vuelve a vincular la cuenta** (por ejemplo al agregar la integración
  Tuya de la nube a HA). El síntoma es `Check device key or version` (Err 914) y
  la luz *no disponible* en HA. Se arregla en un minuto, en el servidor:

  ```bash
  cd ~ && ~/venv/bin/python -m tinytuya wizard -yes
  python3 ~/homelab/refrescar_clave.py ~/homelab/tuya.env [IP-nueva]
  sudo systemctl restart homelab-tuya
  ```

  Pasó el 19-09-2026 con la ampolleta del living: cambió la clave **y** la IP
  (`.115` → `.106`) el mismo día, por no tener todavía la reserva DHCP.
- **La cuenta de iot.tuya.com puede vencer sin romper nada**: las claves ya
  obtenidas siguen funcionando para siempre en la LAN. Solo hace falta renovarla
  para dar de alta dispositivos nuevos.
- Conviene **desactivar las actualizaciones automáticas de firmware** en la app:
  un update puede cambiar la clave o el protocolo.

## La integración Tuya de la nube

En HA está **instalada** la integración oficial de Tuya (la que pide la cuenta de
Smart Life): sirve para que un dispositivo nuevo aparezca solo, sin tener que
buscar su ID ni su clave. Pero sus entidades están **desactivadas a propósito**,
porque duplicaban `light.ampolleta` y `light.luz_pieza`.

El control lo hacen los puentes locales: andan sin internet, responden al toque y
no dependen de los servidores de Tuya. El camino para un dispositivo nuevo es:

1. Emparejarlo en la app Smart Life como siempre.
2. En HA, la integración Tuya lo muestra enseguida (sirve para probarlo).
3. Pasarlo a local con [`AGREGAR-AMPOLLETA.txt`](AGREGAR-AMPOLLETA.txt) (~5 min) y
   **desactivar el dispositivo duplicado** de la nube en
   *Ajustes → Dispositivos → Tuya*.

Ojo: re-vincular la cuenta en la app rota las claves locales (ver el gotcha de
arriba).
