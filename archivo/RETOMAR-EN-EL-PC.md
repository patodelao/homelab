# Retomar acá: el PC de escritorio dentro del home-lab

> Documento de traspaso. Lo abrió una sesión del **notebook** el 30-09-2026 con
> dos tareas; una sesión del **PC de escritorio** las trabajó ese mismo día.
>
> La Tarea 1 está hecha. La Tarea 2 ya no es un misterio —la reconstrucción
> original estaba mal leída y el bug real quedó arreglado—, pero le queda un
> cabo suelto, anotado al final de su sección. **Falta compilar y subir el
> firmware por OTA, que se hace desde el notebook.**

## Dónde estás

| | |
|---|---|
| Esta máquina | **PC de escritorio**, `DESKTOP-131C7DL`, `192.168.1.91`, Windows |
| El servidor | Mac mini con Debian, `192.168.1.104` (HA, broker MQTT, puentes de luces) |
| El notebook | `DESKTOP-IKFJNFA`, `192.168.1.88` — de ahí vino este trabajo; **ahí vive el entorno de ESP-IDF** |
| El reloj | HomeDeck, `192.168.1.60` (IP fija en el firmware) |
| Panel de HA | http://192.168.1.104:8123 |

El repo ya está clonado acá. **No compiles firmware desde esta máquina**: el
ESP-IDF está configurado en el notebook y el HomeDeck se actualiza por WiFi
desde allá.

---

## Tarea 1 — Actualizar el agente ✔ hecho el 30-09-2026

Estaba peor de lo que decía este documento. El agente de esta máquina no era
"de antes del temporizador": era el **original del 20-09**, sin soporte de
credenciales. Conectaba como anónimo y el ACL le niega `labo/nodo/pc/cmd`, así
que el botón de apagar no funcionaba **en absoluto** desde acá, no sólo los
tiempos a medida.

El `mqtt.env` del 21-09 estaba en su sitio; lo que nunca se actualizó fue el
`pc_agente.py` que arranca con Windows. La lección: **tener las credenciales
cargadas no implica que el agente instalado sepa leerlas**. Para comprobarlo,
mirar el tamaño: el viejo son 7148 bytes, el bueno 12171.

Hoy corre la versión del repo, `verificar.py` pasa los tres pasos y
`agente.log` deja rastro. El respaldo del viejo quedó en
`%LOCALAPPDATA%\homelab\pc_agente.py.bak-20sep`.

---

## Tarea 2 — El cancelar que no cancela

### La reconstrucción del 21-09 estaba mal leída

El incidente se había reconstruido así: la sirena arrancó a las 22:57:45 y se
cortó a las 22:57:50, y como "sólo puede cortarla un `cancelar:ok`", se dedujo
que el cancelar había llegado y el PC se apagó igual, con una cuenta que además
duró 6 segundos en vez de 20.

Las dos premisas son falsas, y la base de datos de HA lo muestra:

```
22:57:31  script.sirena_apagado -> on       (no 22:57:45)
22:57:50  script.sirena_apagado -> off
22:57:50  scene.tira_antes_de_la_sirena actualizada
22:57:51  binary_sensor.pc_escritorio -> off
```

- La sirena arrancó a las **22:57:31**, no a las 22:57:45.
- Duró **19 segundos**, que es exactamente lo que dura el script (24 vueltas de
  0,8 s = 19,2 s). **Se terminó sola.** La prueba está en la escena: el paso 3
  del script, "devolver la tira como estaba", sólo corre si llega al final, y
  esa escena se actualizó a las 22:57:50.
- `automation.pc_cortar_la_sirena_si_se_cancela_el_apagado` **no aparece** esa
  noche. Esa automatización es la única que reacciona a `cancelar:ok`. Nunca
  hubo un `cancelar:ok`.

Windows dice lo mismo: evento **1074 a las 22:57:30** (inicio del apagado),
cierre del SO a las 22:58:02, y **ningún evento 1075** esa noche. El 1075 es el
que Windows registra al anular un apagado.

**Conclusión: la cuenta duró sus 20 segundos correctos y ningún cancelar llegó
a ejecutarse.** Los "6 segundos" salían de restar el final real de la sirena
contra un comienzo equivocado.

### El cancelar funciona

Hay eventos 1075 el 21-09 (10:29), el 22-09 (18:01:18), el 23-09 (13:56:29) y
el 27-09 (14:16:50). Y probado en vivo el 30-09: se manda `cancelar` sin nada
pendiente, el agente responde `cancelar:error` y el log captura el porqué.

```
11:05:57 orden recibida: cancelar
11:05:57 cancelar: shutdown /a -> codigo 1116 No se puede anular el apagado
         del sistema porque no se estaba apagando.(1116)
```

### El bug que sí había, y quedó arreglado

El firmware **no procesaba `cancelar:error`**. Cuando Windows rechaza la
anulación —código 1116, el apagado ya pasó su punto de no retorno— el reloj se
quedaba en "esperando", a los 3 segundos degradaba a **"El PC no contestó"** y
avisaba eso. Exactamente al revés de lo ocurrido: el PC contestó, y contestó
que ya no podía parar. Mientras tanto la cuenta seguía corriendo y la pantalla
culpaba al bus.

Eso produce con precisión la experiencia reportada: *toco cancelar, el reloj
dice que el PC no contesta, y la máquina se apaga igual.*

Ahora hay un estado `HA_PC_CANCELAR_FALLO`: la pantalla sigue mostrando la
cuenta y el anillo —que es el dato útil, porque el PC se va a apagar— y el
aviso dice **"No se pudo cancelar"**.

### Lo que queda abierto

El 27-09 pasó algo que esto no explica:

```
14:16:38  apagado pedido        (1074)
14:16:50  apagado ANULADO       (1075)  <- el cancelar funciono
14:16:57  apagado pedido OTRA VEZ (1074)
14:17:17  el PC se apaga
```

Siete segundos después de un cancelar exitoso se pidió un apagado nuevo. Lo que
se sabe: no salió del botón de HA (`button.pieza_pc_escritorio_apagar` no
cambió de estado), y **no fue una reentrega de MQTT** —el log del broker no
muestra ninguna reconexión del HomeDeck en esa ventana—. Los únicos dos puntos
del firmware que publican órdenes al PC son los dos botones de `tool_pc.c`.

La explicación más simple es que se haya vuelto a pedir el apagado a mano, y
con estos datos **no se puede descartar**. Si vuelve a pasar, ahora hay log del
lado del PC: `agente.log` va a decir la hora exacta de la segunda orden.

---

## Lo que hay que saber antes de tocar nada

- **No corras el agente con el mismo `--nodo` en dos máquinas.** Comparten
  `client_id` y topic retenido, y las dos obedecen la orden de apagar. Ya pasó
  dos veces. Esta máquina va con el valor por defecto (`pc`); el notebook, si
  alguna vez se suma, con `--nodo note --nombre "Note"`.
- **Nunca pongas comandos para otra máquina en un bloque ejecutable.** La
  segunda vez que pasó lo de arriba fue por eso: las instrucciones venían con
  botón de ejecutar y se corrieron en el equipo desde el que se escribía.
- **No reescribas la historia de `main`.** Un `rebase` de commits ya subidos,
  seguido de `push --force`, deja el mismo contenido con hashes nuevos: cada
  otro clon queda "15 adelante y 17 atrás" de algo que en realidad ya tenía, y
  el `git pull` siguiente intenta fusionar todo contra todo. Pasó el
  21-09-2026 y costó media hora de forense para confirmar que no se perdía
  nada. Rebaseá sólo lo que todavía no subiste.
- **El nodo `pc` conserva el `unique_id` histórico** (`pc_escritorio`) para no
  romper la automatización del apagado de la TV. No lo cambies.
- **`instalar.ps1` va en UTF-8 CON BOM.** PowerShell 5.1 lee los `.ps1` sin BOM
  como ANSI y el guion largo parte las cadenas, con un error que señala una
  línea que se ve perfecta.
- **El broker tiene ACL desde el 20-09-2026.** `labo/nodo/+/cmd` exige
  credenciales; el resto sigue abierto en la LAN. Un `mosquitto_pub` denegado
  **devuelve 0 igual** y las denegaciones no se loguean salvo con
  `log_type all`: el único síntoma es silencio. Detalle en
  [`servidor/mosquitto/README.md`](../servidor/mosquitto/README.md).
- **Si editás `pc_agente.py` o `instalar.ps1`, republicá la copia del
  servidor**, que es de donde se instalan las máquinas sin repo:
  `scp pc/pc_agente.py pc/instalar.ps1 homelab:/home/macmini/homelab/ha-config/www/homelab/`

## Si necesitás llegar al servidor

Casi todo el home-lab se administra por SSH contra el Mac mini. Desde el
notebook es `ssh homelab` (con clave, sin contraseña). Desde **esta** máquina
puede que no esté configurado. Dos caminos:

- **Copiar la clave del notebook** (misma persona, misma clave):
  `~/.ssh/id_ed25519_homelab` + la entrada `homelab` de `~/.ssh/config`.
- **Generar una nueva acá** (`ssh-keygen -t ed25519`) y autorizarla agregando la
  pública a `/home/macmini/.ssh/authorized_keys`, cosa que se puede hacer desde
  el notebook, que sí entra.

Ojo: el servidor acepta **solo clave**, no contraseña.

## Contexto del sistema

| Dónde | Qué hay |
|---|---|
| [`README.md`](../README.md) | el mapa general: dispositivos, red, reservas DHCP, seguridad |
| [`pc/README.md`](../pc/README.md) | este agente: topics, comandos, el temporizador, el log, por qué no se usa ping |
| [`servidor/mosquitto/README.md`](../servidor/mosquitto/README.md) | el broker y hasta dónde llega su llave |
| [`servidor/README.md`](../servidor/README.md) | el Mac mini: servicios, puertos abiertos, respaldos, Tailscale |
| [`servidor/homeassistant/README.md`](../servidor/homeassistant/README.md) | automatizaciones, presencia, el panel |
| [`firmware/homedeck/README.md`](../firmware/homedeck/README.md) | el reloj: herramientas, gestos, OTA |

Los topics que usa todo esto:

```
labo/nodo/pc/estado    -> online / offline (retenido, con Last Will)
labo/nodo/pc/cmd       <- apagar · apagar:<segundos> · cancelar · bloquear · probar
labo/nodo/pc/ack       -> apagar:ok · cancelar:ok · <cmd>:error · desconocido:<x>
labo/nodo/pc/wol       -> (lo publica HA) enviado · encendido · sin_aviso · ya_encendido
```

## Pendientes que NO son de esta máquina

Para que no los persigas desde acá:

- **Las zonas de HA.** `depa` y `Home` están a 5 metros una de otra con 100 m de
  radio cada una: el celular vive dentro de las dos y salir a la esquina sigue
  contando como estar en casa. Se arregla en *Ajustes → Áreas y zonas*, y lo
  tiene que hacer el usuario.
- **Reservas DHCP** en el router: la ampolleta y el interruptor se mudan solos
  de IP (ver el README principal).
- **Los respaldos del servidor viven en el mismo disco que protegen.**
